#include "fake_log_manager.hpp"
#include "helper.hpp"
#include <redfish_client/core/log_service_handler.hpp>
#include <redfish_client/core/log_entry_mapper_registry.hpp>
#include <redfish_client/core/unhandled_mapper.hpp>
#include <redfish_client/core/cper_mapper.hpp>
#include <redfish_client/core/instinct_cper_mapper.hpp>
#include <redfish_client/core/instinct_amc_mapper.hpp>
#include <redfish_client/core/cpld_fault_mapper.hpp>
#include <redfish_client/core/hgx_ps_run_pwr_fault_mapper.hpp>
#include <redfish_client/core/hgx_thermal_mapper.hpp>
#include <redfish_client/core/hgx_leak_detector_mapper.hpp>
#include <redfish_client/core/sensor_threshold_mapper.hpp>

#include <nlohmann/json.hpp>
#include <sdbusplus/async/timer.hpp>
#include <sdbusplus/server.hpp>
#include <xyz/openbmc_project/Logging/Create/client.hpp>
#include <xyz/openbmc_project/Logging/Create/common.hpp>
#include <xyz/openbmc_project/Logging/Create/server.hpp>
#include <xyz/openbmc_project/Logging/event.hpp>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <fstream>
#include <format>
#include <mutex>
#include <thread>

#include <gtest/gtest.h>

namespace redfish_client::core
{

class LogServiceHandlerTest : public ::testing::Test
{
  protected:
    void SetUp() override
    {
        auto& registry = core::LogEntryMapperRegistry::instance();
        std::vector<core::SensorMapper> testMappers = {
            {"/redfish/v1/Chassis/HGX_GPU_2/Sensors/HGX_GPU_2_DRAM_0_Temp_0",
             "temperature", "HGX_GPU2_DRAM_TEMP_C"}};

        registry.registerMapper(std::make_unique<CpldFaultMapper>(), 111);
        registry.registerMapper(std::make_unique<HgxPsRunPwrFaultMapper>(), 110);
        registry.registerMapper(std::make_unique<HgxLeakDetectorMapper>(), 109);
        registry.registerMapper(std::make_unique<SensorThresholdMapper>(testMappers), 106);
        registry.registerMapper(std::make_unique<HgxThermalMapper>(), 105);
        registry.registerMapper(std::make_unique<CperMapper>(), 100);
        registry.registerMapper(std::make_unique<UnhandledMapper>(), 0);
        logManager.start();
        tmpdir = std::tmpnam(nullptr);
        std::filesystem::create_directory(tmpdir);
    }

    void TearDown() override
    {
        logManager.stop();
        std::filesystem::remove_all(tmpdir);
    }

    FakeLogManager logManager;
    std::string tmpdir;
};

static constexpr const char* kEventlogEntryCollectionJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/SomeBaseBoard/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 2,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Managers/System0/LogServices/EventLog/Entries/101",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2025-01-01T12:00:00+00:00",
            "EntryType": "Event",
            "Id": "101",
            "Message": "CPU sensor crossed a warning high threshold going high. Reading=100.123456 Threshold=80.000000.",
            "MessageArgs": [
                "CPU",
                "100.123456",
                "80.000000"
            ],
            "MessageId": "OpenBMC.0.4.SensorThresholdWarningHighGoingHigh",
            "Name": "Manager Event Log Entry",
            "Resolution": "None",
            "Resolved": false,
            "Severity": "Warning"
        },
        {
            "@odata.id": "/redfish/v1/Systems/System0/LogServices/EventLog/Entries/102",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "CPER": {
                "NotificationType": "3d61a466-ab40-409a-a698-f362d464b38f",
                "SectionType": "6d5244f2-2712-11ec-bea7-cb3fdb95c786"
            },
            "Created": "2025-01-01T12:00:00+00:00",
            "DiagnosticDataType": "CPERSection",
            "EntryType": "Event",
            "Id": "102",
            "Links": {
                "OriginOfCondition": {
                    "@odata.id": "/redfish/v1/Systems/System0/Processors/CPU_1"
                }
            },
            "Message": "A platform error occurred.",
            "MessageArgs": [],
            "MessageId": "Platform.1.0.PlatformError",
            "Name": "System Event Log Entry",
            "Resolution": "Check additional diagnostic data if available.",
            "Resolved": false,
            "Severity": "Critical"
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, BasicTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kEventlogEntryCollectionJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());
    EXPECT_EQ(2, logManager.logs->size());

    // Validate record at index 0 (Unexpected Exception).
    {
        Log log = (*logManager.logs)[0];
        EXPECT_EQ(LoggingLevel::Warning, log.severity);
        EXPECT_EQ("com.meta.RedfishClient.UnexpectedException"s, log.message);

        auto event = nlohmann::json::parse(log.additionalData["REDFISH_EVENT"]);

        EXPECT_EQ("OpenBMC.0.4.SensorThresholdWarningHighGoingHigh"s,
                  event.at("MessageId").get<std::string>());
    }

    // Validate record at index 1 (CPER event).
    {
        Log log = (*logManager.logs)[1];
        EXPECT_EQ(LoggingLevel::Critical, log.severity);
        EXPECT_EQ("xyz.openbmc_project.State.CPER.GenericCPERFault"s,
                  log.message);

        EXPECT_EQ("/redfish/v1/Systems/System0/Processors/CPU_1"s,
                  log.additionalData["SOURCE"]);

        auto cper = nlohmann::json::parse(log.additionalData["CPER"]);

        EXPECT_EQ("3d61a466-ab40-409a-a698-f362d464b38f"s,
                  cper.at("NotificationType").get<std::string>());
    }
}

TEST_F(LogServiceHandlerTest, LoadFetchesParsesAndCommits)
{
    sdbusplus::async::context ctx;
    SimpleTestHttpServer server(
        [](const SimpleTestHttpServer::ReceivedHttpRequest&) {
            return std::string(kEventlogEntryCollectionJson);
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()),
        std::nullopt);

    // load() drives the full path: fetch the collection over HTTP, parse it,
    // and commit its entries.
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(2, logManager.logs->size());
}

