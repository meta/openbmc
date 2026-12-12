// Tests of the record -> event choice in EventLogger.cpp (selectEvent()).
// Nothing here commits to phosphor-logging.

#include "dbus/EventLogger.hpp"

#include "record/test/test_util.hpp"

#include <gtest/gtest.h>

using namespace cxl;
using namespace cxl::test;

namespace {

constexpr unsigned mmDeviceEventType = 0x30;
constexpr unsigned mmAdditionalStatus = 0x33;

} // namespace

TEST(EventLogger, CorrectedErrorWarningIsDegraded)
{
    struct Case
    {
        uint8_t bits;
        const char* status;
    };
    const Case cases[] = {
        {additional_status::CorrectedVolatileErrorWarning,
         "CorrectedVolatileErrorWarning"},
        {additional_status::CorrectedPersistentErrorWarning,
         "CorrectedPersistentErrorWarning"},
        {additional_status::CorrectedVolatileErrorWarning |
             additional_status::CorrectedPersistentErrorWarning,
         "CorrectedVolatileErrorWarning, CorrectedPersistentErrorWarning"},
    };
    // Health Status, Life Used and Temperature Change.
    for (const uint8_t type : {0x00, 0x02, 0x03})
    {
        for (const auto& c : cases)
        {
            SCOPED_TRACE(std::to_string(type) + ": " + c.status);
            auto w = makeWire(memoryModuleUuid);
            w[mmDeviceEventType] = type;
            // Health Status 0, Life Used and Temperature levels Normal.
            w[mmAdditionalStatus] = c.bits;
            const auto rec = decodeOne(w);
            const auto choice =
                ccid::selectEvent(rec, decode_event_record(rec));
            ASSERT_TRUE(choice);
            EXPECT_EQ(choice->kind, ccid::EventKind::DeviceHealthDegraded);
            EXPECT_EQ(choice->arg, c.status);
        }
    }
}

TEST(EventLogger, AllNormalIsHealthNormal)
{
    auto w = makeWire(memoryModuleUuid);
    w[mmDeviceEventType] = 0x00;
    const auto rec = decodeOne(w);
    const auto choice = ccid::selectEvent(rec, decode_event_record(rec));
    ASSERT_TRUE(choice);
    EXPECT_EQ(choice->kind, ccid::EventKind::DeviceHealthNormal);
}
