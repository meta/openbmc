// Tests of decode_event_record() and the EventRecordHandlers: which fields
// appear under which spec conditions, the enum kinds handed to ccid, and the
// summary line. Offsets are covered by event_record_test.cpp.

#include "test_util.hpp"

#include "record/record_handler.hpp"

#include <gtest/gtest.h>

using namespace cxl;
using namespace cxl::test;

namespace {

const DecodedField* field(const DecodedRecord& d, const std::string& key)
{
    for (const auto& f : d.fields)
        if (f.key == key)
            return &f;
    return nullptr;
}

DecodedRecord decode(const WireRecord& w)
{
    return decode_event_record(decodeOne(w));
}

} // namespace

// ---- dispatch ----

TEST(DecodeEventRecord, EveryMemoryDeviceRecordTypeHasAHandler)
{
    for (const auto& uuid : {generalMediaUuid, dramUuid, memoryModuleUuid,
                             memorySparingUuid, dynamicCapacityUuid})
        EXPECT_TRUE(decode(makeWire(uuid)).bodyDecoded);
}

TEST(DecodeEventRecord, UnknownRecordFallsBackToHeader)
{
    const auto d = decode(makeWire(Uuid{0x12, 0x34}));
    EXPECT_FALSE(d.bodyDecoded);
    EXPECT_EQ(d.type, RecordType::VendorSpecific);
    EXPECT_EQ(d.summary,
              "Vendor Specific Event: UUID 12340000-0000-0000-0000-000000000000");
    ASSERT_NE(field(d, "UUID"), nullptr);
}

// ---- common header ----

TEST(DecodeEventRecord, HeaderFieldsOnlyWhenPresent)
{
    auto w = makeWire(generalMediaUuid);
    auto d = decode(w);
    EXPECT_EQ(field(d, "FLAGS"), nullptr);
    EXPECT_EQ(field(d, "RELATED_HANDLE"), nullptr);
    EXPECT_EQ(field(d, "MAINTENANCE_OP_CLASS"), nullptr);

    w[0x11] = 0x08;          // Maintenance Needed, no Subclass Valid
    put(w, 0x16, 2, 0x0042); // Related Event Record Handle
    w[0x20] = 0x01;          // Maintenance Operation Class
    d = decode(w);
    EXPECT_EQ(field(d, "FLAGS")->value, "MaintenanceNeeded");
    EXPECT_EQ(field(d, "RELATED_HANDLE")->value, "0x0042");
    EXPECT_EQ(field(d, "MAINTENANCE_OP_CLASS")->value, "0x01");
    EXPECT_EQ(field(d, "MAINTENANCE_OP_SUBCLASS"), nullptr)
        << "subclass needs flags bit6";
}

// ---- General Media ----

TEST(GeneralMediaHandler, SummaryAndFields)
{
    auto w = makeWire(generalMediaUuid);
    w[0x11] = 0x02;                  // Failure
    put(w, 0x30, 8, 0x40001001);     // volatile
    w[0x38] = 0x01;                  // uncorrectable
    w[0x39] = 0x00;                  // Media ECC Error
    w[0x3A] = 0x01;                  // Host Read
    w[0x3B] = 0x01;                  // only Channel valid
    w[0x3D] = 3;
    const auto d = decode(w);

    EXPECT_EQ(d.severity, Severity::Failure);
    EXPECT_EQ(d.summary, "General Media Event: Media ECC Error (uncorrectable), "
                         "Host Read, DPA 0x0000000040001000");
    EXPECT_EQ(field(d, "DPA")->value,
              "0x0000000040001000 (volatile, repairable)");
    // Rank (bit1) and Device (bit2) are not valid, so only Channel shows.
    EXPECT_EQ(field(d, "LOCATION")->value, "Channel 3");
    // The summary already names these; DPA adds the PA flags, so it stays.
    EXPECT_TRUE(field(d, "UNCORRECTABLE")->inSummary);
    EXPECT_TRUE(field(d, "MEMORY_EVENT_TYPE")->inSummary);
    EXPECT_TRUE(field(d, "TRANSACTION_TYPE")->inSummary);
    EXPECT_FALSE(field(d, "DPA")->inSummary);
    EXPECT_EQ(field(d, "THRESHOLD_EVENT"), nullptr) << "listed only when set";
    EXPECT_EQ(field(d, "POISON_LIST_OVERFLOW"), nullptr) << "listed only when set";
    EXPECT_EQ(field(d, "ADV_THRESHOLD_FLAGS"), nullptr) << "not a threshold event";
    EXPECT_EQ(field(d, "MEMORY_EVENT_SUB_TYPE"), nullptr) << "not a data path error";
}