TEST_F(LogServiceHandlerTest, LoadFollowsNextLinkPagination)
{
    sdbusplus::async::context ctx;

    SimpleTestHttpServer server(
        [](const SimpleTestHttpServer::ReceivedHttpRequest& request) {
            auto makePage = [](const std::string& id,
                               const std::string& nextLink) {
                nlohmann::json collection = {
                    {"@odata.id",
                     "/redfish/v1/Systems/System0/LogServices/EventLog/Entries"},
                    {"@odata.type", "#LogEntryCollection.LogEntryCollection"},
                    {"Members@odata.count", 1},
                    {"Members", nlohmann::json::array({{
                        {"@odata.id",
                         "/redfish/v1/Systems/System0/LogServices/EventLog/Entries/" +
                             id},
                        {"@odata.type", "#LogEntry.v1_15_0.LogEntry"},
                        {"Created", "2025-01-01T12:00:00+00:00"},
                        {"EntryType", "Event"},
                        {"Id", id},
                        {"Message", "Test message"},
                        {"MessageArgs", nlohmann::json::array()},
                        {"MessageId", "OpenBMC.0.4.TestMessage"},
                        {"Name", "System Event Log Entry"},
                        {"Severity", "Warning"},
                    }})},
                };
                if (!nextLink.empty())
                {
                    collection["Members@odata.nextLink"] = nextLink;
                }
                return collection.dump();
            };

            if (request.path.find("$skip") != std::string::npos)
            {
                return makePage("302", "");
            }
            return makePage("301", "/logs?$skip=1");
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()),
        std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(2, logManager.logs->size());

    auto requests = server.getReceivedRequests();
    ASSERT_EQ(2, requests.size());
    EXPECT_EQ("/logs", requests[0].path);
    EXPECT_EQ("/logs?$skip=1", requests[1].path);
}

TEST_F(LogServiceHandlerTest, LoadStopsAtMaxNextLinkPages)
{
    sdbusplus::async::context ctx;

    SimpleTestHttpServer server(
        [](const SimpleTestHttpServer::ReceivedHttpRequest& request) {
            auto pos = request.path.find("$skip=");
            size_t skip = pos == std::string::npos
                              ? 0
                              : std::stoul(request.path.substr(pos + 6));
            auto page = nlohmann::json::parse(kEventlogEntryCollectionJson);
            if (skip > 0)
            {
                page["Members"] = nlohmann::json::array();
            }
            page["Members@odata.nextLink"] =
                std::format("/logs?$skip={}", skip + 1);
            return page.dump();
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()),
        std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(20, server.getReceivedRequests().size());
    EXPECT_EQ(2, logManager.logs->size());
}

TEST_F(LogServiceHandlerTest, LoadStopsOnCyclicNextLink)
{
    sdbusplus::async::context ctx;

    SimpleTestHttpServer server(
        [](const SimpleTestHttpServer::ReceivedHttpRequest& request) {
            auto page = nlohmann::json::parse(kEventlogEntryCollectionJson);
            if (request.path.find("$skip") == std::string::npos)
            {
                page["Members@odata.nextLink"] = "/logs?$skip=1";
            }
            else
            {
                page["Members"] = nlohmann::json::array();
                page["Members@odata.nextLink"] = "/logs";
            }
            return page.dump();
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()),
        std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(2, server.getReceivedRequests().size());
    EXPECT_EQ(2, logManager.logs->size());
}

TEST_F(LogServiceHandlerTest, LoadFollowsNextLinkOnlyOnSameServer)
{
    sdbusplus::async::context ctx;

    SimpleTestHttpServer otherServer(
        [](const SimpleTestHttpServer::ReceivedHttpRequest&) {
            return std::string(kEventlogEntryCollectionJson);
        },
        {});
    std::atomic<unsigned short> port{0};
    SimpleTestHttpServer server(
        [&](const SimpleTestHttpServer::ReceivedHttpRequest& request) {
            auto page = nlohmann::json::parse(kEventlogEntryCollectionJson);
            if (request.path.find("$skip") == std::string::npos)
            {
                page["Members@odata.nextLink"] = std::format(
                    "http://localhost:{}/logs?$skip=1", port.load());
            }
            else
            {
                page["Members"] = nlohmann::json::array();
                page["Members@odata.nextLink"] = std::format(
                    "http://localhost:{}/logs?$skip=2", otherServer.getPort());
            }
            return page.dump();
        },
        {});
    port = server.getPort();
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", port.load()),
        std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    auto requests = server.getReceivedRequests();
    ASSERT_EQ(2, requests.size());
    EXPECT_EQ("/logs?$skip=1", requests[1].path);
    EXPECT_TRUE(otherServer.getReceivedRequests().empty());
    EXPECT_EQ(2, logManager.logs->size());
}

TEST_F(LogServiceHandlerTest, LoadDoesNotFollowRelativeNextLink)
{
    sdbusplus::async::context ctx;

    SimpleTestHttpServer server(
        [](const SimpleTestHttpServer::ReceivedHttpRequest&) {
            auto page = nlohmann::json::parse(kEventlogEntryCollectionJson);
            page["Members@odata.nextLink"] = "logs?$skip=1";
            return page.dump();
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()),
        std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(1, server.getReceivedRequests().size());
    EXPECT_EQ(2, logManager.logs->size());
}

TEST_F(LogServiceHandlerTest, LoadMergesNextLinkPageWhenFirstPageHasNoMembers)
{
    sdbusplus::async::context ctx;

    SimpleTestHttpServer server(
        [](const SimpleTestHttpServer::ReceivedHttpRequest& request) {
            auto page = nlohmann::json::parse(kEventlogEntryCollectionJson);
            if (request.path.find("$skip") == std::string::npos)
            {
                page.erase("Members");
                page["Members@odata.nextLink"] = "/logs?$skip=1";
            }
            return page.dump();
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()),
        std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(2, logManager.logs->size());
}

TEST_F(LogServiceHandlerTest, InMemoryPersistTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kEventlogEntryCollectionJson);

    size_t numInitial = 0, numAfterFirstCall = 0,
           numAfterDuplication = 0, numAfterRestart = 0,
           numAfterRestartDuplication = 0;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        numInitial = logManager.logs->size();
        co_await logServiceHandler->commit(logEntryCollection);
        numAfterFirstCall = logManager.logs->size();
        co_await logServiceHandler->commit(logEntryCollection);
        numAfterDuplication = logManager.logs->size();
        // mimic a restart
        auto restartedLogServiceHandler =
            std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
        co_await restartedLogServiceHandler->commit(logEntryCollection);
        numAfterRestart = logManager.logs->size();
        co_await restartedLogServiceHandler->commit(logEntryCollection);
        numAfterRestartDuplication = logManager.logs->size();
    }());

    EXPECT_EQ(0, numInitial);
    EXPECT_EQ(2, numAfterFirstCall);
    EXPECT_EQ(2, numAfterDuplication);
    EXPECT_EQ(4, numAfterRestart);
    EXPECT_EQ(4, numAfterRestartDuplication);
}

TEST_F(LogServiceHandlerTest, OnFilePersistTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", std::nullopt, tmpdir);
    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kEventlogEntryCollectionJson);

    size_t numInitial = 0, numAfterFirstCall = 0,
           numAfterDuplication = 0, numAfterRestart = 0,
           numAfterRestartDuplication = 0;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        numInitial = logManager.logs->size();
        co_await logServiceHandler->commit(logEntryCollection);
        numAfterFirstCall = logManager.logs->size();
        co_await logServiceHandler->commit(logEntryCollection);
        numAfterDuplication = logManager.logs->size();
        // mimic a restart
        auto restartedLogServiceHandler = std::make_shared<LogServiceHandler>(
            ctx, "https://fake.url/redfish/v1", std::nullopt, tmpdir);
        co_await restartedLogServiceHandler->commit(logEntryCollection);
        numAfterRestart = logManager.logs->size();
        co_await restartedLogServiceHandler->commit(logEntryCollection);
        numAfterRestartDuplication = logManager.logs->size();
    }());

    EXPECT_EQ(0, numInitial);
    EXPECT_EQ(2, numAfterFirstCall);
    EXPECT_EQ(2, numAfterDuplication);
    EXPECT_EQ(2, numAfterRestart);
    EXPECT_EQ(2, numAfterRestartDuplication);
}

