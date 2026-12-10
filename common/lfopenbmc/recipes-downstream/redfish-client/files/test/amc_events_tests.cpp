// Drives every event in the AMC event specification through redfish-client the
// way the daemon does on Anacapa, and checks what ends up in phosphor-logging.
//
// One test per row of a representative subset of the AMC event specification
// (see amc_events_table.hpp). A row records the mapper outcome expected today,
// so these tests pin routing: which mapper claims an event, what it commits,
// whether the event's OriginOfCondition and AFID make it into the log entry,
// and which events fall through to UnhandledMapper.
//
// This is its own test binary on purpose. LogEntryMapperRegistry is a
// process-wide singleton keyed by priority, so the Anacapa mappers cannot be
// registered alongside the mappers log_service_handler_tests.cpp registers
// (they reuse priorities such as 110 and 105).

#include "amc_events_table.hpp"
#include "fake_log_manager.hpp"

#include <redfish_client/component_configs/common_environmental.hpp>
#include <redfish_client/component_configs/common_openbmc.hpp>
#include <redfish_client/component_configs/common_update.hpp>
#include <redfish_client/component_configs/instinct_amc.hpp>
#include <redfish_client/component_configs/instinct_gpu.hpp>
#include <redfish_client/component_configs/instinct_power_supply.hpp>
#include <redfish_client/component_configs/instinct_thermal.hpp>
#include <redfish_client/component_configs/sensor_threshold.hpp>
#include <redfish_client/core/instinct_cper_mapper.hpp>
#include <redfish_client/core/log_entry_mapper_registry.hpp>
#include <redfish_client/core/log_service_handler.hpp>
#include <redfish_client/core/unhandled_mapper.hpp>

#include <nlohmann/json.hpp>
#include <sdbusplus/async/timer.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <format>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <gtest/gtest.h>

namespace redfish_client::core::amc
{

void PrintTo(const AmcEvent& ev, std::ostream* os)
{
    *os << ev.registry << '.' << ev.id << (ev.hasAfid ? " (has AFID)" : "");
}

} // namespace redfish_client::core::amc

