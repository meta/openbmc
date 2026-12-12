#include "DeviceManager.hpp"

#include "common/cxlmi.hpp"
#include "common/utils.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus/match.hpp>

#include <algorithm>
#include <ctime>
#include <chrono>
#include <map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <variant>
#include <vector>

PHOSPHOR_LOG2_USING;

namespace ccid {
namespace
{
constexpr int64_t timestampToleranceNs = 1'000'000'000; // 1 s
constexpr uint8_t cciMctpType = 0x08; // DSP0281
// A device that answers MCTP control (so Recover() succeeds at once) but not
// CCI would otherwise loop timeout -> Recover -> re-init every few seconds.
constexpr auto minRecoverInterval = std::chrono::seconds(60);
// A device can answer MCTP control before its CCI is ready; each attempt
// waits for the response timeout.
constexpr int identifyAttempts = 10;

/** CLOCK_REALTIME in nanoseconds since the epoch, the CCI timestamp unit. */
uint64_t nowNs()
{
    return static_cast<uint64_t>(
        std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::system_clock::now().time_since_epoch())
            .count());
}
}

DeviceManager::DeviceManager(sdbusplus::bus_t& bus,
                             requester::Handler& requesterHandler,
                             EventHandler& handler) :
    bus(bus), requesterHandler(requesterHandler), handler(handler)
{
    requesterHandler.setTimeoutCb([this](Eid eid) { endpointTimedOut(eid); });
}

DeviceManager::~DeviceManager()
{
    requesterHandler.setTimeoutCb(nullptr);
}

std::string DeviceManager::constructMctpReactorObjectPath(uint32_t net,
                                                          Eid eid) const
{
    // The MCTPReactor exposes the configured_by association on the endpoint
    // object itself, not on a synthetic /configured_by child object. Keep the
    // legacy child-path form as a compatibility fallback for older reactors.
    return utils::makeMctpEndpointPath(net, eid);
}

CciDeviceConfiguration DeviceManager::searchConfigurationFor(uint32_t net,
                                                              Eid eid) const
{
    try
    {
        utils::DBusHandler dBusHandler(bus);
        const std::string endpointPath = utils::makeMctpEndpointPath(net, eid);

        auto method = bus.new_method_call(
            "xyz.openbmc_project.MCTPReactor", endpointPath.c_str(),
            "org.freedesktop.DBus.Properties", "Get");
        method.append("xyz.openbmc_project.Association.Definitions", "Associations");
        auto reply = bus.call(method);

        std::variant<std::vector<std::tuple<std::string, std::string, std::string>>> associations;
        reply.read(associations);
        for (const auto& [forward, reverse, target] :
             std::get<std::vector<std::tuple<std::string, std::string, std::string>>>(associations))
        {
            if (forward != utils::configuredByAssociation || target.empty())
                continue;

            const auto properties = dBusHandler.getDbusPropertiesVariant<
                CciDeviceProperties>(
                    utils::entityManagerService, target.c_str(),
                    utils::cciDeviceInterface);
            if (!properties.empty())
                return {target, utils::entityManagerService};
        }

        // Compatibility fallback for older reactors that publish a
        // /configured_by child object.
        const sdbusplus::object_path associationPath(
            constructMctpReactorObjectPath(net, eid));
        const auto response = dBusHandler.getAssociatedSubTree(
            associationPath, sdbusplus::object_path(utils::inventoryPath),
            utils::mctpAssociationSearchDepth,
            std::vector<std::string>{utils::cciDeviceInterface});
        if (!response.empty() && !response.begin()->second.empty())
            return {response.begin()->first,
                    response.begin()->second.begin()->first};
    }
    catch (const std::exception& e)
    {
        error("Error getting CCI associated subtree for EID {EID}: {ERR}",
              "EID", static_cast<unsigned>(eid), "ERR", e.what());
    }
    return {};
}