// Helper to generate a log entry collection JSON from a list of {id, timestamp}
// pairs, simulating incremental Redfish log entry responses.
static std::string makeLogEntryCollectionJson(
    const std::vector<std::pair<std::string, std::string>>& entries)
{
    nlohmann::json members = nlohmann::json::array();
    for (const auto& [id, timestamp] : entries)
    {
        members.push_back({
            {"@odata.id",
             "/redfish/v1/Systems/System0/LogServices/EventLog/Entries/" + id},
            {"@odata.type", "#LogEntry.v1_15_0.LogEntry"},
            {"Created", timestamp},
            {"EntryType", "Event"},
            {"Id", id},
            {"Message", "Test message"},
            {"MessageArgs", nlohmann::json::array()},
            {"MessageId", "OpenBMC.0.4.TestMessage"},
            {"Name", "System Event Log Entry"},
            {"Severity", "Warning"},
        });
    }
    nlohmann::json collection = {
        {"@odata.id",
         "/redfish/v1/Systems/System0/LogServices/EventLog/Entries"},
        {"@odata.type", "#LogEntryCollection.LogEntryCollection"},
        {"Members@odata.count", members.size()},
        {"Members", members},
    };
    return collection.dump();
}

TEST_F(LogServiceHandlerTest, SkipHistoricalEntriesNoPersistFileTest)
{
    // No persist file + threshold configured → old entries should be skipped
    sdbusplus::async::context ctx;
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", 60, tmpdir);

    auto oldTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(120));

    // First poll: two old entries
    auto logEntryCollection1 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp},
                                        {"202", oldTimestamp}}));

    // Second poll: same old entries (dedup test)
    auto logEntryCollection2 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp},
                                        {"202", oldTimestamp}}));

    // Third poll: same old entries plus a new entry with old timestamp
    auto logEntryCollection3 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp},
                                        {"202", oldTimestamp},
                                        {"203", oldTimestamp}}));

    size_t numAfterFirstCommit = 0, numAfterSecondCommit = 0,
           numAfterThirdCommit = 0;
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->commit(logEntryCollection1);
        numAfterFirstCommit = logManager.logs->size();
        // Simulate next polling cycle with the same old entries
        co_await logServiceHandler->commit(logEntryCollection2);
        numAfterSecondCommit = logManager.logs->size();
        // Simulate a new entry arriving in a later polling cycle —
        // historical filtering only applies on the first commit, so new
        // entries should be committed regardless of their timestamp
        co_await logServiceHandler->commit(logEntryCollection3);
        numAfterThirdCommit = logManager.logs->size();
    }());

    // Old entries should be skipped on first commit
    EXPECT_EQ(0, numAfterFirstCommit);
    // Old entries should not reappear on subsequent commits (deduped via
    // persist map)
    EXPECT_EQ(0, numAfterSecondCommit);
    // New entry (203) in later polling cycle should be committed regardless of
    // timestamp; existing entries (201, 202) deduped
    EXPECT_EQ(1, numAfterThirdCommit);
}

TEST_F(LogServiceHandlerTest, AllowRecentEntriesNoPersistFileTest)
{
    // No persist file + threshold configured → recent entries should be
    // committed
    sdbusplus::async::context ctx;
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", 60, tmpdir);

    auto recentTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(10));

    auto logEntryCollection1 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", recentTimestamp}}));

    size_t numAfterCommit = 0;
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->commit(logEntryCollection1);
        numAfterCommit = logManager.logs->size();
    }());

    // Recent entry should be committed
    EXPECT_EQ(1, numAfterCommit);
}

TEST_F(LogServiceHandlerTest, NoFilteringWhenPersistFileExistsTest)
{
    // Persist file exists + threshold configured → no filtering, normal dedup
    sdbusplus::async::context ctx;

    auto oldTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(120));

    // First handler: no persist file, threshold configured → old entries
    // skipped but still recorded in persist map
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", 60, tmpdir);
    auto logEntryCollection1 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp}}));

    // Same entries for the restarted handler
    auto logEntryCollection2 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp}}));

    size_t numAfterFirstHandler = 0, numAfterRestart = 0;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->commit(logEntryCollection1);
        numAfterFirstHandler = logManager.logs->size();

        // Restart with threshold configured — persist file now exists
        auto restartedHandler = std::make_shared<LogServiceHandler>(
            ctx, "https://fake.url/redfish/v1", 60, tmpdir);
        co_await restartedHandler->commit(logEntryCollection2);
        numAfterRestart = logManager.logs->size();
    }());

    // First handler: no persist file, entries are old → skipped
    EXPECT_EQ(0, numAfterFirstHandler);
    // Restarted handler: persist file exists → no filtering, entries already in
    // map → deduped
    EXPECT_EQ(0, numAfterRestart);
}

TEST_F(LogServiceHandlerTest, NoFilteringWhenThresholdDisabledTest)
{
    // No persist file + threshold explicitly disabled (nullopt) → all entries
    // should be committed regardless of age
    sdbusplus::async::context ctx;
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", std::nullopt, tmpdir);

    auto oldTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(120));

    auto logEntryCollection1 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp},
                                        {"202", oldTimestamp}}));

    size_t numAfterCommit = 0;
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->commit(logEntryCollection1);
        numAfterCommit = logManager.logs->size();
    }());

    // Threshold disabled, all entries should be committed
    EXPECT_EQ(2, numAfterCommit);
}

TEST_F(LogServiceHandlerTest, CorruptedPersistFileTest)
{
    // Corrupted persist file + threshold configured → treated as no persist
    // file, so historical filtering should apply
    sdbusplus::async::context ctx;

    auto oldTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(120));

    // Write a corrupted persist file
    auto handler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", 60, tmpdir);
    auto persistPath = tmpdir + "/https___fake_url_redfish_v1";
    std::ofstream file(persistPath);
    file << "corrupted";
    file.close();

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp}}));

    size_t numAfterCommit = 0;
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await handler->commit(logEntryCollection);
        numAfterCommit = logManager.logs->size();
    }());

    // Corrupted file treated as no persist file → old entries skipped
    EXPECT_EQ(0, numAfterCommit);
}

