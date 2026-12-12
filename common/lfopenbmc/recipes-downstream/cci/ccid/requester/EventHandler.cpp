#include "EventHandler.hpp"

#include "common/cxlmi.hpp"
#include "common/utils.hpp"

#include <endian.h>

#include <phosphor-logging/lg2.hpp>

#include <cstring>
#include <utility>
#include <variant>
#include <vector>

PHOSPHOR_LOG2_USING;

namespace ccid {
namespace
{
// Bounds a drain in case a device's Clear does not clear.
constexpr unsigned maxReadsPerLog = 256;
} // namespace

EventHandler::EventHandler(sdeventplus::Event& event, Transport& transport,
                           requester::Handler& requesterHandler) :
    event(event), transport(transport), requesterHandler(requesterHandler)
{}

void EventHandler::startPolling(Eid eid, uint16_t logs,
                                std::chrono::seconds interval)
{
    polls.erase(eid);
    if (!logs || interval.count() <= 0)
        return;
    info("EID {EID}: polling event logs {LOGS} every {SEC} s", "EID",
         static_cast<int>(eid), "LOGS", lg2::hex, logs, "SEC",
         interval.count());
    // The timer is destroyed with its entry, so the callback never sees
    // an endpoint that stopped polling.
    auto timer = std::make_unique<PollTimer>(
        event,
        [this, eid, logs](PollTimer&) {
            if (!pollingSuspended.contains(eid))
                requestDrain(eid, logs);
        },
        std::chrono::duration_cast<PollTimer::Duration>(interval));
    polls.emplace(eid, std::move(timer));
}

void EventHandler::handleNotification(const Request& request)
{
    // Event Notification, opcode 0106h (CXL r3.1 section 8.2.9.2.8)
    constexpr uint8_t eventsCmdSet = 0x01;
    constexpr uint8_t eventNotificationCmd = 0x06;
    if (request.commandSet != eventsCmdSet ||
        request.command != eventNotificationCmd)
        return;

    const Eid eid = request.eid;
    info("EID {EID}: Event Notification received, sending ACK",
         "EID", static_cast<int>(eid));
    // ACK immediately - device retransmits every 1 ms without response
    transport.sendResponse(request);

    if (eventsOff.contains(eid))
    {
        info("EID {EID}: event handling is off, not reading the event logs",
             "EID", static_cast<int>(eid));
        return;
    }

    uint16_t flags = 0;
    if (request.payload.size() >= sizeof(flags))
        std::memcpy(&flags, request.payload.data(), sizeof(flags));
    flags = le16toh(flags);

    info("EID {EID}: event flags={FLAGS}, draining flagged logs",
         "EID", static_cast<int>(eid), "FLAGS", lg2::hex, flags);
    requestDrain(eid, flags);
}

void EventHandler::requestDrain(Eid eid, uint16_t logs)
{
    auto& state = drains[eid];
    state.queuedLogs |= logs;
    if (state.draining)
        return;

    state.draining = true;
    namespace ex = sdbusplus::async::execution;
    notificationScope.spawn(drainLoop(eid) | ex::then([eid](int rc) {
        if (rc)
            error("CXL event drain failed for EID {EID}, rc={RC} ({WHAT})",
                  "EID", static_cast<unsigned>(eid), "RC", rc, "WHAT",
                  cxlmi::describeRc(rc));
    }));
}

sdbusplus::async::task<int> EventHandler::drainLoop(Eid eid)
{
    auto& state = drains[eid];
    int rc = 0;
    while (state.queuedLogs)
    {
        const uint16_t logs = std::exchange(state.queuedLogs, 0);
        rc = co_await drainAll(eid, logs);
        if (rc)
            break;
    }
    // On error, drop the queued logs; the next request starts over.
    state.queuedLogs = 0;
    state.draining = false;
    co_return rc;
}

sdbusplus::async::task<int> EventHandler::drainAll(Eid eid, uint16_t flags)
{
    using cxl::EventLog;
    // Copy: the endpoint may be removed while this coroutine is suspended.
    const auto it = sources.find(eid);
    const std::string source =
        it != sources.end() ? it->second : std::string(utils::mctpPath);
    // Logs 0..3 = Informational..Fatal. Never touch log 4 (Dynamic Capacity):
    // its records are requests the host must answer, so the BMC must not
    // read-and-clear them. DeviceManager does not enable its notification
    // either; this guards against a device that sends it anyway.
    if (flags & (1u << static_cast<uint8_t>(EventLog::DynCap)))
        info("EID {EID}: ignoring Dynamic Capacity event log notification",
             "EID", static_cast<int>(eid));
    for (uint8_t logId = 0; logId < static_cast<uint8_t>(EventLog::DynCap);
         ++logId)
    {
        if (!(flags & (1u << logId)))
            continue;

        const auto log = static_cast<EventLog>(logId);
        bool moreRecords = true;
        unsigned reads = 0;
        size_t cleared = 0;
        int rc = 0;
        while (moreRecords && reads < maxReadsPerLog)
        {
            ++reads;
            auto r = co_await requesterHandler.send<cxlmi::GetEventRecordsResult>(
                eid, [log](cxlmi_endpoint* ep, auto& out) {
                    return cxlmi::getEventRecords(ep, log, out);
                });
            if (r.rc)
            {
                rc = r.rc;
                break;
            }

            const auto& result = r.value;
            if (result.overflow)
                warning("EID {EID}: event log {LOG} overflowed, {N} record(s) "
                        "lost between {FIRST} and {LAST} ns",
                        "EID", static_cast<int>(eid), "LOG", logId, "N",
                        result.overflowErrorCount, "FIRST",
                        result.firstOverflowTimestamp, "LAST",
                        result.lastOverflowTimestamp);
            if (result.records.empty())
            {
                moreRecords = false;
                break;
            }

            // Record every event first; clear only once all of them are in
            // phosphor-logging, otherwise a failed Create would lose events.
            bool allLogged = true;
            for (const auto& rec : result.records)
            {
                if (!eventLogger.log(source, rec))
                {
                    allLogged = false;
                    break;
                }
            }
            if (!allLogged)
            {
                rc = -EIO;
                break;
            }

            std::vector<uint16_t> handles;
            handles.reserve(result.records.size());
            for (const auto& rec : result.records)
                handles.push_back(rec.handle);

            info("EID {EID}: clearing {N} records from log {LOG}",
                 "EID", static_cast<int>(eid), "N", handles.size(), "LOG", logId);
            auto cr = co_await requesterHandler.send<std::monostate>(
                eid, [log, handles](cxlmi_endpoint* ep, auto&) {
                    return cxlmi::clearEventRecords(ep, log, handles);
                });
            if (cr.rc)
            {
                rc = cr.rc;
                break;
            }
            cleared += handles.size();
            moreRecords = result.moreRecords;
        }

        if (cleared)
            info("EID {EID}: logged and cleared {N} records from log {LOG}",
                 "EID", static_cast<int>(eid), "N", cleared, "LOG", logId);
        if (rc)
            co_return rc;
        if (moreRecords)
            warning("EID {EID}: event log {LOG} still has records after "
                    "{N} reads, leaving them to the next drain",
                    "EID", static_cast<int>(eid), "LOG", logId, "N", reads);
    }
    co_return 0;
}

} // namespace ccid