namespace redfish_client::core
{

namespace
{

using amc::AmcEvent;
using amc::Expect;

constexpr auto kUnhandledMessage =
    "com.meta.RedfishClient.UnexpectedException";

// The mappers pass an AFID through without interpreting it, so the tests use
// synthetic values instead of the spec's: one distinct, obviously fake AFID per
// table row (and a couple of fixed ones in the edge cases).
constexpr int kFakeAfidBase = 900000;

int fakeAfid(const AmcEvent& ev, size_t index)
{
    return ev.hasAfid ? kFakeAfidBase + static_cast<int>(index) : 0;
}

// Sample GUIDs for events that carry a CPER object.
constexpr auto kNotificationType = "3d61a466-ab40-409a-a698-f362d464b38f";
constexpr auto kSectionType = "6d5244f2-2712-11ec-bea7-cb3fdb95c786";

// Registers the mappers listed in the "components" of
// configurations/anacapa.json, at their production priorities, plus the
// catch-all RedfishClient::registerLogMappers adds last.
//
// instinct_cper is left out: InstinctCperMapper holds the async context it
// was built with, and the registry would keep it past the end of the test
// that owned the context. CPER events are driven through a locally built
// InstinctCperMapper instead (see runCperEntry).
void registerAnacapaMappers()
{
    SensorConfig sensorConfig{
        .associationPath = "/xyz/openbmc_project/inventory/system/board/AMD_AMC",
        .mappers = {},
        .intervalMilliseconds = 2000,
        .maxRetries = 1,
        .retryIntervalMilliseconds = 200,
    };

    component_config::registerInstinctThermalMappers();
    component_config::registerInstinctAmcMappers();
    component_config::registerInstinctGpuMappers();
    component_config::registerInstinctPowerSupplyMappers();
    component_config::registerCommonEnvironmentalMappers();
    component_config::registerCommonUpdateMappers();
    component_config::registerSensorThresholdMappers(sensorConfig);
    component_config::registerCommonOpenBmcMappers();
    LogEntryMapperRegistry::instance().registerMapper(
        std::make_unique<UnhandledMapper>(), 0);
}

nlohmann::json buildEntry(const AmcEvent& ev, size_t index)
{
    const std::string id = std::to_string(1000 + index);
    const int afidValue = fakeAfid(ev, index);

    nlohmann::json member;
    member["@odata.id"] =
        "/redfish/v1/Systems/Accelerators/LogServices/EventLog/Entries/" + id;
    member["@odata.type"] = "#LogEntry.v1_16_0.LogEntry";
    member["Created"] = "2026-12-01T12:00:00+00:00";
    member["EntryType"] = "Event";
    member["Id"] = id;
    member["Name"] = "Accelerators Event Log Entry";
    member["MessageId"] = ev.registry + "." + ev.id;
    member["MessageArgs"] = ev.args;
    if (!ev.severity.empty())
    {
        member["Severity"] = ev.severity;
    }
    if (!ev.origin.empty())
    {
        member["Links"]["OriginOfCondition"]["@odata.id"] = ev.origin;
    }

    // The AFID rides in the AMD OEM block, as the AMC sends it.
    if (afidValue != 0)
    {
        nlohmann::json afid;
        afid["AFID"] = afidValue;
        afid["Description"] = ev.id;
        member["Oem"]["AMD"]["@odata.type"] =
            "#AMD_LogEntry.v0_0_7.AMD_LogEntry";
        member["Oem"]["AMD"]["AMDFieldIdentifiers"] =
            nlohmann::json::array({afid});
    }

    if (ev.cper)
    {
        member["DiagnosticDataType"] = "CPER";
        member["CPER"]["NotificationType"] = kNotificationType;
        member["CPER"]["SectionType"] = kSectionType;
        // Decoded CPER content lives in CPER.Oem; InstinctCperMapper merges
        // the top-level Oem (the AFID) into it.
        member["CPER"]["Oem"]["AMD"]["DecodedCPER"]["Source"] = "unit-test";
    }
    return member;
}

// Level phosphor-logging assigns UnhandledMapper entries, by Redfish severity.
LoggingLevel unhandledLevel(const std::string& severity)
{
    if (severity == "OK")
    {
        return LoggingLevel::Informational;
    }
    if (severity == "Warning")
    {
        return LoggingLevel::Warning;
    }
    return LoggingLevel::Critical;
}

} // namespace

// Everything a test needs to push an entry through redfish-client the way the
// daemon does and look at what phosphor-logging received. Shared by the
// table-driven suite and the edge-case suite below; each starts and stops its
// own fake logging service, one suite after the other.
class AmcHarness
{
  public:
    static void start()
    {
        registerAnacapaMappers();
        logManager = std::make_unique<FakeLogManager>();
        logManager->start();
    }

    static void stop()
    {
        logManager->stop();
        logManager.reset();
    }

    static std::vector<Log>& logs()
    {
        return *logManager->logs;
    }

    // Commit through LogServiceHandler, i.e. the registry, exactly as the
    // daemon does for every entry it polls.
    static void runThroughRegistry(const nlohmann::json& member)
    {
        sdbusplus::async::context ctx;
        auto handler =
            std::make_shared<LogServiceHandler>(ctx, "fake.url", std::nullopt);
        auto collection =
            redfish_binding::LogEntryCollection::parseLogEntryCollection(
                oneEntryCollection(member));

        runAsync(ctx, [&]() -> sdbusplus::async::task<> {
            co_await handler->commit(collection);
        }());
    }

