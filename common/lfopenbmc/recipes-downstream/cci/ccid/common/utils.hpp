#pragma once

#include "types.hpp"

#include <sdbusplus/bus.hpp>
#include <sdbusplus/message/native_types.hpp>

#include <xyz/openbmc_project/ObjectMapper/common.hpp>

#include <chrono>
#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace ccid::utils
{

// MCTP endpoint service and paths.
inline constexpr char mctpdService[] = "au.com.codeconstruct.MCTP1";
inline constexpr char mctpPath[] = "/au/com/codeconstruct/mctp1";
// mctpd endpoint control interface: Connectivity state and Recover().
inline constexpr char mctpdEndpointInterface[] =
    "au.com.codeconstruct.MCTP.Endpoint1";
inline constexpr char mctpConnectivityProperty[] = "Connectivity";
inline constexpr char mctpConnectivityAvailable[] = "Available";
inline constexpr char mctpRecoverMethod[] = "Recover";

using ObjectMapper = sdbusplus::common::xyz::openbmc_project::ObjectMapper;

// Standard D-Bus Properties interface.
inline constexpr char propertiesInterface[] = "org.freedesktop.DBus.Properties";
inline constexpr char getAllMethod[] = "GetAll";


// CCI endpoint configuration association and properties.
inline constexpr char mctpEndpointInterface[] = "xyz.openbmc_project.MCTP.Endpoint";
inline constexpr char cciDeviceInterface[] =
    "xyz.openbmc_project.Configuration.CCIDevice";
inline constexpr char entityManagerService[] = "xyz.openbmc_project.EntityManager";
inline constexpr char inventoryPath[] = "/xyz/openbmc_project/inventory";
inline constexpr char configuredByAssociation[] = "configured_by";
inline constexpr char mctpEventInterruptPolicy[] = "MCTPEventInterruptPolicy";
inline constexpr char eventModeProperty[] = "EventMode";
inline constexpr char eventModeNotification[] = "Notification";
inline constexpr char eventModePolling[] = "Polling";
inline constexpr char pollingIntervalProperty[] = "PollingIntervalSec";
// The longest PollingIntervalSec a Polling mode device may set (one day).
inline constexpr std::chrono::seconds maxPollingInterval{86400};

inline constexpr int mctpAssociationSearchDepth = 3;
// MCTP Event Interrupt Settings bits 0-4: Informational, Warning, Failure,
// Fatal, Dynamic Capacity.
inline constexpr uint16_t dynamicCapacityEventLogBit = 1u << 4;
// Bits 15:5 of the Event Interrupt Settings are reserved (CXL r3.1
// Table 8-57), so a policy may only use bits 0-4.
inline constexpr uint16_t mctpEventInterruptSettingsMask = 0x001f;
// The Dynamic Capacity Event Log is left to the host: its records are
// requests the host must answer (CXL r3.1 Table 8-50), and the BMC clearing
// them could break the host's DCD flow. Polling mode reads logs 0-3.
inline constexpr uint16_t pollingEventLogs = 0x000f;

/** @brief Construct the MCTP endpoint D-Bus object path.
 *  @param[in] net MCTP network ID.
 *  @param[in] eid MCTP endpoint ID.
 *  @return Endpoint D-Bus object path.
 */
inline std::string makeMctpEndpointPath(uint32_t net, Eid eid)
{
    return std::string(mctpPath) + "/networks/" + std::to_string(net) +
           "/endpoints/" + std::to_string(eid);
}

/** @class DBusHandler
 *
 *  Wrapper class for the D-Bus calls issued by CCI requester components.
 */
class DBusHandler
{
  public:
    /** @brief Construct a D-Bus handler using ccid's event-loop connection.
     *  @param[in] bus System D-Bus connection owned by ccid.
     */
    explicit DBusHandler(sdbusplus::bus_t& bus) : bus(bus)
    {}

    /** @brief Get All properties(type: variant) from the requested D-Bus interface.
     *  @tparam PropertyMap Map type matching the requested D-Bus properties.
     *  @param[in] serviceName Service implementing the interface.
     *  @param[in] objPath Object path implementing the interface.
     *  @param[in] dbusInterface D-Bus interface name.
     *  @return Requested D-Bus property map.
     */
    template <typename PropertyMap>
    PropertyMap getDbusPropertiesVariant(
        const std::string& serviceName, const std::string& objPath,
        const char* dbusInterface) const
    {
        auto reply = getDbusPropertiesVariant(
            serviceName.c_str(), objPath.c_str(), dbusInterface);
        PropertyMap properties;
        reply.read(properties);
        return properties;
    }

    /** @brief Get All variant properties from the requested D-Bus interface.
     *  @param[in] serviceName Service implementing the interface.
     *  @param[in] objPath Object path implementing the interface.
     *  @param[in] dbusInterface D-Bus interface name.
     *  @return D-Bus reply containing the requested property map.
     */
    sdbusplus::message_t getDbusPropertiesVariant(
        const char* serviceName, const char* objPath,
        const char* dbusInterface) const;

    /** @brief Get the Subtree response from the mapper.
     *  @param[in] path Root path for the ObjectMapper search.
     *  @param[in] depth Maximum search depth.
     *  @param[in] ifaceList Interfaces to match.
     *  @return Matching ObjectMapper subtree.
     */
    GetSubTreeResponse getSubtree(
        const std::string& path, int depth,
        const std::vector<std::string>& ifaceList) const;

    /** @brief Get the associated subtree from the mapper.
     *  @param[in] objectPath MCTP association object path.
     *  @param[in] subtree Inventory root path for the search.
     *  @param[in] depth Maximum search depth.
     *  @param[in] ifaceList Interfaces to match.
     *  @return Associated ObjectMapper subtree.
     */
    GetAssociatedSubTreeResponse getAssociatedSubTree(
        const sdbusplus::object_path& objectPath,
        const sdbusplus::object_path& subtree, int depth,
        const std::vector<std::string>& ifaceList) const;

  private:
    sdbusplus::bus_t& bus;
};

} // namespace ccid::utils