TEST_F(LogServiceHandlerTest, MixedOldAndRecentEntriesTest)
{
    // No persist file + threshold configured + mix of old and recent entries
    // → only recent entries should be committed on the first commit
    sdbusplus::async::context ctx;
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, "https://fake.url/redfish/v1", 60, tmpdir);

    auto oldTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(120));
    auto recentTimestamp = std::format("{:%FT%T%Ez}",
        std::chrono::system_clock::now() - std::chrono::seconds(10));

    auto logEntryCollection1 =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            makeLogEntryCollectionJson({{"201", oldTimestamp},
                                        {"202", recentTimestamp},
                                        {"203", oldTimestamp}}));

    size_t numAfterCommit = 0;
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->commit(logEntryCollection1);
        numAfterCommit = logManager.logs->size();
    }());

    // Only the recent entry (202) should be committed; old entries skipped
    EXPECT_EQ(1, numAfterCommit);
}

TEST_F(LogServiceHandlerTest, SkipHistoricalEntriesAfterFailedPageTest)
{
    sdbusplus::async::context ctx;
    auto oldTimestamp =
        std::format("{:%FT%T%Ez}", std::chrono::system_clock::now() -
                                       std::chrono::seconds(120));
    auto recentTimestamp =
        std::format("{:%FT%T%Ez}", std::chrono::system_clock::now() -
                                       std::chrono::seconds(10));
    std::atomic<bool> failSecondPage{true};
    SimpleTestHttpServer server(
        [&](const SimpleTestHttpServer::ReceivedHttpRequest& request) {
            if (request.path.find("$skip") == std::string::npos)
            {
                auto page = nlohmann::json::parse(
                    makeLogEntryCollectionJson({{"201", oldTimestamp}}));
                page["Members@odata.nextLink"] = "/logs?$skip=1";
                return page.dump();
            }
            if (failSecondPage)
            {
                return std::string("{not json");
            }
            return makeLogEntryCollectionJson(
                {{"202", oldTimestamp}, {"203", recentTimestamp}});
        },
        {});
    auto logServiceHandler = std::make_shared<LogServiceHandler>(
        ctx, std::format("http://localhost:{}/logs", server.getPort()), 60,
        tmpdir);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await logServiceHandler->load();
        failSecondPage = false;
        co_await logServiceHandler->load();
    }());

    EXPECT_EQ(1, logManager.logs->size());
}

static constexpr const char* kPsRunPwrFaultEntryCollectionJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 1,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4308",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "AdditionalDataURI": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4308/attachment",
            "Created": "2025-12-27T18:17:30+00:00",
            "EntryType": "Event",
            "Id": "4308",
            "Links": {
                "OriginOfCondition": {
                    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0"
                }
            },
            "Message": "The resource property PS_RUN_PWR_FAULT has detected errors of type 'PWR_FAIL_GPU{0x1};PWRSEQ_FAIL_STATE{0xf}'.",
            "MessageArgs": [
                "PS_RUN_PWR_FAULT",
                "PWR_FAIL_GPU{0x1};PWRSEQ_FAIL_STATE{0xf}"
            ],
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Oem": {
                "Nvidia": {
                    "@odata.type": "#NvidiaLogEntry.v1_1_0.NvidiaLogEntry",
                    "Device": "Power_0",
                    "ErrorId": "PS_RUN_PWR_FAULT-ERROR"
                }
            },
            "Resolution": "AC cycle the system. If problem persists, collect all dumps per troubleshooting guide.",
            "Resolved": false,
            "Severity": "Critical"
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, PsRunPwrFaultMapperTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kPsRunPwrFaultEntryCollectionJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    // Expect 2 logs: one PowerRailFault for each power state in the message
    std::vector<std::string> expectedPowerRails = {
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/PWR_FAIL_GPU"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/PWRSEQ_FAIL_STATE"s};

    ASSERT_EQ(expectedPowerRails.size(), logManager.logs->size());

    for (size_t i = 0; i < expectedPowerRails.size(); ++i)
    {
        SCOPED_TRACE("Validating log at index " + std::to_string(i));

        Log log = (*logManager.logs)[i];
        EXPECT_EQ(LoggingLevel::Error, log.severity);
        EXPECT_EQ("xyz.openbmc_project.State.Power.PowerRailFault"s,
                  log.message);
        EXPECT_EQ(expectedPowerRails[i], log.additionalData["POWER_RAIL"]);

        auto failureData =
            nlohmann::json::parse(log.additionalData["FAILURE_DATA"]);

        EXPECT_EQ("The resource property PS_RUN_PWR_FAULT has detected errors "
                  "of type 'PWR_FAIL_GPU{0x1};PWRSEQ_FAIL_STATE{0xf}'."s,
                  failureData.at("Message").get<std::string>());
        EXPECT_EQ("Critical"s, failureData.at("Severity").get<std::string>());
        EXPECT_EQ("2025-12-27T18:17:30+00:00"s,
                  failureData.at("Created").get<std::string>());
    }
}