    // InstinctCperMapper claims any entry with a CPER object and, being the
    // highest priority Anacapa mapper, never loses it to another mapper.
    static void runCperEntry(const nlohmann::json& member)
    {
        auto entry = redfish_binding::LogEntry::parseLogEntry(member.dump());

        sdbusplus::async::context ctx;
        InstinctCperMapper mapper(ctx, "127.0.0.1:1");
        ASSERT_TRUE(mapper.canHandle(entry));
        if (::testing::Test::HasFatalFailure())
        {
            return;
        }

        runAsync(ctx, [&]() -> sdbusplus::async::task<> {
            mapper.map(entry);
            // map() hands the commit to a spawned task; wait for it.
            for (int i = 0; i < 50 && logs().empty(); ++i)
            {
                co_await sdbusplus::async::sleep_for(
                    ctx, std::chrono::milliseconds(20));
            }
        }());
    }

    // The AFID must reach the log entry inside the CPER.Processed extension's
    // vendor OEM block; without one in the event there is no extension.
    static void checkAfid(const Log& log, const AmcEvent& ev, int afidValue)
    {
        auto extensions = extensionsOf(log);
        if (afidValue == 0)
        {
            EXPECT_FALSE(extensions.contains(kProcessedInterface));
            return;
        }
        ASSERT_TRUE(extensions.contains(kProcessedInterface));
        const auto& oem = extensions.at(kProcessedInterface).at("Oem");
        ASSERT_TRUE(oem.contains("AMD"));
        auto amd = nlohmann::json::parse(oem.at("AMD").get<std::string>());
        ASSERT_TRUE(amd.contains("AMDFieldIdentifiers"));
        EXPECT_EQ(afidValue,
                  amd.at("AMDFieldIdentifiers")[0].at("AFID").get<int>());
        if (ev.cper)
        {
            // New-format CPER: decoded content and AFID end up together.
            EXPECT_TRUE(amd.contains("DecodedCPER"));
        }
    }

  private:
    static inline std::unique_ptr<FakeLogManager> logManager;
};

// ---------------------------------------------------------------------------
// One test per table row.
// ---------------------------------------------------------------------------

class AmcEventTest : public ::testing::TestWithParam<AmcEvent>
{
  protected:
    static void SetUpTestSuite()
    {
        AmcHarness::start();
    }

    static void TearDownTestSuite()
    {
        AmcHarness::stop();
    }