CciDeviceSettings DeviceManager::readDeviceSettings(
    const CciDeviceConfiguration& configuration) const
{
    CciDeviceSettings settings;
    CciDeviceProperties props;
    try
    {
        utils::DBusHandler dBusHandler(bus);
        props = dBusHandler.getDbusPropertiesVariant<CciDeviceProperties>(
            configuration.service, configuration.path,
            utils::cciDeviceInterface);
    }
    catch (const std::exception& e)
    {
        error("Error reading CCIDevice settings at {PATH}, turning event "
              "handling off: {ERR}",
              "PATH", configuration.path, "ERR", e.what());
        return settings;
    }

    auto off = [&configuration](const char* why) {
        error("CCIDevice at {PATH}: {WHY}, turning event handling off",
              "PATH", configuration.path, "WHY", why);
        return CciDeviceSettings{};
    };

    // A non-negative integer property, whichever integer type it came as.
    auto unsignedProperty =
        [&props](const char* name) -> std::optional<uint64_t> {
        const auto it = props.find(name);
        if (it == props.end())
            return std::nullopt;
        if (const auto* v = std::get_if<uint64_t>(&it->second))
            return *v;
        if (const auto* v = std::get_if<int64_t>(&it->second); v && *v >= 0)
            return static_cast<uint64_t>(*v);
        if (const auto* v = std::get_if<uint16_t>(&it->second))
            return *v;
        return std::nullopt;
    };

    auto readInterval = [&]() -> std::optional<std::chrono::seconds> {
        const auto interval = unsignedProperty(utils::pollingIntervalProperty);
        if (!interval || *interval == 0 ||
            *interval > static_cast<uint64_t>(utils::maxPollingInterval.count()))
            return std::nullopt;
        return std::chrono::seconds(*interval);
    };
    const bool hasInterval = props.contains(utils::pollingIntervalProperty);

    const auto modeIt = props.find(utils::eventModeProperty);
    if (modeIt == props.end())
        return settings; // no EventMode: event handling off
    const auto* mode = std::get_if<std::string>(&modeIt->second);

    if (mode && *mode == utils::eventModeNotification)
    {
        const auto policy = unsignedProperty(utils::mctpEventInterruptPolicy);
        if (!policy)
            return off("Notification mode needs an MCTPEventInterruptPolicy "
                       "integer");
        // Bits 15:5 of the Event Interrupt Settings are reserved (CXL r3.1
        // Table 8-57).
        if (*policy & ~uint64_t{utils::mctpEventInterruptSettingsMask})
            return off("MCTPEventInterruptPolicy sets reserved bits 15:5");
        settings.mode = EventMode::Notification;
        settings.logs = static_cast<uint16_t>(*policy);
        // Optional fallback if the device rejects the policy.
        if (hasInterval)
        {
            settings.pollingInterval = readInterval();
            if (!settings.pollingInterval)
                return off("PollingIntervalSec is not an integer from 1 to "
                           "86400");
        }
    }
    else if (mode && *mode == utils::eventModePolling)
    {
        if (props.contains(utils::mctpEventInterruptPolicy))
            return off("MCTPEventInterruptPolicy is set in Polling mode");
        settings.pollingInterval = readInterval();
        if (!settings.pollingInterval)
            return off("Polling mode needs a PollingIntervalSec integer from "
                       "1 to 86400");
        settings.mode = EventMode::Polling;
    }
    else
    {
        return off("EventMode is neither Notification nor Polling");
    }
    return settings;
}

GetSubTreeResponse DeviceManager::getMctpEndpoints() const
{
    try
    {
        utils::DBusHandler dBusHandler(bus);
        return dBusHandler.getSubtree(
            "/", 0, std::vector<std::string>{utils::mctpEndpointInterface});
    }
    catch (const std::exception& e)
    {
        error("Error scanning MCTP endpoints: {ERR}", "ERR", e.what());
    }

    return {};
}

