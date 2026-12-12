#pragma once

#include "common/transport.hpp"
#include "common/utils.hpp"
#include "EventHandler.hpp"
#include "Handler.hpp"

#include <exec/async_scope.hpp>
#include <sdbusplus/bus.hpp>
#include <sdbusplus/bus/match.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>

namespace ccid {

/** @brief How ccid learns about new event records of a device. */
enum class EventMode
{
    Disabled,     // EventMode not set: notifications off, no polling
    Notification, // device sends Event Notification (0x0106)
    Polling,      // device notifications off; ccid polls the event logs
};

/** @brief Event settings of a CCIDevice entity-manager record. */
struct CciDeviceSettings
{
    EventMode mode = EventMode::Disabled;
    // MCTPEventInterruptPolicy, or logs 0-3 in Polling mode.
    uint16_t logs = utils::pollingEventLogs;
    // PollingIntervalSec; in Notification mode only the fallback.
    std::optional<std::chrono::seconds> pollingInterval;
};

class DeviceManager
{
  public:
    /** @brief Construct the CCI MCTP endpoint lifecycle manager.
     *  @param[in] bus System D-Bus connection.
     *  @param[in] requesterHandler CCI request lifecycle handler.
     *  @param[in] handler Incoming CCI event handler.
     */
    DeviceManager(sdbusplus::bus_t& bus, requester::Handler& requesterHandler,
                  EventHandler& handler);
    ~DeviceManager();

    DeviceManager(const DeviceManager&) = delete;
    DeviceManager& operator=(const DeviceManager&) = delete;

    /** @brief Subscribe to the MCTP endpoint signals, then set up the
     *         CCI endpoints that already exist. */
    void start();

  private:
    /** @brief Get all registered MCTP endpoint objects.
     *  @return ObjectMapper MCTP endpoint subtree response.
     */
    GetSubTreeResponse getMctpEndpoints() const;
    /** @brief Process an MCTP InterfacesAdded signal.
     *  @param[in] msg InterfacesAdded D-Bus signal message.
     */
    void discoverEndpoints(sdbusplus::message_t& msg);
    /** @brief Process an MCTP InterfacesRemoved signal.
     *  @param[in] msg InterfacesRemoved D-Bus signal message.
     */
    void removeEndpoints(sdbusplus::message_t& msg);
    /** @brief Process an mctpd Endpoint1 PropertiesChanged signal.
     *
     *  Degraded suspends polling. Back to Available re-initialises the
     *  device, which may have reset and lost its timestamp and policy.
     *  @param[in] msg PropertiesChanged D-Bus signal message.
     */
    void connectivityChanged(sdbusplus::message_t& msg);
    /** @brief Ask mctpd to recover an endpoint whose command timed out.
     *  @param[in] eid MCTP endpoint ID.
     */
    void endpointTimedOut(Eid eid);
    /** @brief Track a CCI endpoint, initialising it once it is Available.
     *  @param[in] path Endpoint D-Bus object path.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] net MCTP network ID.
     */
    void addCciEndpoint(const std::string& path, Eid eid, NetworkId net);
    /** @brief Read whether mctpd reports the endpoint as Available.
     *  @param[in] path Endpoint D-Bus object path.
     *  @return false when Degraded; true otherwise, or when unknown.
     */
    bool isAvailable(const std::string& path) const;
    /** @brief Run initDevice(), or queue one more run if it is running.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] net MCTP network ID.
     */
    void spawnInit(Eid eid, NetworkId net);
    /** @brief Search for an endpoint's configured_by inventory configuration.
     *  @param[in] net MCTP network ID.
     *  @param[in] eid MCTP endpoint ID.
     *  @return Associated CXL CCI configuration path and service.
     */
    CciDeviceConfiguration searchConfigurationFor(uint32_t net, Eid eid) const;
    /** @brief Read the event settings of a CCIDevice configuration.
     *  @param[in] configuration Associated CCIDevice configuration.
     *  @return Configured settings; a missing or invalid property keeps
     *          its default.
     */
    CciDeviceSettings readDeviceSettings(
        const CciDeviceConfiguration& configuration) const;
    /** @brief Construct the MCTPReactor configured_by association path.
     *  @param[in] net MCTP network ID.
     *  @param[in] eid MCTP endpoint ID.
     *  @return Association D-Bus object path.
     */
    std::string constructMctpReactorObjectPath(uint32_t net, Eid eid) const;
    /** @brief Determine whether an endpoint supports CXL CCI MCTP messages.
     *  @param[in] service D-Bus service implementing the endpoint.
     *  @param[in] path Endpoint D-Bus object path.
     *  @param[out] eid Discovered MCTP endpoint ID.
     *  @param[out] net Discovered MCTP network ID.
     *  @return true when message type 0x08 is supported.
     */
    bool isCciEndpoint(const std::string& service,
                       const std::string& path,
                       Eid& eid, uint32_t& net) const;
    /** @brief Initialize CCI timestamp and MCTP notification policy.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] net MCTP network ID.
     *  @return 0 on success, otherwise a CCI or transport error code.
     */
    sdbusplus::async::task<int> initDevice(Eid eid, uint32_t net);

    sdbusplus::bus_t&    bus;
    requester::Handler&  requesterHandler;
    EventHandler&        handler;

    exec::async_scope                        initScope;
    std::unique_ptr<sdbusplus::bus::match_t> addedMatch;
    std::unique_ptr<sdbusplus::bus::match_t> removedMatch;
    std::unique_ptr<sdbusplus::bus::match_t> connectivityMatch;
    std::map<Eid, NetworkId> existingCciEndpoints;
    std::set<Eid> recovering;   // Degraded, waiting for Available
    std::set<Eid> initializing; // initDevice() running
    std::set<Eid> initQueued;   // run initDevice() again when it finishes
    std::map<Eid, std::chrono::steady_clock::time_point> lastRecover;
};

} // namespace ccid
