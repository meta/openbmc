#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace ccid
{

using Eid = uint8_t;
using NetworkId = uint32_t;
using ServiceName = std::string;
using ObjectPath = std::string;
using Interfaces = std::vector<std::string>;
using MapperServices = std::map<ServiceName, Interfaces>;
using GetAssociatedSubTreeResponse = std::map<ObjectPath, MapperServices>;
using GetSubTreeResponse = std::vector<
    std::pair<ObjectPath, std::vector<std::pair<ServiceName, Interfaces>>>>;
using MctpEndpointProperties = std::map<
    std::string, std::variant<uint8_t, NetworkId, std::vector<uint8_t>>>;
// entity-manager publishes a JSON integer as uint64_t (int64_t if
// negative) and a fraction as double.
using CciDeviceProperties = std::map<
    std::string,
    std::variant<uint64_t, int64_t, double, uint16_t, bool, std::string>>;

struct CciDeviceConfiguration
{
    ObjectPath path;
    ServiceName service;
};

} // namespace ccid