static constexpr const char* kCpldPwrFaultEntryCollectionJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 6,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4309",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:30+00:00",
            "EntryType": "Event",
            "Id": "4309",
            "Message": "CPLD_1 power fault sample 1.",
            "MessageArgs": [
                "CPLD_1",
                "PWR_FAIL_SYS{0x1};PWR_FAIL_POWER_ON{0x1};PWR_FAIL_VDD_1V8_3V3_LEVEL{0x1}"
            ],
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-PSEQ-FAULT"
                }
            },
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4310",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:31+00:00",
            "EntryType": "Event",
            "Id": "4310",
            "Message": "CPLD_1 power fault sample 2.",
            "MessageArgs": [
                "CPLD_1",
                "PWR_FAIL_SYS{0x1};PWR_FAIL_RUN_TIME{0x1};PWR_FAIL_CPU{0x1};PWR_FAIL_12V_HSCC{0x1}"
            ],
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-PSEQ-FAULT"
                }
            },
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4311",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:32+00:00",
            "EntryType": "Event",
            "Id": "4311",
            "Message": "CPLD_1 power fault sample 3.",
            "MessageArgs": [
                "CPLD_1",
                "PWR_FAIL_GPU2_THERM_OVERT{0x1}"
            ],
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-PSEQ-FAULT"
                }
            },
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4312",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:33+00:00",
            "EntryType": "Event",
            "Id": "4312",
            "Message": "CPLD_0 power fault sample 4.",
            "MessageArgs": [
                "CPLD_0",
                "PWR_FAIL_RUN_TIME{0x1};PWR_FAIL_GPU{0x1};PWR_FAIL_PS_HBI_GS_VDD{0x1};PWR_FAIL_PS_HBMVDDQL{0x1}"
            ],
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-PSEQ-FAULT"
                }
            },
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4313",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:34+00:00",
            "EntryType": "Event",
            "Id": "4313",
            "Message": "CPLD_0 power fault sample 5.",
            "MessageArgs": [
                "CPLD_0",
                "PWR_FAIL_GPU2_THERM_OVERT{0x1}"
            ],
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-PSEQ-FAULT"
                }
            },
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4314",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:35+00:00",
            "EntryType": "Event",
            "Id": "4314",
            "Message": "CPLD_1 power fault with unspecified rail.",
            "MessageArgs": [
                "CPLD_1",
                ""
            ],
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-PSEQ-FAULT"
                }
            },
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, CpldPwrFaultMapperTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kCpldPwrFaultEntryCollectionJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    std::vector<std::string> expectedPowerRails = {
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_SYS"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_POWER_ON"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_VDD_1V8_3V3_LEVEL"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_SYS"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_RUN_TIME"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_CPU"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_12V_HSCC"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/PWR_FAIL_GPU2_THERM_OVERT"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_0/PWR_FAIL_RUN_TIME"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_0/PWR_FAIL_GPU"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_0/PWR_FAIL_PS_HBI_GS_VDD"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_0/PWR_FAIL_PS_HBMVDDQL"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_0/PWR_FAIL_GPU2_THERM_OVERT"s,
        "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC/HGX_ProcessorModule_1/UNSPECIFIED"s};

    ASSERT_EQ(expectedPowerRails.size(), logManager.logs->size());

    for (size_t i = 0; i < expectedPowerRails.size(); ++i)
    {
        SCOPED_TRACE("Validating log at index " + std::to_string(i));

        Log log = (*logManager.logs)[i];
        EXPECT_EQ(LoggingLevel::Error, log.severity);
        EXPECT_EQ("xyz.openbmc_project.State.Power.PowerRailFault"s,
                  log.message);
        EXPECT_EQ(expectedPowerRails[i],
                  log.additionalData["POWER_RAIL"]);
    }
}

static constexpr const char* kCpldUnknownErrorIdEntryCollectionJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 1,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4315",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2026-12-10T18:17:36+00:00",
            "EntryType": "Event",
            "Id": "4315",
            "Message": "CPLD_1 reported an unsupported error.",
            "MessageArgs": [
                "CPLD_1",
                "PWR_FAIL_SYS{0x1}"
            ],
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Oem": {
                "Nvidia": {
                    "ErrorId": "CPLD-UNKNOWN-FAULT"
                }
            },
            "Severity": "Critical"
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, CpldFaultMapperIgnoresUnknownErrorId)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kCpldUnknownErrorIdEntryCollectionJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    ASSERT_EQ(1, logManager.logs->size());
    EXPECT_EQ(
        "com.meta.RedfishClient.UnexpectedException"s,
        (*logManager.logs)[0].message);
}

static constexpr const char* kPsRunPwrFaultEmptyMessageArgsJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 1,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4309",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2025-12-27T18:17:30+00:00",
            "EntryType": "Event",
            "Id": "4309",
            "Message": "The resource property PS_RUN_PWR_FAULT has detected errors.",
            "MessageArgs": [],
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, PsRunPwrFaultEmptyMessageArgsTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kPsRunPwrFaultEmptyMessageArgsJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    // With empty MessageArgs, HgxPsRunPwrFaultMapper should not handle,
    // falling through to UnhandledMapper
    ASSERT_EQ(1, logManager.logs->size());

    Log log = (*logManager.logs)[0];
    EXPECT_EQ(LoggingLevel::Critical, log.severity);
    EXPECT_EQ("com.meta.RedfishClient.UnexpectedException"s, log.message);
}

static constexpr const char* kPsRunPwrFaultInsufficientMessageArgsJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 1,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/4310",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Created": "2025-12-27T18:17:30+00:00",
            "EntryType": "Event",
            "Id": "4310",
            "Message": "The resource property PS_RUN_PWR_FAULT has detected errors.",
            "MessageArgs": [
                "PS_RUN_PWR_FAULT"
            ],
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "Name": "System Event Log Entry",
            "Severity": "Critical"
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, PsRunPwrFaultInsufficientMessageArgsTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kPsRunPwrFaultInsufficientMessageArgsJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    // With only 1 MessageArg, HgxPsRunPwrFaultMapper should not handle,
    // falling through to UnhandledMapper
    ASSERT_EQ(1, logManager.logs->size());

    Log log = (*logManager.logs)[0];
    EXPECT_EQ(LoggingLevel::Critical, log.severity);
    EXPECT_EQ("com.meta.RedfishClient.UnexpectedException"s, log.message);
}

static constexpr const char* kThermalEntryCollectionJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 3,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/1863",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Id": "1863",
            "Created": "2025-01-01T12:00:00+00:00",
            "EntryType": "Event",
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "MessageArgs": ["GPU_2 THERM_WARN_INT", "Abnormal State Change"],
            "Severity": "Warning",
            "Links": {
                "OriginOfCondition": {
                    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/Processors/GPU_2"
                }
            }
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/5023",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Id": "5023",
            "Created": "2025-01-01T12:00:00+00:00",
            "EntryType": "Event",
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "MessageArgs": ["GPU_SXM_8 ThrottleReason", "HWThermalSlowdown"],
            "Severity": "Critical",
            "Links": {
                "OriginOfCondition": {
                    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/Processors/GPU_SXM_8"
                }
            }
        },
        {
            "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/5024",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Id": "5024",
            "Created": "2025-01-01T12:00:00+00:00",
            "EntryType": "Event",
            "MessageId": "ResourceEvent.1.0.ResourceErrorsDetected",
            "MessageArgs": ["GPU_4 THERM_OVERT_INT", "Abnormal State Change"],
            "Severity": "Critical",
            "Links": {
                "OriginOfCondition": {
                    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/Processors/GPU_4"
                }
            }
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, HgxThermalMapperTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kThermalEntryCollectionJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    ASSERT_EQ(3, logManager.logs->size());

    // Verify the first entry: Warning
    Log log1 = (*logManager.logs)[0];
    EXPECT_EQ(LoggingLevel::Error, log1.severity);
    EXPECT_EQ("xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperature"s,
              log1.message);
    EXPECT_EQ("/redfish/v1/Systems/HGX_Baseboard_0/Processors/GPU_2",
              log1.additionalData["DEVICE"]);

    // Verify the second entry: Critical
    Log log2 = (*logManager.logs)[1];
    EXPECT_EQ(LoggingLevel::Critical, log2.severity);
    EXPECT_EQ("xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperatureFault"s,
              log2.message);
    EXPECT_EQ("/redfish/v1/Systems/HGX_Baseboard_0/Processors/GPU_SXM_8",
              log2.additionalData["DEVICE"]);

    // Verify the third entry: THERM_OVERT_INT (Critical)
    Log log3 = (*logManager.logs)[2];
    EXPECT_EQ(LoggingLevel::Critical, log3.severity);
    EXPECT_EQ("xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperatureFault"s,
              log3.message);
    EXPECT_EQ("/redfish/v1/Systems/HGX_Baseboard_0/Processors/GPU_4",
              log3.additionalData["DEVICE"]);
}

