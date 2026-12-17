#pragma once

// Shared test doubles for the redfish-client unit tests: a fake
// xyz.openbmc_project.Logging.Create service that records every log entry a
// mapper commits, plus small helpers for inspecting those entries.

#include <nlohmann/json.hpp>
#include <sdbusplus/async/context.hpp>
#include <sdbusplus/async/task.hpp>
#include <sdbusplus/server.hpp>
#include <xyz/openbmc_project/Logging/Create/client.hpp>
#include <xyz/openbmc_project/Logging/Create/common.hpp>
#include <xyz/openbmc_project/Logging/Create/server.hpp>
#include <xyz/openbmc_project/Logging/Entry/common.hpp>

#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

namespace redfish_client::core
{

using LoggingLevel =
    sdbusplus::common::xyz::openbmc_project::logging::Entry::Level;

using CreateSyncIntf = sdbusplus::server::object_t<
    sdbusplus::server::xyz::openbmc_project::logging::Create>;

struct Log
{
    std::string message;
    LoggingLevel severity;
    std::map<std::string, std::string> additionalData;
};

class Create : public CreateSyncIntf
{
  public:
    Create(sdbusplus::bus_t& bus, const char* path,
           std::shared_ptr<std::vector<Log>> logs) :
        CreateSyncIntf(bus, path), logs(logs)
    {}

    sdbusplus::object_path create(
        std::string message, LoggingLevel severity,
        std::map<std::string, std::string> additionalData) override
    {
        logs->push_back({.message = message,
                         .severity = severity,
                         .additionalData = additionalData});
        // Instance path: "/xyz/openbmc_project/logging"
        std::string pathStr = Create::instance_path;
        pathStr += "/entry/";
        pathStr += std::to_string(nextId++);
        sdbusplus::object_path path(pathStr);
        return path;
    }

    sdbusplus::object_path createWithFFDCFiles(
        std::string, LoggingLevel, std::map<std::string, std::string>,
        std::vector<std::tuple<FFDCFormat, uint8_t, uint8_t,
                               sdbusplus::message::unix_fd>>) override
    {
        // This test does not exercise the FFDC code path. ADD_FAILURE rather
        // than ASSERT_TRUE because the ASSERT_* macros return void and cannot
        // be used in a function with a non-void return type.
        ADD_FAILURE();
        return sdbusplus::object_path{};
    }

  private:
    int64_t nextId = 1;
    std::shared_ptr<std::vector<Log>> logs;
};

class FakeLogManager
{
  public:
    std::shared_ptr<std::vector<Log>> logs;

    FakeLogManager() : logs(std::make_shared<std::vector<Log>>()) {}

    void start()
    {
        ASSERT_FALSE(serverRunning);
        ASSERT_TRUE(serverThread == nullptr);

        std::mutex lock;
        std::condition_variable condVar;
        bool serverStarted = false;

        serverRunning = true;
        serverThread = std::make_unique<std::thread>([this, &lock, &condVar,
                                                      &serverStarted]() {
            auto bus = sdbusplus::bus::new_default();

            // Instance path: "/xyz/openbmc_project/logging"
            sdbusplus::server::manager_t mgr{bus, Create::instance_path};

            // Default service: "xyz.openbmc_project.Logging"
            bus.request_name(Create::default_service);

            // Instance path: "/xyz/openbmc_project/logging"
            Create impl{bus, Create::instance_path, logs};

            // Notify the client thread.
            {
                {
                    std::lock_guard<std::mutex> guard(lock);
                    serverStarted = true;
                }
                condVar.notify_all();
            }

            // Handle dbus processing while the server is running.
            sdbusplus::SdBusDuration timeout = std::chrono::milliseconds(100);
            while (serverRunning)
            {
                bus.process_discard();
                bus.wait(timeout);
            }
        });

        // Wait for the server to start.
        {
            std::unique_lock<std::mutex> ulock(lock);
            condVar.wait(ulock, [this, &lock, &condVar, &serverStarted] {
                return serverStarted;
            });
        }
    }

    void stop()
    {
        ASSERT_TRUE(serverThread != nullptr);
        ASSERT_TRUE(serverRunning);

        serverRunning = false;
        serverThread->join();
        serverThread = nullptr;
    }

  private:
    bool serverRunning = false;
    std::unique_ptr<std::thread> serverThread;
};

inline void runAsync(sdbusplus::async::context& ctx, sdbusplus::async::task<> task)
{
  ctx.spawn(
      [](sdbusplus::async::task<> task,
        sdbusplus::async::context& ctx) -> sdbusplus::async::task<> {
        co_await std::move(task);
        ctx.request_stop();
      }(std::move(task), ctx));
  ctx.run();
}

inline constexpr auto kProcessedInterface =
    "xyz.openbmc_project.Logging.Extension.CPER.Processed";
inline constexpr auto kRawInterface =
    "xyz.openbmc_project.Logging.Extension.CPER.Raw";

// phosphor-logging transports extension interfaces as a single `_EXTENSIONS`
// AdditionalData entry holding a json object keyed by interface name.
inline nlohmann::json extensionsOf(const Log& log)
{
    auto it = log.additionalData.find("_EXTENSIONS");
    return it == log.additionalData.end() ? nlohmann::json::object()
                                          : nlohmann::json::parse(it->second);
}

// Wrap a single LogEntry in the collection envelope the handler expects.
inline std::string oneEntryCollection(const nlohmann::json& member)
{
    nlohmann::json collection;
    collection["@odata.id"] =
        "/redfish/v1/Systems/System0/LogServices/EventLog/Entries";
    collection["@odata.type"] = "#LogEntryCollection.LogEntryCollection";
    collection["Members@odata.count"] = 1;
    collection["Members"] = nlohmann::json::array({member});
    return collection.dump();
}

} // namespace redfish_client::core