    void SetUp() override
    {
        AmcHarness::logs().clear();
    }
};

TEST_P(AmcEventTest, RoutesAndCommits)
{
    const AmcEvent& ev = GetParam();
    // Gives every entry a distinct Id; GetParam() returns a copy, so the
    // row's position in the table is not recoverable from it.
    static size_t nextIndex = 0;
    const size_t index = nextIndex++;
    nlohmann::json member = buildEntry(ev, index);
    const int afidValue = fakeAfid(ev, index);

    if (ev.cper)
    {
        AmcHarness::runCperEntry(member);
    }
    else
    {
        AmcHarness::runThroughRegistry(member);
    }

    const auto& logs = AmcHarness::logs();

    switch (ev.expect)
    {
        case Expect::Logged:
        {
            ASSERT_EQ(1u, logs.size());
            const Log& log = logs[0];
            EXPECT_EQ(ev.logMessage, log.message);
            if (!ev.sourceKey.empty())
            {
                auto it = log.additionalData.find(ev.sourceKey);
                ASSERT_NE(log.additionalData.end(), it)
                    << "missing AdditionalData key " << ev.sourceKey;
                EXPECT_EQ(ev.origin, it->second);
            }
            AmcHarness::checkAfid(log, ev, afidValue);
            break;
        }
        case Expect::Unhandled:
        {
            ASSERT_EQ(1u, logs.size());
            const Log& log = logs[0];
            EXPECT_EQ(kUnhandledMessage, log.message);
            EXPECT_EQ(unhandledLevel(ev.severity), log.severity);

            // The whole event is preserved, AFID included.
            auto event = nlohmann::json::parse(
                log.additionalData.at("REDFISH_EVENT"));
            EXPECT_EQ(ev.registry + "." + ev.id,
                      event.at("MessageId").get<std::string>());
            if (afidValue != 0)
            {
                EXPECT_EQ(afidValue, event.at("Oem")
                                       .at("AMD")
                                       .at("AMDFieldIdentifiers")[0]
                                       .at("AFID")
                                       .get<int>());
            }
            break;
        }
    }
}

INSTANTIATE_TEST_SUITE_P(
    AmcEventSpec, AmcEventTest, ::testing::ValuesIn(amc::kAmcEvents),
    [](const ::testing::TestParamInfo<AmcEvent>& info) {
        const AmcEvent& ev = info.param;
        std::string name = std::format(
            "{}_{}_{}", info.index,
            ev.registry.substr(0, ev.registry.find('.')), ev.id);
        std::ranges::replace_if(
            name, [](char c) { return !std::isalnum(c) && c != '_'; }, '_');
        return name;
    });

// ---------------------------------------------------------------------------
// Edge cases the specification table cannot express: fields the AMC may omit,
// wording it may change, and the rules each mapper uses to claim an entry.
// ---------------------------------------------------------------------------

namespace
{

constexpr auto kGpuOrigin = "/redfish/v1/Chassis/EAM_0";
constexpr auto kAmcOrigin = "/redfish/v1/Chassis/AcceleratorMgmtCard";

constexpr auto kAcceleratorFailed =
    "xyz.openbmc_project.State.Accelerator.AcceleratorFailed";
constexpr auto kAcceleratorCritical =
    "xyz.openbmc_project.State.Accelerator.AcceleratorCritical";
constexpr auto kSmcFailed = "xyz.openbmc_project.State.SMC.SMCFailed";
constexpr auto kSmcCritical = "xyz.openbmc_project.State.SMC.SMCCritical";
constexpr auto kThermalFault =
    "xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperatureFault";
constexpr auto kThermalOver =
    "xyz.openbmc_project.State.Thermal.DeviceOverOperatingTemperature";

// The two ResourceEvent mappers differ only in which origin they claim and how
// they name what they commit, so their edge cases run against both.
struct ResourceMapper
{
    const char* name;
    const char* origin;
    const char* sourceKey;
    const char* failed;
    const char* critical;
};

const ResourceMapper kResourceMappers[] = {
    {"InstinctGpuMapper", kGpuOrigin, "SOURCE", kAcceleratorFailed,
     kAcceleratorCritical},
    {"InstinctAmcMapper", kAmcOrigin, "IDENTIFIER", kSmcFailed, kSmcCritical},
};

// Builds a LogEntry with only the fields the test cares about; every optional
// field is left out unless given.
struct EntryBuilder
{
    std::string messageId;
    std::optional<std::string> severity;
    std::optional<std::string> origin;
    std::vector<std::string> args;
    std::optional<std::string> message;

    nlohmann::json json() const
    {
        static int nextId = 5000;
        const std::string id = std::to_string(nextId++);

        nlohmann::json member;
        member["@odata.id"] =
            "/redfish/v1/Systems/Accelerators/LogServices/EventLog/Entries/" +
            id;
        member["@odata.type"] = "#LogEntry.v1_16_0.LogEntry";
        member["Created"] = "2026-12-01T12:00:00+00:00";
        member["EntryType"] = "Event";
        member["Id"] = id;
        member["MessageId"] = messageId;
        member["MessageArgs"] = args;
        if (severity)
        {
            member["Severity"] = *severity;
        }
        if (origin)
        {
            member["Links"]["OriginOfCondition"]["@odata.id"] = *origin;
        }
        if (message)
        {
            member["Message"] = *message;
        }
        return member;
    }
};

} // namespace

class AmcEdgeCaseTest : public ::testing::Test
{
  protected:
    static void SetUpTestSuite()
    {
        AmcHarness::start();
    }

    static void TearDownTestSuite()
    {
        AmcHarness::stop();
    }

    void SetUp() override
    {
        AmcHarness::logs().clear();
    }