static constexpr const char* kLeakDetectorEntryCollectionJson = R"(
{
    "@odata.id": "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries",
    "@odata.type": "#LogEntryCollection.LogEntryCollection",
    "Members@odata.count": 1,
    "Members": [
        {
            "@odata.id": "/redfish/v1/Managers/System0/LogServices/EventLog/Entries/4307",
            "@odata.type": "#LogEntry.v1_15_0.LogEntry",
            "Id": "4307",
            "EntryType": "Event",
            "Created": "2026-04-06T21:59:59+00:00",
            "MessageId": "ResourceEvent.1.0.ResourceStatusChangedCritical",
            "Message": "The health of resource 'Chassis_0_LeakDetector_0_ColdPlate' has changed to Critical.",
            "MessageArgs": ["Chassis_0_LeakDetector_0_ColdPlate"],
            "Severity": "Critical",
            "Links": {
                "OriginOfCondition": {
                    "@odata.id": "/redfish/v1/Chassis/HGX_Baseboard_0/LeakDetection/LeakDetectors/Chassis_0_LeakDetector_0_ColdPlate"
                }
            }
        }
    ]
}
)";

TEST_F(LogServiceHandlerTest, LeakDetectorMapperTest)
{
    sdbusplus::async::context ctx;
    auto logServiceHandler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    auto logEntryCollection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kLeakDetectorEntryCollectionJson);

    using namespace std::string_literals;

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
      co_await logServiceHandler->commit(logEntryCollection);
    }());

    // Expect 1 log: LeakDetectedCritical
    ASSERT_EQ(1, logManager.logs->size());

    Log log = (*logManager.logs)[0];
    EXPECT_EQ(LoggingLevel::Critical, log.severity);
    EXPECT_EQ("xyz.openbmc_project.State.Leak.Detector.LeakDetectedCritical"s,
              log.message);

    std::string expectedDetectorPath =
        "/xyz/openbmc_project/state/leak/detector/Chassis_0_LeakDetector_0_ColdPlate";
    EXPECT_EQ(expectedDetectorPath, log.additionalData["DETECTOR_NAME"]);
}

TEST_F(LogServiceHandlerTest, SensorThresholdMappingTest)
{
    struct TestCase
    {
        std::string redfishMsgId;
        std::string expectedDbusMsg;
        LoggingLevel expectedSeverity;
        bool isError; // Errors have THRESHOLD_VALUE, Events (NormalRange) don't
    };

    std::vector<TestCase> testCases = {
        {"SensorEvent.1.0.0.ReadingAboveUpperFatalThreshold",
         "xyz.openbmc_project.Sensor.Threshold.ReadingAboveUpperHardShutdownThreshold",
         LoggingLevel::Critical, true},
        {"SensorEvent.1.0.0.ReadingAboveUpperCriticalThreshold",
         "xyz.openbmc_project.Sensor.Threshold.ReadingAboveUpperCriticalThreshold",
         LoggingLevel::Critical, true},
        {"SensorEvent.1.0.0.ReadingAboveUpperCautionThreshold",
         "xyz.openbmc_project.Sensor.Threshold.ReadingAboveUpperWarningThreshold",
         LoggingLevel::Warning, true},
        {"SensorEvent.1.0.0.ReadingBelowLowerCriticalThreshold",
         "xyz.openbmc_project.Sensor.Threshold.ReadingBelowLowerCriticalThreshold",
         LoggingLevel::Critical, true},
        {"SensorEvent.1.0.0.ReadingBelowLowerFatalThreshold",
         "xyz.openbmc_project.Sensor.Threshold.ReadingBelowLowerHardShutdownThreshold",
         LoggingLevel::Critical, true},
        {"SensorEvent.1.0.0.ReadingBelowLowerCautionThreshold",
         "xyz.openbmc_project.Sensor.Threshold.ReadingBelowLowerWarningThreshold",
         LoggingLevel::Warning, true},
        {"SensorEvent.1.0.0.SensorReadingNormalRange",
         "xyz.openbmc_project.Sensor.Threshold.SensorReadingNormalRange",
         LoggingLevel::Informational, false}};

    sdbusplus::async::context ctx;
    auto handler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        for (size_t idx = 0; idx < testCases.size(); ++idx)
        {
            const auto& tc = testCases[idx];
            std::string entryId = std::to_string(idx + 1);

            // Construct the minimal JSON for this case
            nlohmann::json member = {
                {"@odata.id",
                 "/redfish/v1/Systems/System0/LogServices/EventLog/Entries/" + entryId},
                {"@odata.type", "#LogEntry.v1_15_0.LogEntry"},
                {"Created", "2025-01-01T12:00:00+00:00"},
                {"EntryType", "Event"},
                {"Id", entryId},
                {"MessageId", tc.redfishMsgId},
                {"MessageArgs", {"HGX_GPU_2_DRAM_0_Temp_0", "100.0", "Cel", "90.0"}},
                {"Severity", "Critical"},
                {"Links",
                 {"OriginOfCondition",
                  {"@odata.id",
                   "/redfish/v1/Chassis/HGX_GPU_2/Sensors/HGX_GPU_2_DRAM_0_Temp_0"}}}
            };
            nlohmann::json collection = {
                {"@odata.id",
                 "/redfish/v1/Systems/System0/LogServices/EventLog/Entries"},
                {"@odata.type", "#LogEntryCollection.LogEntryCollection"},
                {"Members@odata.count", 1},
                {"Members", nlohmann::json::array({member})}};

            auto logEntries =
                redfish_binding::LogEntryCollection::parseLogEntryCollection(
                    collection.dump());

            size_t startSize = logManager.logs->size();

            co_await handler->commit(logEntries);

            if (logManager.logs->size() != startSize + 1)
            {
                throw std::runtime_error("Failed to commit: " + tc.redfishMsgId);
            }

            Log newLog = (*logManager.logs)[startSize];
            EXPECT_EQ(tc.expectedDbusMsg, newLog.message);
            EXPECT_EQ(tc.expectedSeverity, newLog.severity);
            EXPECT_EQ(
                "/xyz/openbmc_project/sensors/temperature/HGX_GPU2_DRAM_TEMP_C",
                newLog.additionalData.at("SENSOR_NAME"));
            EXPECT_EQ("100.0", newLog.additionalData.at("READING_VALUE"));
            EXPECT_EQ("xyz.openbmc_project.Sensor.Value.Unit.DegreesC",
                      newLog.additionalData.at("UNITS"));

            if (tc.isError)
            {
                EXPECT_EQ("90.0", newLog.additionalData.at("THRESHOLD_VALUE"));
            }
            else
            {
                EXPECT_EQ(newLog.additionalData.find("THRESHOLD_VALUE"),
                          newLog.additionalData.end());
            }
        }
        co_return;
    }());
}

