#pragma once

// A representative subset of the AMC event specification, for
// amc_events_tests.cpp. Every distinct BMC log message the mappers can commit
// has one row, plus one row per event family that no mapper claims.
//
// Placeholders in the specification ({EAM_X}, {GPU_X}, {Port_X}, {TaskId}, ...)
// are replaced with concrete values.
//
// `expect` records what redfish-client does with the event today:
//   Logged    a mapper claims it and commits `logMessage`;
//   Unhandled no mapper claims it, so UnhandledMapper commits a generic
//             UnexpectedException entry. Rows marked Unhandled are gaps in
//             coverage, not endorsements: when a mapper is added for one,
//             update its row.
//
// `cper` rows carry a CPER object (the spec's AFID column names a CPER AFID).
// `hasAfid` records that the spec gives the event an AFID. The AFID values
// themselves are deliberately not copied here: the code never interprets them,
// so the tests supply a distinct synthetic one per row. `sourceKey` names the
// AdditionalData key that must carry the event's OriginOfCondition (empty: not
// checked).

#include <string>
#include <vector>

namespace redfish_client::core::amc
{

enum class Expect
{
    Logged,
    Unhandled,
};

struct AmcEvent
{
    std::string registry;
    std::string id;
    bool hasAfid;
    bool cper;
    std::string origin;
    std::string severity;
    std::vector<std::string> args;
    Expect expect;
    std::string logMessage;
    std::string sourceKey;
};

inline const std::vector<AmcEvent> kAmcEvents = {
    {"TaskEvent.1.0.4", "TaskAborted", true, false, "/redfish/v1/Managers/AMC", "Critical",
     {"1"},
     Expect::Unhandled, "", ""},
    {"Update.1.2.0", "VerificationFailed", true, false, "/redfish/v1/Chassis/AcceleratorMgmtCard/TrustedComponents/EROT", "Critical",
     {"AMC_FW", "eROT_FW"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.VerificationFailed", ""},
    {"Update.1.2.0", "UpdateInProgress", false, false, "", "OK",
     {},
     Expect::Unhandled, "", ""},
    {"Update.1.2.0", "UpdateSuccessful", true, false, "", "OK",
     {"eROT_Flash", "eROT_FW"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.UpdateSuccessful", ""},
    {"Update.1.2.0", "UpdateNotApplicable", true, false, "/redfish/v1/Chassis/AcceleratorMgmtCard", "Warning",
     {"Bundle", "MI400"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.UpdateNotApplicable", ""},
    {"Update.1.2.0", "TargetDetermined", false, false, "", "OK",
     {"MI400", "Bundle"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.TargetDetermined", ""},
    {"Update.1.2.0", "TransferringToComponent", false, false, "", "OK",
     {"ActivePartition", "InactivePartition"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.TransferringToComponent", ""},
    {"Update.1.2.0", "TransferFailed", true, false, "/redfish/v1/Chassis/AcceleratorMgmtCard", "Critical",
     {"ActivePartition", "InactivePartition"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.TransferFailed", ""},
    {"Update.1.2.0", "ApplyFailed", true, false, "/redfish/v1/Chassis/AcceleratorMgmtCard", "Critical",
     {"eROT_FW", "eROT_Flash"},
     Expect::Logged, "xyz.openbmc_project.Software.Update.ActivateFailed", ""},
    {"Power.1.0.2", "PowerSupplyFailed", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"{Value} in EAM_0"},
     Expect::Logged, "xyz.openbmc_project.State.PowerSupply.PowerSupplyFailed", "POWER_SUPPLY_NAME"},
    {"Power.1.0.2", "PowerSupplyRestored", false, false, "", "OK",
     {"{Value}"},
     Expect::Unhandled, "", ""},
    {"Power.1.0.2", "PowerSupplyGroupCritical", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"{Value} in EAM_0"},
     Expect::Logged, "xyz.openbmc_project.State.PowerSupply.PowerSupplyGroupCritical", "POWER_SUPPLY_GROUP"},
    {"Power.1.0.2", "PowerSupplyGroupWarning", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"{Value} in EAM_0"},
     Expect::Logged, "xyz.openbmc_project.State.PowerSupply.PowerSupplyGroupWarning", "POWER_SUPPLY_GROUP"},
    {"Base.1.21.0", "ChassisPowerStateOffRequired", true, false, "/redfish/v1/Managers/AMC", "Warning",
     {"AcceleratorMgmtCard"},
     Expect::Unhandled, "", ""},
    {"SensorEvent.1.0.1", "ReadingAboveUpperCautionThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingAboveUpperWarningThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingAboveUpperCriticalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingAboveUpperCriticalThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingAboveUpperFatalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingAboveUpperHardShutdownThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingBelowLowerCautionThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingBelowLowerWarningThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingBelowLowerCriticalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingBelowLowerCriticalThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingBelowLowerFatalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingBelowLowerHardShutdownThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingBelowUpperFatalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingBelowUpperHardShutdownThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingBelowUpperCriticalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingBelowUpperCriticalThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingAboveLowerFatalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingAboveLowerHardShutdownThreshold", ""},
    {"SensorEvent.1.0.1", "ReadingAboveLowerCriticalThreshold", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes", "2.0"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.ReadingAboveLowerCriticalThreshold", ""},
    {"SensorEvent.1.0.1", "SensorReadingNormalRange", false, false, "", "OK",
     {"EAM0_TEST_SENSOR", "1.5", "Amperes"},
     Expect::Logged, "xyz.openbmc_project.Sensor.Threshold.SensorReadingNormalRange", ""},
    {"ResourceEvent.1.4.2", "ResourceErrorsDetected", true, false, "/redfish/v1/Chassis/AcceleratorMgmtCard", "Warning",
     {"AcceleratorMgmtCard", "All GPUs processed"},
     Expect::Logged, "xyz.openbmc_project.State.SMC.SMCFailed", "IDENTIFIER"},
    {"ResourceEvent.1.4.2", "ResourceErrorsDetected", true, true, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"EAM_0", "Uncorrected non-fatal"},
     Expect::Logged, "xyz.openbmc_project.State.CPER.GenericCPERWarning", "SOURCE"},
    {"ResourceEvent.1.4.2", "ResourceSelfTestFailed", true, false, "/redfish/v1/Managers/AMC", "Critical",
     {"PHC Initialization Failed (PHC STOPC: 1) - POST error"},
     Expect::Logged, "xyz.openbmc_project.State.SMC.SMCCritical", "IDENTIFIER"},
    {"ResourceEvent.1.4.2", "ResourceSelfTestFailed", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"PHC Initialization Failed (EAM STOPC: 1) - EAM topology error on EAM_0"},
     Expect::Logged, "xyz.openbmc_project.State.Accelerator.AcceleratorCritical", "SOURCE"},
    {"ResourceEvent.1.4.2", "ResourceSelfTestFailed", true, true, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"A non-secure boot error has occurred on EAM_0"},
     Expect::Logged, "xyz.openbmc_project.State.CPER.GenericCPERFault", "SOURCE"},
    {"ResourceEvent.1.4.2", "ResourceStateChanged", true, false, "/redfish/v1/Chassis/EAM_0", "OK",
     {"EAM_0", "Cold boot initiated"},
     Expect::Unhandled, "", ""},
    {"ResourceEvent.1.4.2", "ResourceStatusChangedCritical", true, false, "/redfish/v1/Chassis/EAM_0", "Critical",
     {"EAM_0", "Critical - Throttling due to VR Hot"},
     Expect::Logged, "xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperatureFault", "DEVICE"},
    {"ResourceEvent.1.4.2", "ResourceStatusChangedWarning", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"GPU_0", "Warning - Throttling due to VR Hot"},
     Expect::Logged, "xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperature", "DEVICE"},
    {"ResourceEvent.1.4.2", "ResourceStatusChangedWarning", true, false, "/redfish/v1/Chassis/EAM_0", "Warning",
     {"GPU_0", "Warning - Throttling due to PWRBRK"},
     Expect::Logged, "xyz.openbmc_project.State.Accelerator.AcceleratorFailed", "SOURCE"},
    {"OpenBMC.0.5.0", "ServiceFailure", true, false, "/redfish/v1/Managers/AMC", "Warning",
     {"bmcweb"},
     Expect::Unhandled, "", ""},
    {"LogService.1.0.1", "DiagnosticDataCollected", false, false, "", "OK",
     {"AllLogs"},
     Expect::Unhandled, "", ""},
};

} // namespace redfish_client::core::amc