    // Commits one entry through the registry and returns the single log entry
    // it produced, or nullopt if it produced none or several.
    static std::optional<Log> commit(const EntryBuilder& entry)
    {
        AmcHarness::logs().clear();
        AmcHarness::runThroughRegistry(entry.json());
        if (AmcHarness::logs().size() != 1)
        {
            return std::nullopt;
        }
        return AmcHarness::logs()[0];
    }

    static std::optional<Log> commitCper(const nlohmann::json& member)
    {
        AmcHarness::logs().clear();
        AmcHarness::runCperEntry(member);
        if (AmcHarness::logs().size() != 1)
        {
            return std::nullopt;
        }
        return AmcHarness::logs()[0];
    }

    // Asserts that nothing claimed the entry, so UnhandledMapper took it.
    static void expectUnhandled(const std::optional<Log>& log,
                                LoggingLevel level)
    {
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ(kUnhandledMessage, log->message);
        EXPECT_EQ(level, log->severity);
    }

    static std::string failureType(const Log& log)
    {
        auto it = log.additionalData.find("FAILURE_TYPE");
        return it == log.additionalData.end() ? std::string("<missing>")
                                              : it->second;
    }
};

// A ResourceEvent with no Severity is treated as a Warning, not a Critical.
TEST_F(AmcEdgeCaseTest, MissingSeverityDefaultsToWarning)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);
        auto log =
            commit({.messageId = "ResourceEvent.1.4.2.ResourceErrorsDetected",
                    .severity = std::nullopt,
                    .origin = mapper.origin,
                    .args = {"EAM_0", "Uncorrected non-fatal"}});
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ(mapper.failed, log->message);
    }
}

TEST_F(AmcEdgeCaseTest, CriticalSeverityCommitsTheCriticalEvent)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);
        auto log = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedCritical",
             .severity = "Critical",
             .origin = mapper.origin,
             .args = {"EAM_0", "Critical"}});
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ(mapper.critical, log->message);
    }
}

// Recovery notices are not faults: an OK entry is never turned into a failure.
TEST_F(AmcEdgeCaseTest, OkSeverityIsNotClaimed)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);
        auto log = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedOK",
             .severity = "OK",
             .origin = mapper.origin,
             .args = {"EAM_0", "OK"}});
        expectUnhandled(log, LoggingLevel::Informational);
    }
}

TEST_F(AmcEdgeCaseTest, EntryWithoutMessageArgsIsNotClaimed)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);
        auto log = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedCritical",
             .severity = "Critical",
             .origin = mapper.origin,
             .args = {}});
        expectUnhandled(log, LoggingLevel::Critical);
    }
}

// Without an OriginOfCondition the source is "Unknown Source", which neither
// ResourceEvent mapper recognises as its own.
TEST_F(AmcEdgeCaseTest, EntryWithoutOriginIsNotClaimed)
{
    auto log = commit(
        {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedCritical",
         .severity = "Critical",
         .origin = std::nullopt,
         .args = {"EAM_0", "Critical"}});
    expectUnhandled(log, LoggingLevel::Critical);
}

TEST_F(AmcEdgeCaseTest, EntryFromAnotherOriginIsNotClaimed)
{
    auto log = commit(
        {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedCritical",
         .severity = "Critical",
         .origin = "/redfish/v1/Systems/Accelerators/Processors/GPU_0",
         .args = {"GPU_0", "Critical"}});
    expectUnhandled(log, LoggingLevel::Critical);
}

TEST_F(AmcEdgeCaseTest, SourceIsTheOriginOfCondition)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);
        auto log =
            commit({.messageId = "ResourceEvent.1.4.2.ResourceSelfTestFailed",
                    .severity = "Critical",
                    .origin = mapper.origin,
                    .args = {"boot error"}});
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ(mapper.origin, log->additionalData.at(mapper.sourceKey));
    }
}

