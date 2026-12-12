#pragma once

#include "common/transport.hpp"
#include "dbus/EventLogger.hpp"
#include "Handler.hpp"

#include <exec/async_scope.hpp>
#include <sdeventplus/event.hpp>
#include <sdeventplus/utility/timer.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace ccid {

class EventHandler
{
  public:
    /** @brief Construct the CCI Event Notification handler.
     *  @param[in] event Event loop that runs the poll timers.
     *  @param[in] transport MCTP transport used to ACK notifications.
     *  @param[in] requesterHandler Runs the CCI commands of a drain.
     */
    EventHandler(sdeventplus::Event& event, Transport& transport,
                 requester::Handler& requesterHandler);

    /** @brief Record the inventory object path used as the Source of the
     *         events logged for an endpoint.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] path Inventory (or MCTP endpoint) object path.
     */
    void setSource(Eid eid, std::string path)
    {
        sources[eid] = std::move(path);
    }

    /** @brief Forget the Source of an endpoint that was removed.
     *  @param[in] eid MCTP endpoint ID.
     */
    void removeSource(Eid eid)
    {
        sources.erase(eid);
        polls.erase(eid);
        pollingSuspended.erase(eid);
        eventsOff.erase(eid);
    }

    /** @brief Turn event handling of an endpoint on or off. Off still
     *         ACKs Event Notifications but reads no log.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] on Whether ccid handles the endpoint's events.
     */
    void setEventHandling(Eid eid, bool on)
    {
        if (on)
            eventsOff.erase(eid);
        else
            eventsOff.insert(eid);
    }

    /** @brief Stop polling an endpoint while mctpd recovers it, so polls
     *         do not pile up timeouts on an unreachable device.
     *  @param[in] eid MCTP endpoint ID.
     */
    void suspendPolling(Eid eid)
    {
        pollingSuspended.insert(eid);
    }

    /** @brief Resume polling an endpoint after suspendPolling().
     *  @param[in] eid MCTP endpoint ID.
     */
    void resumePolling(Eid eid)
    {
        pollingSuspended.erase(eid);
    }

    /** @brief Poll the event logs of an endpoint in Polling event mode.
     *
     *  Every interval the logs are drained through requestDrain(), so a
     *  poll never races another drain of the same endpoint. Calling it
     *  again replaces the logs and interval.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] logs Event log bitmap (bit n = event log n).
     *  @param[in] interval Time between two polls; must not be zero.
     */
    void startPolling(Eid eid, uint16_t logs, std::chrono::seconds interval);

    /** @brief Stop polling an endpoint, e.g. in Notification event mode.
     *  @param[in] eid MCTP endpoint ID.
     */
    void stopPolling(Eid eid)
    {
        polls.erase(eid);
    }

    /** @brief ACK and schedule draining for an Event Notification request.
     *  @param[in] request CCI request received from a device.
     */
    void handleNotification(const Request& request);

    /** @brief Drain the event logs selected by `logs` for an endpoint.
     *
     *  At most one drain runs per endpoint: a request that arrives while one
     *  is running is merged into it and runs right after, so two drains
     *  never read and clear the same records.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] logs Event log bitmap (bit n = event log n).
     */
    void requestDrain(Eid eid, uint16_t logs);

  private:
    /** @brief Run drainAll() until no logs are queued for the endpoint.
     *  @param[in] eid MCTP endpoint ID.
     *  @return 0 on success, otherwise the first drain error.
     */
    sdbusplus::async::task<int> drainLoop(Eid eid);

    /** @brief Drain all event logs selected by a notification bitmap.
     *  @param[in] eid Source MCTP endpoint ID.
     *  @param[in] flags Event log notification bitmap.
     *  @return 0 on success, otherwise a CCI or decode error code.
     */
    sdbusplus::async::task<int> drainAll(Eid eid, uint16_t flags);

    sdeventplus::Event& event;
    Transport&         transport;
    requester::Handler& requesterHandler;
    EventLogger        eventLogger;
    std::map<Eid, std::string> sources;

    struct DrainState
    {
        bool draining = false;   // a drainLoop() runs for the endpoint
        uint16_t queuedLogs = 0; // logs requested, not being drained yet
    };
    // std::map: references stay valid while drainLoop() is suspended.
    std::map<Eid, DrainState> drains;
    exec::async_scope  notificationScope;

    using PollTimer =
        sdeventplus::utility::Timer<sdeventplus::ClockId::Monotonic>;
    // Endpoints in Polling mode; a timer's callback drains its logs.
    std::map<Eid, std::unique_ptr<PollTimer>> polls;
    std::set<Eid> pollingSuspended; // not polled while recovering
    std::set<Eid> eventsOff;        // no EventMode: logs are left alone
};

} // namespace ccid
