#include <redfish_client/core/log_service_handler.hpp>
#include <redfish_client/core/log_entry_mapper_registry.hpp>


#include <nlohmann/json.hpp>
#include <phosphor-logging/commit.hpp>
#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/async/timer.hpp>
#include <xyz/openbmc_project/State/CPER/event.hpp>

#include <chrono>
#include <exception>
#include <filesystem>
#include <format>
#include <iterator>
#include <memory>
#include <optional>
#include <regex>
#include <sstream>
#include <unordered_set>
#include <vector>

PHOSPHOR_LOG2_USING;

namespace redfish_client::core
{

namespace
{

auto loop(sdbusplus::async::context& ctx,
          std::vector<std::unique_ptr<LogServiceHandler>> handlers,
          size_t intervalMilliseconds) -> sdbusplus::async::task<void>
{
    while (!ctx.stop_requested())
    {
        for (auto& handler : handlers)
        {
            co_await handler->load();
        }
        co_await sdbusplus::async::sleep_for(
            ctx, std::chrono::milliseconds(intervalMilliseconds));
    }
    co_return;
}

} // namespace

auto LogServiceHandler::run(
    sdbusplus::async::context& ctx, const std::string& host,
    const LogServiceConfig& config, const std::string& persistDir)
    -> sdbusplus::async::task<void>
{
    std::vector<std::unique_ptr<LogServiceHandler>> handlers;
    for (const auto& url : config.urls)
    {
        handlers.push_back(std::make_unique<LogServiceHandler>(
            ctx, std::format("http://{}{}", host, url),
            config.skipHistoricalEntriesThresholdSeconds, persistDir));
    }
    ctx.spawn(loop(ctx, std::move(handlers), config.intervalMilliseconds));
    co_return;
}

auto LogServiceHandler::load() -> sdbusplus::async::task<>
{
    std::string logEntryJson;

    try
    {
        auto response = co_await httpHandle->get(ctx);
        if (response.code != 200)
        {
            throw std::runtime_error(
                std::format("Http response error code: {}", response.code));
        }
        logEntryJson = response.body;
    }
    catch (const std::exception& exn)
    {
        info("Exception while querying url {EXC}", "EXC", exn.what());
        debug("Exception while querying url: {URL}", "URL", url.c_str());
        co_return;
    };

    try
    {
        auto logEntryCollection =
            redfish_binding::LogEntryCollection::parseLogEntryCollection(
                logEntryJson);
        bool pageFailed = !co_await loadNextLink(logEntryCollection);
        if (pageFailed && !committedEntries.isLoaded())
        {
            co_return;
        }
        co_await commit(logEntryCollection);
    }
    catch (const std::exception& exn)
    {
        info("Exception while parsing url response {EXC}", "EXC", exn.what());
        debug("Exception while parsing url response: {URL}", "URL",
              url.c_str());
    };
}

auto LogServiceHandler::loadNextLink(
    redfish_binding::LogEntryCollection::LogEntryCollection& collection)
    -> sdbusplus::async::task<bool>
{
    constexpr size_t maxPages = 20;

    std::unordered_set<std::string> visitedUrls{url};

    auto& firstNextLink = collection.getMembersOdataNextLink();
    std::string nextPageUrl =
        firstNextLink.hasValue() && !firstNextLink.value().empty()
            ? buildNextPageUrl(url, firstNextLink.value())
            : std::string{};

    while (!nextPageUrl.empty() && visitedUrls.insert(nextPageUrl).second)
    {
        if (visitedUrls.size() > maxPages)
        {
            warning(
                "Stopped following Members@odata.nextLink of {URL} after {PAGES} pages",
                "URL", url, "PAGES", maxPages);
            co_return true;
        }

        std::string logEntryJson;

        try
        {
            AsyncHttpHandle pageHandle(nextPageUrl);
            auto response = co_await pageHandle.get(ctx);
            if (response.code != 200)
            {
                throw std::runtime_error(
                    std::format("Http response error code: {}", response.code));
            }
            logEntryJson = response.body;
        }
        catch (const std::exception& exn)
        {
            info("Exception while querying url {URL}: {EXC}", "URL",
                 nextPageUrl, "EXC", exn.what());
            co_return false;
        };

        try
        {
            auto pageCollection =
                redfish_binding::LogEntryCollection::parseLogEntryCollection(
                    logEntryJson);

            auto& dstMembers = collection.getMembers();
            auto& srcMembers = pageCollection.getMembers();
            if (srcMembers.hasValue())
            {
                if (!dstMembers.hasValue())
                {
                    dstMembers.setValue(nlohmann::json::array());
                }
                auto& dstVec = dstMembers.value();
                auto& srcVec = srcMembers.value();
                dstVec.insert(dstVec.end(),
                              std::make_move_iterator(srcVec.begin()),
                              std::make_move_iterator(srcVec.end()));
            }

            auto& nextLink = pageCollection.getMembersOdataNextLink();
            nextPageUrl = nextLink.hasValue() && !nextLink.value().empty()
                              ? buildNextPageUrl(url, nextLink.value())
                              : std::string{};
        }
        catch (const std::exception& exn)
        {
            info("Exception while parsing url response {URL}: {EXC}", "URL",
                 nextPageUrl, "EXC", exn.what());
            co_return false;
        };
    }
    co_return true;
}

auto LogServiceHandler::commit(
    redfish_binding::LogEntryCollection::LogEntryCollection& collection)
    -> sdbusplus::async::task<>
{
    std::optional<size_t> historicalThresholdSeconds;
    if (!committedEntries.isLoaded() && !committedEntries.load())
    {
        historicalThresholdSeconds = skipHistoricalEntriesThresholdSeconds;
    }
    auto& maybeMembers = collection.getMembers();
    if (maybeMembers.hasValue())
    {
        for (auto& member : maybeMembers.value())
        {
            commit(member, historicalThresholdSeconds);
            // Suspend this task so it is rescheduled, giving pending
            // work (d-bus queries etc) a chance to execute
            co_await sdbusplus::async::execution::schedule(
                get_scheduler(ctx));
        }
    }
}

void LogServiceHandler::commit(redfish_binding::LogEntry::LogEntry& entry,
                               std::optional<size_t> historicalThresholdSeconds)
{
    namespace CPER = sdbusplus::error::xyz::openbmc_project::state::CPER;

    if (!entry.getId().hasValue())
    {
        return;
    }
    const auto& entryId = entry.getId().value();
    if (!entry.getCreated().hasValue())
    {
        return;
    }
    const auto& timestamp = entry.getCreated().value();
    bool shouldSkip = false;
    if (historicalThresholdSeconds.has_value())
    {
        std::istringstream ss(timestamp);
        std::chrono::system_clock::time_point tp;
        // Parse ISO 8601 timestamp (e.g., "2025-01-01T12:00:00+00:00")
        // %F=date, %T=time, %Ez=colon-separated UTC offset
        ss >> std::chrono::parse("%FT%T%Ez", tp);
        if (ss.fail())
        {
            warning(
                "Failed to parse timestamp for log entry {ENTRY_ID}: {TIMESTAMP}",
                "ENTRY_ID", entryId, "TIMESTAMP", timestamp);
            shouldSkip = true;
        }
        else if (std::chrono::system_clock::now() - tp >
                 std::chrono::seconds(*historicalThresholdSeconds))
        {
            shouldSkip = true;
        }
    }
    if (!committedEntries.update(entryId, timestamp) || shouldSkip)
    {
        return;
    }
    try
    {
        auto& mapper = LogEntryMapperRegistry::instance().resolve(entry);
        mapper.map(entry);
    }
    catch (const std::exception& e)
    {
        error(
            "Could not commit event log entry for entry id {ENTRY_ID}: {ERROR}",
            "ENTRY_ID", entryId, "ERROR", e);
        return;
    }
}

std::string LogServiceHandler::getPersistPath(const std::string& url,
                                              const std::string& persistDir)
{
    return persistDir.empty()
               ? ""
               : std::filesystem::path(persistDir) /
                     std::filesystem::path(std::regex_replace(
                         url, std::regex("[^a-zA-Z0-9]"), "_"));
}

std::string LogServiceHandler::buildNextPageUrl(const std::string& baseUrl,
                                                const std::string& nextLink)
{
    auto schemeEnd = baseUrl.find("://");
    if (schemeEnd != std::string::npos)
    {
        std::string origin =
            baseUrl.substr(0, baseUrl.find('/', schemeEnd + 3));
        if (nextLink.starts_with('/') && !nextLink.starts_with("//"))
        {
            return origin + nextLink;
        }
        if (nextLink.starts_with(origin) &&
            (nextLink.size() == origin.size() ||
             nextLink[origin.size()] == '/' || nextLink[origin.size()] == '?'))
        {
            return nextLink;
        }
    }
    warning("Not following Members@odata.nextLink {LINK} of {URL}", "LINK",
            nextLink, "URL", baseUrl);
    return {};
}

} // namespace redfish_client::core