TEST_F(AmcEdgeCaseTest, FailureTypeDescribesTheEvent)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);

        auto errors = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceErrorsDetected",
             .severity = "Warning",
             .origin = mapper.origin,
             .args = {"EAM_0", "Uncorrected non-fatal"}});
        ASSERT_TRUE(errors.has_value());
        EXPECT_EQ("The resource property EAM_0 has detected errors of type "
                  "'Uncorrected non-fatal'.",
                  failureType(*errors));

        auto selfTest =
            commit({.messageId = "ResourceEvent.1.4.2.ResourceSelfTestFailed",
                    .severity = "Critical",
                    .origin = mapper.origin,
                    .args = {"boot error"}});
        ASSERT_TRUE(selfTest.has_value());
        EXPECT_EQ("A self-test has failed. The following message was "
                  "returned: 'boot error'.",
                  failureType(*selfTest));

        auto health = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedCritical",
             .severity = "Critical",
             .origin = mapper.origin,
             .args = {"EAM_0", "Critical"}});
        ASSERT_TRUE(health.has_value());
        EXPECT_EQ("The health of resource 'EAM_0' has changed to Critical.",
                  failureType(*health));
    }
}

// Fewer arguments than the message needs must not read past the end.
TEST_F(AmcEdgeCaseTest, MissingArgumentsRenderAsUnknown)
{
    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);
        auto log = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedWarning",
             .severity = "Warning",
             .origin = mapper.origin,
             .args = {"EAM_0"}});
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ("The health of resource 'EAM_0' has changed to unknown.",
                  failureType(*log));
    }
}

// An event name the mapper does not know still produces a useful log entry:
// a fixed pattern built from the message id and the arguments. The AMC's own
// Message text is never used, whether it sent one, an empty one, or a long one.
TEST_F(AmcEdgeCaseTest, UnknownEventIsDescribedByIdAndArguments)
{
    const std::string expected =
        "Unrecognized event 'ResourceEvent.1.4.2.ResourceSomethingNew' "
        "[EAM_0] [detail]";

    for (const auto& mapper : kResourceMappers)
    {
        SCOPED_TRACE(mapper.name);

        // No Message at all, and a Warning: the lesser event.
        auto noMessage = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceSomethingNew",
             .severity = "Warning",
             .origin = mapper.origin,
             .args = {"EAM_0", "detail"}});
        ASSERT_TRUE(noMessage.has_value());
        EXPECT_EQ(mapper.failed, noMessage->message);
        EXPECT_EQ(expected, failureType(*noMessage));

        // An empty Message.
        auto emptyMessage = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceSomethingNew",
             .severity = "Warning",
             .origin = mapper.origin,
             .args = {"EAM_0", "detail"},
             .message = ""});
        ASSERT_TRUE(emptyMessage.has_value());
        EXPECT_EQ(expected, failureType(*emptyMessage));

        // A Message with real text is ignored, and Critical picks the
        // critical event.
        auto withMessage = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceSomethingNew",
             .severity = "Critical",
             .origin = mapper.origin,
             .args = {"EAM_0", "detail"},
             .message = std::string(2000, 'x')});
        ASSERT_TRUE(withMessage.has_value());
        EXPECT_EQ(mapper.critical, withMessage->message);
        EXPECT_EQ(expected, failureType(*withMessage));
    }
}

// The power supply mapper commits the origin as an object path, so an entry
// with no origin is left for UnhandledMapper rather than committed against
// "Unknown Source".
TEST_F(AmcEdgeCaseTest, PowerSupplyRequiresAnOrigin)
{
    auto withoutOrigin = commit({.messageId = "Power.1.0.2.PowerSupplyFailed",
                                 .severity = "Critical",
                                 .origin = std::nullopt,
                                 .args = {"PSU_0"}});
    expectUnhandled(withoutOrigin, LoggingLevel::Critical);

    auto withOrigin = commit({.messageId = "Power.1.0.2.PowerSupplyFailed",
                              .severity = "Critical",
                              .origin = "/redfish/v1/Chassis/PSU_0",
                              .args = {"PSU_0"}});
    ASSERT_TRUE(withOrigin.has_value());
    EXPECT_EQ("xyz.openbmc_project.State.PowerSupply.PowerSupplyFailed",
              withOrigin->message);
    EXPECT_EQ("/redfish/v1/Chassis/PSU_0",
              withOrigin->additionalData.at("POWER_SUPPLY_NAME"));
}