TEST(GeneralMediaHandler, EnumFieldsCarryKindAndCode)
{
    auto w = makeWire(generalMediaUuid);
    w[0x39] = 0x02; // Data Path Error
    w[0x3A] = 0x05; // Media Patrol Scrub
    w[0x56] = 0x05; // Media Link CRC Error
    const auto d = decode(w);

    const auto* t = field(d, "MEMORY_EVENT_TYPE");
    EXPECT_EQ(t->kind, FieldKind::MemoryEventType);
    EXPECT_EQ(t->code, static_cast<uint8_t>(MemoryEventType::DataPathError));
    EXPECT_EQ(field(d, "TRANSACTION_TYPE")->value, "Media Patrol Scrub");
    EXPECT_EQ(field(d, "TRANSACTION_TYPE")->kind, FieldKind::TransactionType);
    const auto* s = field(d, "MEMORY_EVENT_SUB_TYPE");
    EXPECT_EQ(s->value, "Media Link CRC Error");
    EXPECT_EQ(s->kind, FieldKind::MemoryEventSubType);
}

TEST(GeneralMediaHandler, ReservedEncodingIsPlainText)
{
    auto w = makeWire(generalMediaUuid);
    w[0x39] = 0x07; // reserved Memory Event Type
    w[0x3A] = 0x09; // reserved Transaction Type
    const auto d = decode(w);
    // No kind: ccid must not map a reserved value to a PDI enum.
    EXPECT_EQ(field(d, "MEMORY_EVENT_TYPE")->kind, FieldKind::None);
    EXPECT_EQ(field(d, "MEMORY_EVENT_TYPE")->value, "Unknown(7)");
    EXPECT_EQ(field(d, "TRANSACTION_TYPE")->kind, FieldKind::None);
}

TEST(GeneralMediaHandler, ThresholdFieldsOnlyForThresholdEvents)
{
    auto w = makeWire(generalMediaUuid);
    w[0x38] = 0x02;            // Threshold Event
    w[0x52] = 0x02;
    put(w, 0x53, 3, 16);
    const auto d = decode(w);
    EXPECT_EQ(field(d, "ADV_THRESHOLD_FLAGS")->value, "0x02");
    EXPECT_EQ(field(d, "CORRECTED_ERROR_COUNT")->value, "16");
}

// ---- DRAM ----

TEST(DramHandler, UsesDramEventTypeEncoding)
{
    auto w = makeWire(dramUuid);
    w[0x39] = 0x03; // DRAM 03h Data Path Error (GM 03h is TE State Violation)
    const auto d = decode(w);
    EXPECT_EQ(field(d, "MEMORY_EVENT_TYPE")->value, "Data Path Error");
    EXPECT_EQ(field(d, "MEMORY_EVENT_TYPE")->code,
              static_cast<uint8_t>(MemoryEventType::DataPathError));
    EXPECT_TRUE(d.summary.starts_with("DRAM Event: Data Path Error"));
}

TEST(DramHandler, LocationAndCorrectionMaskFollowValidity)
{
    auto w = makeWire(dramUuid);
    put(w, 0x3B, 2, 0x0020 | 0x0080); // Row and Correction Mask valid
    put(w, 0x44, 3, 0x000034);
    put(w, 0x49, 8, 0x0000000000000011); // bits 0, 4
    put(w, 0x51, 8, 0x0000000000000002); // bit 65
    const auto d = decode(w);
    // Column, Channel, Rank and Sub-channel are not valid.
    EXPECT_EQ(field(d, "LOCATION")->value, "Row 52");
    EXPECT_EQ(field(d, "CORRECTION_MASK")->value, "bits 0, 4, 65");
}

TEST(DramHandler, FullLocationAndSingleCorrectedBit)
{
    // The record from EID 10 with error injection (2026-11-05).
    auto w = makeWire(dramUuid);
    put(w, 0x30, 8, 0x0000000100000001); // DPA 0x100000000, volatile
    put(w, 0x3B, 2, 0x00FF);             // Channel .. Correction Mask valid
    w[0x43] = 1;                         // Bank
    put(w, 0x44, 3, 0x000806);           // Row
    put(w, 0x47, 2, 0x0660);             // Column
    put(w, 0x49, 8, 0x0000000000000001);
    const auto d = decode(w);
    EXPECT_EQ(field(d, "DPA")->value,
              "0x0000000100000000 (volatile, repairable)");
    EXPECT_EQ(field(d, "LOCATION")->value,
              "Channel 0, Rank 0, Bank Group 0, Bank 1, Row 2054, Column 1632");
    EXPECT_EQ(field(d, "CORRECTION_MASK")->value, "bit 0");
}