TEST_F(LogServiceHandlerTest, CperMapperAttachesProcessedExtension)
{
    sdbusplus::async::context ctx;
    auto handler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
    auto collection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kEventlogEntryCollectionJson);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await handler->commit(collection);
    }());

    ASSERT_EQ(2, logManager.logs->size());
    Log log = (*logManager.logs)[1];

    auto extensions = extensionsOf(log);
    ASSERT_TRUE(extensions.contains(kProcessedInterface));
    const auto& processed = extensions.at(kProcessedInterface);

    // The entry declares CPERSection, so the section GUID is the applicable
    // one -- but this vendor supplied both and both are carried through.
    EXPECT_EQ("xyz.openbmc_project.Logging.CPER.Types.ContentType.CPERSection",
              processed.at("DiagnosticDataType").get<std::string>());
    EXPECT_EQ("3d61a466-ab40-409a-a698-f362d464b38f",
              processed.at("NotificationType").get<std::string>());
    EXPECT_EQ("6d5244f2-2712-11ec-bea7-cb3fdb95c786",
              processed.at("SectionType").get<std::string>());

    // The `CPER` AdditionalData string stays until consumers that parse it out
    // of messageArgs have migrated to the extension.
    EXPECT_FALSE(log.additionalData["CPER"].empty());
}

TEST_F(LogServiceHandlerTest, CperMapperCarriesOemAndRecordContentType)
{
    // Modelled on a real Anacapa AMC payload.
    nlohmann::json amd;
    amd["@odata.type"] = "#AMD_LogEntry.v0_0_7.AMD_LogEntry";
    amd["RackUnitPosition"] = "C01";
    nlohmann::json afid;
    afid["AFID"] = 11347;
    afid["Description"] = "CPU RAS Fatal Error";
    amd["AMDFieldIdentifiers"] = nlohmann::json::array({afid});

    nlohmann::json cper;
    cper["NotificationType"] = "FE6FF5E8-9C91-C54C-BA88-65ABE14913BB";
    cper["Oem"]["AMD"] = amd;

    nlohmann::json member;
    member["@odata.id"] =
        "/redfish/v1/Systems/System0/LogServices/EventLog/Entries/201";
    member["@odata.type"] = "#LogEntry.v1_15_0.LogEntry";
    member["Created"] = "2025-01-01T12:00:00+00:00";
    member["EntryType"] = "Event";
    member["Id"] = "201";
    member["MessageId"] = "Platform.1.0.PlatformError";
    member["Severity"] = "Critical";
    member["DiagnosticDataType"] = "CPER";
    member["CPER"] = cper;

    sdbusplus::async::context ctx;
    auto handler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
    auto collection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            oneEntryCollection(member));

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await handler->commit(collection);
    }());

    ASSERT_EQ(1, logManager.logs->size());
    Log log = (*logManager.logs)[0];
    EXPECT_EQ("xyz.openbmc_project.State.CPER.GenericCPERFault", log.message);

    auto extensions = extensionsOf(log);
    ASSERT_TRUE(extensions.contains(kProcessedInterface));
    const auto& processed = extensions.at(kProcessedInterface);

    EXPECT_EQ("xyz.openbmc_project.Logging.CPER.Types.ContentType.CPER",
              processed.at("DiagnosticDataType").get<std::string>());
    EXPECT_EQ("FE6FF5E8-9C91-C54C-BA88-65ABE14913BB",
              processed.at("NotificationType").get<std::string>());
    // The vendor omitted the section GUID; the interface documents an empty
    // string as "not applicable or unavailable".
    EXPECT_EQ("", processed.at("SectionType").get<std::string>());

    // Oem is a{ss}: each vendor namespace maps to its json object serialized
    // as a string, so it survives without the interface knowing the schema.
    ASSERT_TRUE(processed.at("Oem").contains("AMD"));
    auto roundTripped =
        nlohmann::json::parse(processed.at("Oem").at("AMD").get<std::string>());
    EXPECT_EQ("C01", roundTripped.at("RackUnitPosition").get<std::string>());
    EXPECT_EQ(11347,
              roundTripped.at("AMDFieldIdentifiers")[0].at("AFID").get<int>());
}

TEST_F(LogServiceHandlerTest, CperMapperExtendsWarningsToo)
{
    nlohmann::json member;
    member["@odata.id"] =
        "/redfish/v1/Systems/System0/LogServices/EventLog/Entries/202";
    member["@odata.type"] = "#LogEntry.v1_15_0.LogEntry";
    member["Created"] = "2025-01-01T12:00:00+00:00";
    member["EntryType"] = "Event";
    member["Id"] = "202";
    member["MessageId"] = "Platform.1.0.PlatformError";
    member["Severity"] = "Warning";
    member["CPER"]["NotificationType"] = "09a9d5ac-5204-4214-96e5-94992e752bcd";

    sdbusplus::async::context ctx;
    auto handler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
    auto collection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            oneEntryCollection(member));

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await handler->commit(collection);
    }());

    ASSERT_EQ(1, logManager.logs->size());
    Log log = (*logManager.logs)[0];
    EXPECT_EQ("xyz.openbmc_project.State.CPER.GenericCPERWarning", log.message);

    auto extensions = extensionsOf(log);
    ASSERT_TRUE(extensions.contains(kProcessedInterface));
    const auto& processed = extensions.at(kProcessedInterface);

    // No DiagnosticDataType on the entry: one carrying a notification GUID is
    // a whole record, which is the default.
    EXPECT_EQ("xyz.openbmc_project.Logging.CPER.Types.ContentType.CPER",
              processed.at("DiagnosticDataType").get<std::string>());
    EXPECT_EQ("09a9d5ac-5204-4214-96e5-94992e752bcd",
              processed.at("NotificationType").get<std::string>());
}

namespace
{
// A CPER section as NVIDIA's HMC reports it: decoded fields in `CPER`, the
// binary record base64-encoded in `DiagnosticData`.
nlohmann::json nvidiaCperSection(const std::string& diagnosticDataType,
                                 const std::string& diagnosticData)
{
    nlohmann::json member;
    member["@odata.id"] =
        "/redfish/v1/Systems/HGX_Baseboard_0/LogServices/EventLog/Entries/203";
    member["@odata.type"] = "#LogEntry.v1_15_0.LogEntry";
    member["Created"] = "2026-12-04T11:20:47-08:00";
    member["EntryType"] = "Event";
    member["Id"] = "203";
    member["MessageId"] = "Platform.1.0.PlatformError";
    member["Severity"] = "Critical";
    member["DiagnosticDataType"] = diagnosticDataType;
    member["DiagnosticData"] = diagnosticData;
    member["CPER"]["SectionType"] = "9068e568-6ca0-11f0-aeaf-159343591eac";
    member["CPER"]["Oem"]["Nvidia"]["NvidiaEvent"]["EventHeader"]["Signature"] =
        "CRASHDUMP-ID";
    return member;
}
} // namespace