void DeviceManager::discoverEndpoints(sdbusplus::message_t& msg)
{
    sdbusplus::object_path path;
    std::map<std::string, std::map<std::string,
        std::variant<uint8_t, std::vector<uint8_t>>>> interfaces;
    try
    {
        msg.read(path, interfaces);
    }
    catch (const std::exception& e)
    {
        error("Error reading MCTP endpoint added message: {ERR}", "ERR", e.what());
        return;
    }

    info("InterfacesAdded: {PATH}", "PATH", std::string(path));
    if (!interfaces.contains(utils::mctpEndpointInterface))
        return;

    Eid eid = 0;
    uint32_t net = 1;
    if (isCciEndpoint(utils::mctpdService, path, eid, net))
        addCciEndpoint(path, eid, net);
}

void DeviceManager::removeEndpoints(sdbusplus::message_t& msg)
{
    std::vector<std::string> interfaces;
    try
    {
        sdbusplus::object_path path;
        msg.read(path, interfaces);
    }
    catch (const std::exception& e)
    {
        error("Error reading MCTP endpoint removed message: {ERR}", "ERR", e.what());
        return;
    }

    if (!std::ranges::contains(interfaces, utils::mctpEndpointInterface))
        return;

    std::set<Eid> currentCciEndpoints;
    for (const auto& [path, services] : getMctpEndpoints())
    {
        for (const auto& [service, _] : services)
        {
            Eid eid = 0;
            uint32_t net = 0;
            if (isCciEndpoint(service, path, eid, net))
                currentCciEndpoints.emplace(eid);
        }
    }

    for (auto it = existingCciEndpoints.begin();
         it != existingCciEndpoints.end();)
    {
        const Eid eid = it->first;
        if (currentCciEndpoints.contains(eid))
        {
            ++it;
            continue;
        }

        info("CCI endpoint removed: EID {EID}", "EID",
             static_cast<unsigned>(eid));
        requesterHandler.removeEndpoint(eid);
        handler.removeSource(eid);
        recovering.erase(eid);
        initQueued.erase(eid);
        lastRecover.erase(eid);
        it = existingCciEndpoints.erase(it);
    }
}

void DeviceManager::start()
{
    // Watch before scanning, so an endpoint added meanwhile is not missed.
    addedMatch = std::make_unique<sdbusplus::bus::match_t>(bus,
        sdbusplus::bus::match::rules::interfacesAdded() +
        sdbusplus::bus::match::rules::sender(utils::mctpdService),
        [this](sdbusplus::message_t& msg) { discoverEndpoints(msg); });

    removedMatch = std::make_unique<sdbusplus::bus::match_t>(bus,
        sdbusplus::bus::match::rules::interfacesRemoved() +
        sdbusplus::bus::match::rules::sender(utils::mctpdService),
        [this](sdbusplus::message_t& msg) { removeEndpoints(msg); });

    connectivityMatch = std::make_unique<sdbusplus::bus::match_t>(bus,
        sdbusplus::bus::match::rules::propertiesChangedNamespace(
            utils::mctpPath, utils::mctpdEndpointInterface) +
        sdbusplus::bus::match::rules::sender(utils::mctpdService),
        [this](sdbusplus::message_t& msg) { connectivityChanged(msg); });

    const auto endpoints = getMctpEndpoints();
    info("found {N} MCTP endpoint objects to scan", "N", endpoints.size());
    for (const auto& [path, services] : endpoints)
        for (const auto& [svc, _] : services)
        {
            Eid eid = 0; uint32_t net = 1;
            if (isCciEndpoint(svc, path, eid, net))
                addCciEndpoint(path, eid, net);
            else
                info("skipping non-CCI endpoint {PATH}", "PATH", path);
        }
}

void DeviceManager::addCciEndpoint(const std::string& path, Eid eid,
                                   NetworkId net)
{
    // Already found by the scan.
    if (const auto it = existingCciEndpoints.find(eid);
        it != existingCciEndpoints.end() && it->second == net)
        return;
    existingCciEndpoints[eid] = net;
    if (!isAvailable(path))
    {
        // Commands would only time out; initialise once mctpd reports the
        // endpoint Available again (or drop it when mctpd removes it).
        info("EID {EID}: endpoint is Degraded, initialising once Available",
             "EID", static_cast<unsigned>(eid));
        recovering.insert(eid);
        handler.suspendPolling(eid);
        return;
    }
    spawnInit(eid, net);
}

