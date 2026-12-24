#include <redfish_client/core/cpld_fault_mapper.hpp>
#include <redfish_client/core/log_entry_mapper_utils.hpp>
#include <phosphor-logging/lg2.hpp>
#include <phosphor-logging/commit.hpp>
#include <xyz/openbmc_project/State/Power/event.hpp>
#include <nlohmann/json.hpp>

#include <string>
#include <string_view>
#include <vector>

PHOSPHOR_LOG2_USING;

namespace redfish_client::core
{

namespace
{

namespace PowerError = sdbusplus::error::xyz::openbmc_project::state::Power;

constexpr std::string_view kCpld0PwrFaultPattern = "CPLD_0";
constexpr std::string_view kCpld1PwrFaultPattern = "CPLD_1";
constexpr const char* kCpldPseqFaultErrorId = "CPLD-PSEQ-FAULT";

constexpr std::string_view kBmcHmcBasePath =
    "/xyz/openbmc_project/inventory/system/board/NVIDIA_HMC";

bool matchesCpldPwrFaultPattern(const std::string& value)
{
    return value == kCpld0PwrFaultPattern ||
           value == kCpld1PwrFaultPattern;
}

bool hasCpldPseqFaultErrorId(
    redfish_binding::LogEntry::LogEntry& entry)
{
    auto& maybeOem = entry.getOem();
    if (!maybeOem.hasValue())
    {
        return false;
    }

    nlohmann::json oem = maybeOem.value();
    if (!oem.is_object())
    {
        return false;
    }

    auto nvidia = oem.find("Nvidia");
    if (nvidia == oem.end() || !nvidia->is_object())
    {
        return false;
    }

    auto errorId = nvidia->find("ErrorId");
    return errorId != nvidia->end() && errorId->is_string() &&
           errorId->get<std::string>() == kCpldPseqFaultErrorId;
}

std::string getCpldProcessorModule(const std::string& cpld)
{
    if (cpld == kCpld0PwrFaultPattern)
    {
        return "/HGX_ProcessorModule_0";
    }
    if (cpld == kCpld1PwrFaultPattern)
    {
        return "/HGX_ProcessorModule_1";
    }
    return "";
}

std::vector<std::string> parsePowerStates(const std::string& messageArg)
{
    std::vector<std::string> powerStates;

    auto addState = [&powerStates](std::string state) {
        size_t bracePos = state.find('{');
        if (bracePos != std::string::npos)
        {
            state.resize(bracePos);
        }
        if (!state.empty())
        {
            powerStates.push_back(state);
        }
    };

    size_t start = 0;
    size_t end = 0;
    while ((end = messageArg.find(';', start)) != std::string::npos)
    {
        addState(messageArg.substr(start, end - start));
        start = end + 1;
    }

    if (start < messageArg.size())
    {
        addState(messageArg.substr(start));
    }

    return powerStates;
}

} // anonymous namespace

bool CpldFaultMapper::canHandle(
    redfish_binding::LogEntry::LogEntry& entry) const
{
    auto& maybeMessageId = entry.getMessageId();
    bool isResourceErrorsDetected =
        maybeMessageId.hasValue() &&
        maybeMessageId.value().find("ResourceErrorsDetected") !=
            std::string::npos;

    if (!isResourceErrorsDetected)
    {
        return false;
    }

    auto& maybeMessageArgs = entry.getMessageArgs();
    bool hasValidMessageArgs =
        maybeMessageArgs.hasValue() && maybeMessageArgs.value().size() >= 2;

    if (!hasValidMessageArgs)
    {
        return false;
    }

    const auto& messageArgs = maybeMessageArgs.value();
    bool hasCpldPwrFaultInFirstArg =
        matchesCpldPwrFaultPattern(messageArgs[0]);

    return hasCpldPwrFaultInFirstArg && hasCpldPseqFaultErrorId(entry);
}

void CpldFaultMapper::map(
    redfish_binding::LogEntry::LogEntry& entry)
{
    std::string baseOrigin = std::string(kBmcHmcBasePath);
    std::string failureData = formatFailureData(entry);

    auto& maybeMessageArgs = entry.getMessageArgs();
    if (maybeMessageArgs.hasValue() && maybeMessageArgs.value().size() > 1)
    {
        const auto& messageArgs = maybeMessageArgs.value();
        std::string processorModule =
            getCpldProcessorModule(messageArgs[0]);
        if (processorModule.empty())
        {
            return;
        }

        std::vector<std::string> powerStates =
            parsePowerStates(messageArgs[1]);
        if (powerStates.empty())
        {
            powerStates.push_back("UNSPECIFIED");
        }
        for (const auto& powerState : powerStates)
        {
            std::string origin =
                baseOrigin + processorModule + "/" + powerState;
            lg2::commit(PowerError::PowerRailFault(
                PowerError::PowerRailFault::metadata_t<"POWER_RAIL">{
                    "POWER_RAIL"},
                sdbusplus::object_path(origin),
                PowerError::PowerRailFault::metadata_t<"FAILURE_DATA">{
                    "FAILURE_DATA"},
                failureData));
        }
    }
}

} // namespace redfish_client::core
