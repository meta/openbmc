#pragma once
#include <redfish_client/core/instinct_gpu_mapper.hpp>
#include <redfish_client/core/log_entry_mapper_registry.hpp>

namespace redfish_client::component_config
{

inline void registerInstinctGpuMappers()
{
    auto& registry = core::LogEntryMapperRegistry::instance();

    registry.registerMapper(std::make_unique<core::InstinctGpuMapper>(),
                            107);
}

} // namespace redfish_client::component_config