bool DeviceManager::isAvailable(const std::string& path) const
{
    using ConnectivityProperties =
        std::map<std::string, std::variant<std::string>>;
    try
    {
        utils::DBusHandler dBusHandler(bus);
        const auto props =
            dBusHandler.getDbusPropertiesVariant<ConnectivityProperties>(
                utils::mctpdService, path, utils::mctpdEndpointInterface);
        const auto it = props.find(utils::mctpConnectivityProperty);
        if (it == props.end())
            return true;
        return std::get<std::string>(it->second) ==
               utils::mctpConnectivityAvailable;
    }
    catch (const std::exception& e)
    {
        // An mctpd without Endpoint1 cannot report a Degraded endpoint.
        info("Cannot read Connectivity of {PATH}, assuming Available: {ERR}",
             "PATH", path, "ERR", e.what());
        return true;
    }
}

void DeviceManager::spawnInit(Eid eid, NetworkId net)
{
    // Two initDevice() for one endpoint would interleave their commands;
    // run the second one after the first instead.
    if (!initializing.insert(eid).second)
    {
        initQueued.insert(eid);
        return;
    }
    namespace ex = sdbusplus::async::execution;
    initScope.spawn(initDevice(eid, net) | ex::then([this, eid](int rc) {
        if (rc)
            error("CCI endpoint initialization failed for EID {EID}, "
                  "rc={RC} ({WHAT})",
                  "EID", static_cast<unsigned>(eid), "RC", rc, "WHAT",
                  cxlmi::describeRc(rc));
        initializing.erase(eid);
        if (rc == -ETIMEDOUT)
        {
            initQueued.erase(eid);
            lastRecover.erase(eid);
            endpointTimedOut(eid);
            return;
        }
        if (!initQueued.erase(eid))
            return;
        if (const auto it = existingCciEndpoints.find(eid);
            it != existingCciEndpoints.end() && !recovering.contains(eid))
            spawnInit(eid, it->second);
    }));
}

void DeviceManager::endpointTimedOut(Eid eid)
{
    const auto it = existingCciEndpoints.find(eid);
    if (it == existingCciEndpoints.end() || recovering.contains(eid) ||
        initializing.contains(eid))
        return;

    const auto now = std::chrono::steady_clock::now();
    if (const auto last = lastRecover.find(eid);
        last != lastRecover.end() && now - last->second < minRecoverInterval)
        return;

    // mctpd marks the endpoint Degraded and polls it (DSP0236 8.17.6): back
    // to Available if it answers, removed if it does not within Treclaim.
    const std::string path = utils::makeMctpEndpointPath(it->second, eid);
    warning("EID {EID}: CCI command timed out, recovering {PATH}", "EID",
            static_cast<unsigned>(eid), "PATH", path);
    try
    {
        auto method = bus.new_method_call(utils::mctpdService, path.c_str(),
                                          utils::mctpdEndpointInterface,
                                          utils::mctpRecoverMethod);
        bus.call_noreply(method);
    }
    catch (const std::exception& e)
    {
        error("EID {EID}: Recover failed: {ERR}", "EID",
              static_cast<unsigned>(eid), "ERR", e.what());
        return;
    }
    lastRecover[eid] = now;
    recovering.insert(eid);
    handler.suspendPolling(eid);
}