// The default mapper, as GB200/GB300 register it through grace_cpu, keeps the
// decoded fields but not the binary record.
TEST_F(LogServiceHandlerTest, CperMapperDropsRawRecordByDefault)
{
    sdbusplus::async::context ctx;
    auto handler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
    auto collection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            oneEntryCollection(
                nvidiaCperSection("CPERSection", "Q1BFUgEB//8=")));

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await handler->commit(collection);
    }());

    ASSERT_EQ(1, logManager.logs->size());
    auto extensions = extensionsOf((*logManager.logs)[0]);
    EXPECT_TRUE(extensions.contains(kProcessedInterface));
    EXPECT_FALSE(extensions.contains(kRawInterface));
}

namespace
{
// Commit one entry through a CperMapper configured as vera_cpu registers it.
void mapKeepingRawRecord(const nlohmann::json& member)
{
    auto entry = redfish_binding::LogEntry::parseLogEntry(member.dump());
    CperMapper mapper(CperMapper::RawRecord::Keep);
    ASSERT_TRUE(mapper.canHandle(entry));
    mapper.map(entry);
}
} // namespace

TEST_F(LogServiceHandlerTest, CperMapperKeepsRawRecordFromDiagnosticData)
{
    // "Q1BFUgEB//8=" is the record header "CPER", revision 0x0101, and the
    // 0xFFFF signature-end marker.
    mapKeepingRawRecord(nvidiaCperSection("CPERSection", "Q1BFUgEB//8="));

    ASSERT_EQ(1, logManager.logs->size());
    auto extensions = extensionsOf((*logManager.logs)[0]);
    EXPECT_TRUE(extensions.contains(kProcessedInterface));
    ASSERT_TRUE(extensions.contains(kRawInterface));
    const std::vector<uint8_t> expected{'C',  'P',  'E',  'R',
                                        0x01, 0x01, 0xff, 0xff};
    EXPECT_EQ(
        expected,
        extensions.at(kRawInterface).at("Data").get<std::vector<uint8_t>>());
}

// Malformed base64 (bad characters, extra padding, trailing data), and
// DiagnosticData typed as something other than CPER, carry no raw record even
// when kept; the decoded fields still go out.
TEST_F(LogServiceHandlerTest, CperMapperKeepsNoRawWithoutCperDiagnosticData)
{
    for (const auto& [diagnosticDataType, diagnosticData] :
         std::vector<std::pair<std::string, std::string>>{
             {"CPERSection", "not base64!"},
             {"CPERSection", "TQ==="},
             {"CPERSection", "TQ==junk"},
             {"OEM", "Q1BFUgEB//8="}})
    {
        logManager.logs->clear();
        mapKeepingRawRecord(
            nvidiaCperSection(diagnosticDataType, diagnosticData));

        ASSERT_EQ(1, logManager.logs->size()) << diagnosticData;
        auto extensions = extensionsOf((*logManager.logs)[0]);
        EXPECT_TRUE(extensions.contains(kProcessedInterface)) << diagnosticData;
        EXPECT_FALSE(extensions.contains(kRawInterface)) << diagnosticData;
    }
}

// Anacapa registers InstinctCperMapper, not CperMapper, so drive it directly
// rather than through the shared registry -- both claim priority 100 and both
// canHandle any entry with a CPER object.
TEST_F(LogServiceHandlerTest, InstinctCperMapperSurvivesMissingLogEntryOem)
{
    nlohmann::json member;
    member["@odata.id"] =
        "/redfish/v1/Systems/Accelerators/LogServices/EventLog/Entries/9001";
    member["@odata.type"] = "#LogEntry.v1_16_0.LogEntry";
    member["Created"] = "2026-09-01T23:30:00+00:00";
    member["Id"] = "9001";
    member["Severity"] = "Critical";
    member["MessageId"] = "Platform.1.0.PlatformError";
    member["DiagnosticDataType"] = "CPER";
    // Vendor OEM data hangs off the CPER object. There is deliberately no
    // LogEntry-level `Oem`: reading that one and dereferencing the resulting
    // empty optional used to abort the daemon outright.
    member["CPER"]["NotificationType"] =
        "FE6FF5E8-9C91-C54C-BA88-65ABE14913BB";
    member["CPER"]["Oem"]["AMD"]["RackUnitPosition"] = "C01";

    auto entry = redfish_binding::LogEntry::parseLogEntry(member.dump());

    sdbusplus::async::context ctx;
    InstinctCperMapper mapper(ctx, "127.0.0.1:8080");

    ASSERT_TRUE(mapper.canHandle(entry));
    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        mapper.map(entry);
        // map() hands the commit to a spawned task; give it a turn.
        co_await sdbusplus::async::sleep_for(ctx,
                                             std::chrono::milliseconds(200));
    }());

    ASSERT_EQ(1, logManager.logs->size());
    Log log = (*logManager.logs)[0];

    auto extensions = extensionsOf(log);
    ASSERT_TRUE(extensions.contains(kProcessedInterface));
    const auto& processed = extensions.at(kProcessedInterface);

    EXPECT_EQ("xyz.openbmc_project.Logging.CPER.Types.ContentType.CPER",
              processed.at("DiagnosticDataType").get<std::string>());
    EXPECT_EQ("FE6FF5E8-9C91-C54C-BA88-65ABE14913BB",
              processed.at("NotificationType").get<std::string>());

    // The OEM block must come from CPER.Oem, not the absent LogEntry.Oem.
    ASSERT_TRUE(processed.at("Oem").contains("AMD"));
    auto amd =
        nlohmann::json::parse(processed.at("Oem").at("AMD").get<std::string>());
    EXPECT_EQ("C01", amd.at("RackUnitPosition").get<std::string>());
}

TEST_F(LogServiceHandlerTest, NonCperEntryGetsNoProcessedExtension)
{
    sdbusplus::async::context ctx;
    auto handler =
        std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
    auto collection =
        redfish_binding::LogEntryCollection::parseLogEntryCollection(
            kEventlogEntryCollectionJson);

    runAsync(ctx, [&]() -> sdbusplus::async::task<> {
        co_await handler->commit(collection);
    }());

    ASSERT_EQ(2, logManager.logs->size());
    // Entry 101 carries no CPER object, so CperMapper never sees it and
    // nothing attaches the extension.
    EXPECT_FALSE(
        extensionsOf((*logManager.logs)[0]).contains(kProcessedInterface));
}

} // namespace redfish_client::core