TEST(DramHandler, ValidButEmptyCorrectionMask)
{
    auto w = makeWire(dramUuid);
    put(w, 0x3B, 2, 0x0080);
    const auto d = decode(w);
    EXPECT_EQ(field(d, "CORRECTION_MASK")->value, "none");
    EXPECT_EQ(field(d, "LOCATION"), nullptr) << "no location field valid";
}

// ---- Memory Module ----

TEST(MemoryModuleHandler, HealthFields)
{
    auto w = makeWire(memoryModuleUuid);
    w[0x30] = 0x03;               // Temperature Change
    w[0x31] = 0x01;               // Maintenance Needed
    w[0x33] = 0x04;               // Temperature Warning
    w[0x34] = 0xFF;               // Life Used not implemented
    put(w, 0x35, 2, 0xFFFD);      // -3 C
    const auto d = decode(w);

    EXPECT_EQ(d.summary, "Memory Module Event: Temperature Change, health "
                         "MaintenanceNeeded, media Normal");
    EXPECT_EQ(field(d, "TEMPERATURE")->value, "-3");
    EXPECT_EQ(field(d, "TEMPERATURE_STATUS")->value, "Warning");
    EXPECT_EQ(field(d, "TEMPERATURE_STATUS")->kind, FieldKind::HealthLevel);
    EXPECT_EQ(field(d, "LIFE_USED"), nullptr) << "FFh = not implemented";
    EXPECT_EQ(field(d, "DEVICE_EVENT_SUB_TYPE"), nullptr);
}

TEST(MemoryModuleHandler, SameHealthFieldsAsGetHealthInfo)
{
    auto w = makeWire(memoryModuleUuid);
    w[0x31] = 0x02;
    w[0x33] = 0x01;
    const auto rec = decodeOne(w);
    const auto fromRecord = decode_event_record(rec);
    const auto fromHealth =
        describe_health_info(decode_memory_module_event(rec)->health);
    for (const auto& h : fromHealth)
    {
        const auto* f = field(fromRecord, h.key);
        ASSERT_NE(f, nullptr) << h.key;
        EXPECT_EQ(f->value, h.value) << h.key;
    }
}

// ---- Memory Sparing ----

TEST(MemorySparingHandler, KeysDoNotCollideWithHeader)
{
    auto w = makeWire(memorySparingUuid);
    w[0x20] = 0x01; // header Maintenance Operation Class
    w[0x30] = 0x02; // sparing Maintenance Operation Class
    const auto d = decode(w);
    EXPECT_EQ(field(d, "MAINTENANCE_OP_CLASS")->value, "0x01");
    EXPECT_EQ(field(d, "SPARING_MAINTENANCE_OP_CLASS")->value, "0x02");
}

TEST(MemorySparingHandler, SpareResourcesOnlyOnSuccess)
{
    auto w = makeWire(memorySparingUuid);
    w[0x33] = 0x00;          // Success
    put(w, 0x3C, 2, 3);
    EXPECT_EQ(field(decode(w), "SPARE_RESOURCES_AVAILABLE")->value, "3 or more");

    w[0x33] = 0x01;          // Resources Exhausted
    const auto d = decode(w);
    EXPECT_EQ(field(d, "SPARE_RESOURCES_AVAILABLE"), nullptr);
    EXPECT_EQ(field(d, "SPARING_RESULT")->value, "Resources Exhausted");
    EXPECT_EQ(field(d, "SPARING_RESULT")->kind, FieldKind::SparingResult);
}

// ---- Dynamic Capacity ----

TEST(DynamicCapacityHandler, FieldsDependOnEventType)
{
    auto w = makeWire(dynamicCapacityUuid);
    w[0x30] = 0x03;          // Region Configuration Updated
    w[0x34] = 7;
    put(w, 0x32, 2, 0xABCD);
    auto d = decode(w);
    EXPECT_EQ(field(d, "UPDATED_REGION_INDEX")->value, "7");
    EXPECT_EQ(field(d, "HOST_ID"), nullptr);

    w[0x30] = 0x04;          // Add Capacity Response
    d = decode(w);
    EXPECT_EQ(field(d, "UPDATED_REGION_INDEX"), nullptr);
    EXPECT_EQ(field(d, "HOST_ID")->value, "0xABCD");
    EXPECT_EQ(field(d, "AVAILABLE_EXTENTS"), nullptr) << "Validity bit0 clear";
}