void DeviceManager::connectivityChanged(sdbusplus::message_t& msg)
{
    std::string iface;
    std::map<std::string, std::variant<std::string>> changed;
    std::string path;
    try
    {
        path = msg.get_path();
        msg.read(iface, changed);
    }
    catch (const std::exception& e)
    {
        error("Error reading MCTP endpoint PropertiesChanged message: {ERR}",
              "ERR", e.what());
        return;
    }

    const auto prop = changed.find(utils::mctpConnectivityProperty);
    if (prop == changed.end())
        return;
    const auto* state = std::get_if<std::string>(&prop->second);
    if (!state)
        return;

    const auto it = std::ranges::find_if(
        existingCciEndpoints, [&path](const auto& endpoint) {
            return utils::makeMctpEndpointPath(endpoint.second,
                                               endpoint.first) == path;
        });
    if (it == existingCciEndpoints.end())
        return; // not a CCI endpoint
    const auto [eid, net] = *it;

    info("EID {EID}: Connectivity {STATE}", "EID",
         static_cast<unsigned>(eid), "STATE", *state);
    if (*state != utils::mctpConnectivityAvailable)
    {
        recovering.insert(eid);
        handler.suspendPolling(eid);
        return;
    }
    if (!recovering.erase(eid))
        return;

    // The device came back, possibly after a reset that cleared its
    // timestamp and MCTP Event Interrupt Policy: initialise it again.
    handler.resumePolling(eid);
    spawnInit(eid, net);
}

bool DeviceManager::isCciEndpoint(const std::string& service,
                                   const std::string& path,
                                   Eid& eid, uint32_t& net) const
{
    try
    {
        utils::DBusHandler dBusHandler(bus);
        const auto props =
            dBusHandler.getDbusPropertiesVariant<MctpEndpointProperties>(
                service, path, utils::mctpEndpointInterface);

        const auto eidIt   = props.find("EID");
        const auto netIt   = props.find("NetworkId");
        const auto typesIt = props.find("SupportedMessageTypes");
        if (eidIt == props.end() || typesIt == props.end())
            return false;

        const auto* eidVal   = std::get_if<uint8_t>(&eidIt->second);
        // NetworkId is optional: an mctpd without it has a single network.
        const auto* netVal   = netIt != props.end()
                                   ? std::get_if<uint32_t>(&netIt->second)
                                   : nullptr;
        const auto* typesVal = std::get_if<std::vector<uint8_t>>(&typesIt->second);
        if (!eidVal || !typesVal)
            return false;
        if (std::find(typesVal->begin(), typesVal->end(), cciMctpType) ==
            typesVal->end())
            return false;

        eid = *eidVal;
        net = netVal ? *netVal : 1;
        info("EID {EID} net {NET}: supports CCI (0x08), will initialise",
             "EID", static_cast<int>(eid), "NET", net);
        return true;
    }
    catch (const std::exception& e)
    {
        error("Error reading MCTP endpoint at {PATH}: {ERR}",
              "PATH", path, "ERR", e.what());
        return false;
    }
}

