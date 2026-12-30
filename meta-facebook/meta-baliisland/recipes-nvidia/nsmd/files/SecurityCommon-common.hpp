#pragma once

namespace sdbusplus::common::xyz::openbmc_project::software
{
struct SecurityCommon
{
    enum class RequestTypes
    {
        MostRestrictiveValue,
        SpecifiedValue,
    };
    enum class UpdateMethods
    {
        Automatic,
        SelfContained,
        MediumSpecificReset,
        SystemReboot,
        DCPowerCycle,
        ACPowerCycle,
        WarmReset,
        HotReset,
        FLR,
    };
};
} // namespace sdbusplus::common::xyz::openbmc_project::software