// Thermal events: Critical is a fault; anything else, including no severity at
// all, is the lesser over-temperature event.
TEST_F(AmcEdgeCaseTest, ThermalSeverityPicksFaultOrWarning)
{
    struct Case
    {
        const char* messageId;
        std::optional<std::string> severity;
        const char* keyword;
        const char* expected;
    };
    const Case cases[] = {
        {"ResourceEvent.1.4.2.ResourceStatusChangedCritical", "Critical",
         "Critical - Throttling due to VR Hot", kThermalFault},
        {"ResourceEvent.1.4.2.ResourceStatusChangedWarning", "Warning",
         "Warning - Throttling due to VR Hot", kThermalOver},
        {"ResourceEvent.1.4.2.ResourceStatusChangedWarning", std::nullopt,
         "Warning - Throttling due to Die Over Temp", kThermalOver},
    };

    for (const auto& c : cases)
    {
        SCOPED_TRACE(c.keyword);
        auto log = commit({.messageId = c.messageId,
                           .severity = c.severity,
                           .origin = kGpuOrigin,
                           .args = {"EAM_0", c.keyword}});
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ(c.expected, log->message);
        EXPECT_EQ(kGpuOrigin, log->additionalData.at("DEVICE"));
        EXPECT_EQ(std::string("The health of resource 'EAM_0' has changed to ") +
                      c.keyword + ".",
                  log->additionalData.at("FAILURE_DATA"));
    }
}

// The thermal keywords are a contract with the AMC firmware: only an exact
// match is thermal. Anything else, such as a power-brake throttle or a
// reworded message, is an ordinary accelerator event.
TEST_F(AmcEdgeCaseTest, ThermalKeywordsMustMatchExactly)
{
    const char* notThermal[] = {
        "Critical - Throttling due to PWRBRK",
        "critical - throttling due to vr hot",
        "Critical - Throttling due to VR Hot ",
        "Critical Temperature Fault.",
    };
    for (const char* keyword : notThermal)
    {
        SCOPED_TRACE(keyword);
        auto log = commit(
            {.messageId = "ResourceEvent.1.4.2.ResourceStatusChangedCritical",
             .severity = "Critical",
             .origin = kGpuOrigin,
             .args = {"EAM_0", keyword}});
        ASSERT_TRUE(log.has_value());
        EXPECT_EQ(kAcceleratorCritical, log->message);
    }
}

// An empty Oem block carries no vendor data, so the entry is committed plainly
// with no CPER extension rather than failing.
TEST_F(AmcEdgeCaseTest, EmptyOemBlockIsIgnored)
{
    EntryBuilder entry{.messageId = "ResourceEvent.1.4.2.ResourceSelfTestFailed",
                       .severity = "Critical",
                       .origin = kGpuOrigin,
                       .args = {"boot error"}};
    nlohmann::json member = entry.json();
    member["Oem"] = nlohmann::json::object();

    AmcHarness::logs().clear();
    AmcHarness::runThroughRegistry(member);

    ASSERT_EQ(1u, AmcHarness::logs().size());
    const Log& log = AmcHarness::logs()[0];
    EXPECT_EQ(kAcceleratorCritical, log.message);
    EXPECT_FALSE(extensionsOf(log).contains(kProcessedInterface));
}

