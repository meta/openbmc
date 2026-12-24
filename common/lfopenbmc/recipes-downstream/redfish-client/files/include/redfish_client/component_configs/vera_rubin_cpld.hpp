#pragma once

#include <redfish_client/core/cpld_fault_mapper.hpp>
#include <redfish_client/core/log_entry_mapper_registry.hpp>

namespace redfish_client::component_config
{

inline void registerVeraRubinCpldMappers()
{
    auto& registry = core::LogEntryMapperRegistry::instance();
    registry.registerMapper(std::make_unique<core::CpldFaultMapper>(), 110);
}

} // namespace redfish_client::component_config