sdbusplus::async::task<int> DeviceManager::initDevice(Eid eid, uint32_t net)
{
    const auto configuration = searchConfigurationFor(net, eid);
    CciDeviceSettings settings;
    if (!configuration.path.empty())
    {
        info("EID {EID}: configured_by {PATH}",
             "EID", static_cast<int>(eid), "PATH", configuration.path);
        settings = readDeviceSettings(configuration);
        // Events from this device name its inventory object as their Source.
        handler.setSource(eid, configuration.path);
    }
    else
    {
        warning("EID {EID}: no MCTPReactor association, turning event "
                "handling off",
                "EID", static_cast<int>(eid));
        handler.setSource(eid, utils::makeMctpEndpointPath(net, eid));
    }

    if (!requesterHandler.addEndpoint(eid, net))
        co_return -ENODEV;

    auto logRc = [eid](const char* command, int rc) {
        if (rc)
            error("EID {EID}: {CMD} failed, rc={RC} ({WHAT})",
                  "EID", static_cast<int>(eid), "CMD", command, "RC", rc,
                  "WHAT", cxlmi::describeRc(rc));
        else
            info("EID {EID}: {CMD} response received",
                 "EID", static_cast<int>(eid), "CMD", command);
        return rc;
    };

    auto sendIdentify = [this, eid] {
        return requesterHandler.send<cxlmi_cmd_identify_rsp>(
            eid, [](cxlmi_endpoint* ep, auto& out) {
                return cxlmi_cmd_identify(ep, nullptr, &out);
            });
    };
    info("EID {EID}: sending Identify", "EID", static_cast<int>(eid));
    auto identify = co_await sendIdentify();
    for (int attempt = 1;
         identify.rc == -ETIMEDOUT && attempt < identifyAttempts; ++attempt)
        identify = co_await sendIdentify();
    if (identify.rc == -ETIMEDOUT)
    {
        error("EID {EID}: no Identify response after {N} attempts, CCI not "
              "ready",
              "EID", static_cast<int>(eid), "N", identifyAttempts);
        co_return identify.rc;
    }
    if (logRc("Identify", identify.rc))
    {
        warning("EID {EID}: continuing without an Identify response", "EID",
                static_cast<int>(eid));
    }

    // TODO: Wait for BMC NTP synchronization before setting the device timestamp.
    // Set Timestamp takes nanoseconds since the epoch (CXL r3.1); sending
    // seconds left the device clock near 1970.
    info("EID {EID}: setting timestamp", "EID", static_cast<int>(eid));
    const auto setTime = co_await requesterHandler.send<std::monostate>(
        eid, [](cxlmi_endpoint* ep, auto&) {
            // Read at send time: a resend after a timeout must not be stale.
            cxlmi_cmd_set_timestamp_req req{nowNs()};
            return cxlmi_cmd_set_timestamp(ep, nullptr, &req);
        });
    if (setTime.rc == -ETIMEDOUT)
        co_return logRc("Set Timestamp", setTime.rc);
    if (logRc("Set Timestamp", setTime.rc))
    {
        warning("EID {EID}: continuing without a device timestamp", "EID",
                static_cast<int>(eid));
    }
    else
    {
        const auto getTime =
            co_await requesterHandler.send<cxlmi_cmd_get_timestamp_rsp>(
                eid, [](cxlmi_endpoint* ep, auto& out) {
                    return cxlmi_cmd_get_timestamp(ep, nullptr, &out);
                });
        if (getTime.rc == -ETIMEDOUT)
            co_return getTime.rc;
        if (getTime.rc)
        {
            warning("EID {EID}: unable to verify device timestamp", "EID",
                    static_cast<int>(eid));
        }
        else
        {
            // The device clock keeps running between Set and Get, so compare
            // against the BMC clock now, with a tolerance.
            const uint64_t deviceTimestamp = getTime.value.timestamp;
            const int64_t offsetNs =
                static_cast<int64_t>(deviceTimestamp - nowNs());
            const int64_t offsetMs = offsetNs / 1'000'000;
            if (offsetNs > timestampToleranceNs || offsetNs < -timestampToleranceNs)
                warning("EID {EID}: device timestamp {ACTUAL} ns is {OFFSET} ms "
                        "off the BMC clock",
                        "EID", static_cast<int>(eid), "ACTUAL", deviceTimestamp,
                        "OFFSET", offsetMs);
            else
                info("EID {EID}: device timestamp verified, {OFFSET} ms off the "
                     "BMC clock",
                     "EID", static_cast<int>(eid), "OFFSET", offsetMs);
        }
    }

    uint16_t logs = settings.logs;
    if (logs & utils::dynamicCapacityEventLogBit)
    {
        warning("EID {EID}: not handling the Dynamic Capacity event log "
                "(policy {POLICY}); that log is left to the host",
                "EID", static_cast<int>(eid), "POLICY", lg2::hex, logs);
        logs &= ~utils::dynamicCapacityEventLogBit;
    }

    // Notification mode: bits 0-3 of the policy make the device notify for
    // the Informational, Warning, Failure and Fatal logs. Polling mode: turn
    // the notifications off; ccid reads the logs on a timer. No EventMode:
    // turn the notifications off and leave the logs alone.
    bool polling = settings.mode == EventMode::Polling;
    const bool disabled = settings.mode == EventMode::Disabled;
    handler.setEventHandling(eid, !disabled);
    const uint16_t mctpEventPolicy =
        settings.mode == EventMode::Notification ? logs : 0;
    if (disabled)
        info("EID {EID}: no event mode set, disabling MCTP Event "
             "Notifications and not reading the event logs",
             "EID", static_cast<int>(eid));
    else if (polling)
        info("EID {EID}: Polling event mode, disabling MCTP Event "
             "Notifications",
             "EID", static_cast<int>(eid));
    else
        info("EID {EID}: Notification event mode, enabling MCTP Event "
             "Notification policy mask {MASK}",
             "EID", static_cast<int>(eid), "MASK", lg2::hex, mctpEventPolicy);
    const auto setRsp = co_await requesterHandler.send<std::monostate>(
        eid, [mctpEventPolicy](cxlmi_endpoint* ep, auto&) {
            cxlmi_cmd_set_mctp_event_interrupt_policy_req req{mctpEventPolicy};
            return cxlmi_cmd_set_mctp_event_interrupt_policy(ep, nullptr, &req);
        });
    if (setRsp.rc == -ETIMEDOUT)
        co_return logRc("Set MCTP Event Interrupt Policy", setRsp.rc);
    if (setRsp.rc)
    {
        error("EID {EID}: Set MCTP Event Interrupt Policy failed, rc={RC} "
              "({WHAT})",
              "EID", static_cast<int>(eid), "RC", setRsp.rc, "WHAT",
              cxlmi::describeRc(setRsp.rc));
        // Notification falls back to polling if PollingIntervalSec is set.
        if (settings.mode == EventMode::Notification)
        {
            if (!settings.pollingInterval)
            {
                handler.stopPolling(eid);
                co_return setRsp.rc;
            }
            warning("EID {EID}: falling back to polling event logs {LOGS}",
                    "EID", static_cast<int>(eid), "LOGS", lg2::hex, logs);
            polling = true;
        }
    }
    else
    {
        // libcxlmi does not return the Set output (the settings now in
        // effect, CXL r3.1 Table 8-57), so read them back.
        const auto applied =
            co_await requesterHandler
                .send<cxlmi_cmd_get_mctp_event_interrupt_policy_rsp>(
                    eid, [](cxlmi_endpoint* ep, auto& out) {
                        return cxlmi_cmd_get_mctp_event_interrupt_policy(
                            ep, nullptr, &out);
                    });
        if (applied.rc == -ETIMEDOUT)
            co_return applied.rc;
        if (applied.rc)
            info("EID {EID}: unable to read back the MCTP Event Interrupt "
                 "Policy, rc={RC} ({WHAT})",
                 "EID", static_cast<int>(eid), "RC", applied.rc, "WHAT",
                 cxlmi::describeRc(applied.rc));
        else if (applied.value.event_interrupt_settings != mctpEventPolicy)
            warning("EID {EID}: device applied MCTP Event Notification "
                    "policy {APPLIED}, requested {REQUESTED}",
                    "EID", static_cast<int>(eid), "APPLIED", lg2::hex,
                    applied.value.event_interrupt_settings, "REQUESTED",
                    lg2::hex, mctpEventPolicy);
        else
            info("EID {EID}: MCTP Event Notification policy {MASK} applied",
                 "EID", static_cast<int>(eid), "MASK", lg2::hex,
                 applied.value.event_interrupt_settings);
    }

    info("CXL EID {EID} net {NET} initialised",
         "EID", static_cast<int>(eid), "NET", net);

    if (disabled)
    {
        handler.stopPolling(eid);
        co_return 0;
    }

    // Records added while nobody was listening (BMC reboot, ccid restart)
    // raised no notification ccid saw. Drain them now, so the logs start
    // out empty and, in Notification mode, the next record notifies again.
    info("EID {EID}: draining event logs {LOGS} left from before init",
         "EID", static_cast<int>(eid), "LOGS", lg2::hex, logs);
    handler.requestDrain(eid, logs);
    if (polling)
        handler.startPolling(eid, logs, *settings.pollingInterval);
    else
        handler.stopPolling(eid);
    co_return 0;
}

} // namespace ccid