namespace
{

nlohmann::json cperMember(int id)
{
    nlohmann::json member;
    member["@odata.id"] =
        "/redfish/v1/Systems/Accelerators/LogServices/EventLog/Entries/" +
        std::to_string(id);
    member["@odata.type"] = "#LogEntry.v1_16_0.LogEntry";
    member["Created"] = "2026-12-01T12:00:00+00:00";
    member["Id"] = std::to_string(id);
    member["MessageId"] = "ResourceEvent.1.4.2.ResourceStatusChangedCritical";
    member["MessageArgs"] = nlohmann::json::array({"EAM_0", "Control plane fatal"});
    member["Severity"] = "Critical";
    member["Links"]["OriginOfCondition"]["@odata.id"] = kGpuOrigin;
    member["DiagnosticDataType"] = "CPER";
    member["CPER"]["NotificationType"] = kNotificationType;
    return member;
}

// Fixed synthetic AFIDs for the CPER OEM precedence tests.
constexpr int kCperOemAfid = 900101;
constexpr int kTopLevelAfid = 900102;

nlohmann::json afidBlock(int afid)
{
    nlohmann::json block;
    block["AFID"] = afid;
    return nlohmann::json::array({block});
}

nlohmann::json processedOemAmd(const Log& log)
{
    auto extensions = extensionsOf(log);
    return nlohmann::json::parse(extensions.at(kProcessedInterface)
                                     .at("Oem")
                                     .at("AMD")
                                     .get<std::string>());
}

} // namespace

// Older AMC firmware puts the AFID inside CPER.Oem itself and repeats nothing
// at the top level.
TEST_F(AmcEdgeCaseTest, CperOemCarryingTheAfidIsUsedAsIs)
{
    nlohmann::json member = cperMember(6001);
    member["CPER"]["Oem"]["AMD"]["AMDFieldIdentifiers"] = afidBlock(kCperOemAfid);
    member["CPER"]["Oem"]["AMD"]["DecodedCPER"]["Source"] = "unit-test";

    auto log = commitCper(member);
    ASSERT_TRUE(log.has_value());
    EXPECT_EQ("xyz.openbmc_project.State.CPER.GenericCPERFault", log->message);

    auto amd = processedOemAmd(*log);
    EXPECT_EQ(kCperOemAfid, amd.at("AMDFieldIdentifiers")[0].at("AFID").get<int>());
    EXPECT_TRUE(amd.contains("DecodedCPER"));
}

// When both are present the CPER.Oem AFID is authoritative and the top-level
// Oem, which is redundant in that format, does not override it.
TEST_F(AmcEdgeCaseTest, CperOemAfidWinsOverTopLevelOem)
{
    nlohmann::json member = cperMember(6002);
    member["CPER"]["Oem"]["AMD"]["AMDFieldIdentifiers"] = afidBlock(kCperOemAfid);
    member["Oem"]["AMD"]["AMDFieldIdentifiers"] = afidBlock(kTopLevelAfid);

    auto log = commitCper(member);
    ASSERT_TRUE(log.has_value());

    auto amd = processedOemAmd(*log);
    EXPECT_EQ(kCperOemAfid, amd.at("AMDFieldIdentifiers")[0].at("AFID").get<int>());
}

// Newer firmware sends decoded CPER in CPER.Oem and the AFID at the top level;
// the two are merged so neither is lost.
TEST_F(AmcEdgeCaseTest, TopLevelOemAfidIsMergedIntoCperOem)
{
    nlohmann::json member = cperMember(6003);
    member["CPER"]["Oem"]["AMD"]["DecodedCPER"]["Source"] = "unit-test";
    member["Oem"]["AMD"]["AMDFieldIdentifiers"] = afidBlock(kTopLevelAfid);

    auto log = commitCper(member);
    ASSERT_TRUE(log.has_value());

    auto amd = processedOemAmd(*log);
    EXPECT_EQ(kTopLevelAfid, amd.at("AMDFieldIdentifiers")[0].at("AFID").get<int>());
    EXPECT_TRUE(amd.contains("DecodedCPER"));
}

} // namespace redfish_client::core
