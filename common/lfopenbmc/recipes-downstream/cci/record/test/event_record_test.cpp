// Spec-driven tests of the typed event record decoders (event.hpp) against
// CXL r3.1 Tables 8-43 to 8-51 and 8-133. Each Row is one line of the spec
// table; see test_util.hpp.

#include "test_util.hpp"

#include "record/event.hpp"

#include <gtest/gtest.h>

using namespace cxl;
using namespace cxl::test;

// ---- Table 8-43 Common Event Record ----

TEST(CommonEventRecord, Table8_43Offsets)
{
    const std::vector<Row<EventRecord>> rows = {
        {"Event Record Handle", 0x14, 2, 0x1234,
         [](const EventRecord& r) { return r.handle; }},
        {"Related Event Record Handle", 0x16, 2, 0x5678,
         [](const EventRecord& r) { return r.relatedHandle; }},
        {"Event Record Timestamp", 0x18, 8, 0x1122334455667788,
         [](const EventRecord& r) { return r.timestamp; }},
        {"Maintenance Operation Class", 0x20, 1, 0x9A,
         [](const EventRecord& r) { return r.maintOpClass; }},
        {"Maintenance Operation Subclass", 0x21, 1, 0x9B,
         [](const EventRecord& r) { return r.maintOpSubclass; }},
    };
    checkRows(generalMediaUuid, rows,
              [](const EventRecord& r) { return std::optional(r); });
}

TEST(CommonEventRecord, FlagsSeverityAndBits)
{
    auto w = makeWire(generalMediaUuid);
    w[0x11] = 0x02 | 0x08 | 0x40; // Failure, Maintenance Needed, Subclass Valid
    const auto r = decodeOne(w);
    EXPECT_EQ(event_severity(r), Severity::Failure);
    EXPECT_EQ(event_flags_to_str(event_flags_value(r)), "MaintenanceNeeded");
    EXPECT_TRUE(event_flags_value(r) & event_flags::SubclassValid);
}

TEST(CommonEventRecord, RecordTypeFromUuid)
{
    const std::pair<Uuid, RecordType> known[] = {
        {generalMediaUuid, RecordType::GeneralMedia},
        {dramUuid, RecordType::DRAM},
        {memoryModuleUuid, RecordType::MemoryModule},
        {memorySparingUuid, RecordType::MemorySparing},
        {dynamicCapacityUuid, RecordType::DynamicCapacity},
    };
    for (const auto& [uuid, type] : known)
        EXPECT_EQ(event_record_type(decodeOne(makeWire(uuid))), type);
    EXPECT_EQ(event_record_type(decodeOne(makeWire(Uuid{0x12, 0x34}))),
              RecordType::VendorSpecific);
}

// ---- Table 8-45 General Media Event Record ----

TEST(GeneralMediaEvent, Table8_45Offsets)
{
    using D = GeneralMediaEvent;
    const std::vector<Row<D>> rows = {
        {"Physical Address", 0x30, 8, 0x0000000040001041,
         [](const D& d) { return d.physicalAddress; }},
        {"Memory Event Descriptor", 0x38, 1, 0x02,
         [](const D& d) { return d.descriptor; }},
        {"Memory Event Type", 0x39, 1, 0x02,
         [](const D& d) { return d.eventType; }},
        {"Transaction Type", 0x3A, 1, 0x05,
         [](const D& d) { return d.transactionType; }},
        {"Validity Flags", 0x3B, 2, 0x001F, [](const D& d) { return d.validity; }},
        {"Channel", 0x3D, 1, 0xC1, [](const D& d) { return d.channel; }},
        {"Rank", 0x3E, 1, 0xC2, [](const D& d) { return d.rank; }},
        {"Device", 0x3F, 3, 0xABCDEF, [](const D& d) { return d.device; }},
        {"Component Identifier[0]", 0x42, 1, 0xD0,
         [](const D& d) { return d.componentId[0]; }},
        {"Component Identifier[15]", 0x51, 1, 0xDF,
         [](const D& d) { return d.componentId[15]; }},
        {"Adv. Threshold Event Flags", 0x52, 1, 0x03,
         [](const D& d) { return d.advThresholdFlags; }},
        {"Corrected Memory Error Count at Event", 0x53, 3, 0x123456,
         [](const D& d) { return d.correctedErrorCount; }},
        {"Memory Event Sub-Type", 0x56, 1, 0x05,
         [](const D& d) { return d.subType; }},
    };
    checkRows(generalMediaUuid, rows, decode_general_media_event);
}

TEST(GeneralMediaEvent, PhysicalAddressBits)
{
    // Bit0 Volatile, bit1 DPA not repairable, bits[5:2] reserved,
    // bits[63:6] DPA: bit6 belongs to the DPA.
    constexpr uint64_t pa = 0x40001041 | 0x02 | 0x3C;
    EXPECT_EQ(dpa_of(pa), 0x40001040u);
    EXPECT_TRUE(pa_volatile(pa));
    EXPECT_TRUE(pa_not_repairable(pa));
}

TEST(GeneralMediaEvent, MemoryEventTypeEncoding)
{
    using M = MemoryEventType;
    const std::optional<M> want[] = {
        M::MediaEccError,      M::InvalidAddress,
        M::DataPathError,      M::TeStateViolation,
        M::ScrubMediaEccError, M::AdvProgCmeCounterExpiration,
        M::CkidViolation,      std::nullopt};
    for (uint8_t v = 0; v < std::size(want); ++v)
        EXPECT_EQ(gm_memory_event_type(v), want[v]) << "GM wire value " << +v;
}

TEST(GeneralMediaEvent, SubTypeOnlyForDataPathError)
{
    EXPECT_EQ(memory_event_sub_type(MemoryEventType::DataPathError, 0x05),
              MemoryEventSubType::MediaLinkCrcError);
    EXPECT_EQ(memory_event_sub_type(MemoryEventType::MediaEccError, 0x00),
              MemoryEventSubType::NotReported);
    EXPECT_FALSE(memory_event_sub_type(MemoryEventType::MediaEccError, 0x05));
    EXPECT_FALSE(memory_event_sub_type(MemoryEventType::DataPathError, 0x06));
}

// ---- Table 8-46 DRAM Event Record ----

TEST(DramEvent, Table8_46Offsets)
{
    using D = DramEvent;
    const std::vector<Row<D>> rows = {
        {"Physical Address", 0x30, 8, 0x0000000080002001,
         [](const D& d) { return d.physicalAddress; }},
        {"Memory Event Descriptor", 0x38, 1, 0x03,
         [](const D& d) { return d.descriptor; }},
        {"Memory Event Type", 0x39, 1, 0x03,
         [](const D& d) { return d.eventType; }},
        {"Transaction Type", 0x3A, 1, 0x07,
         [](const D& d) { return d.transactionType; }},
        {"Validity Flags", 0x3B, 2, 0x07FF, [](const D& d) { return d.validity; }},
        {"Channel", 0x3D, 1, 0xC1, [](const D& d) { return d.channel; }},
        {"Rank", 0x3E, 1, 0xC2, [](const D& d) { return d.rank; }},
        {"Nibble Mask", 0x3F, 3, 0x000208, [](const D& d) { return d.nibbleMask; }},
        {"Bank Group", 0x42, 1, 0xB1, [](const D& d) { return d.bankGroup; }},
        {"Bank", 0x43, 1, 0xB2, [](const D& d) { return d.bank; }},
        {"Row", 0x44, 3, 0x0A0B0C, [](const D& d) { return d.row; }},
        {"Column", 0x47, 2, 0x0D0E, [](const D& d) { return d.column; }},
        {"Correction Mask 0", 0x49, 8, 0x1111111111111111,
         [](const D& d) { return d.correctionMask[0]; }},
        {"Correction Mask 1", 0x51, 8, 0x2222222222222222,
         [](const D& d) { return d.correctionMask[1]; }},
        {"Correction Mask 2", 0x59, 8, 0x3333333333333333,
         [](const D& d) { return d.correctionMask[2]; }},
        {"Correction Mask 3", 0x61, 8, 0x4444444444444444,
         [](const D& d) { return d.correctionMask[3]; }},
        {"Component Identifier[0]", 0x69, 1, 0xE0,
         [](const D& d) { return d.componentId[0]; }},
        {"Component Identifier[15]", 0x78, 1, 0xEF,
         [](const D& d) { return d.componentId[15]; }},
        {"Sub-channel", 0x79, 1, 0x5C, [](const D& d) { return d.subChannel; }},
        {"Adv. Threshold Event Flags", 0x7A, 1, 0x02,
         [](const D& d) { return d.advThresholdFlags; }},
        {"CVME Count at Event", 0x7B, 3, 0x654321,
         [](const D& d) { return d.correctedErrorCount; }},
        {"Memory Event Sub-Type", 0x7E, 1, 0x02,
         [](const D& d) { return d.subType; }},
    };
    checkRows(dramUuid, rows, decode_dram_event);
}

// DRAM orders 01h..04h differently from General Media. Both used to be
// decoded with the General Media table.
TEST(DramEvent, MemoryEventTypeEncodingDiffersFromGeneralMedia)
{
    using M = MemoryEventType;
    const std::optional<M> want[] = {
        M::MediaEccError,    M::ScrubMediaEccError,
        M::InvalidAddress,   M::DataPathError,
        M::TeStateViolation, M::AdvProgCmeCounterExpiration,
        M::CkidViolation,    std::nullopt};
    for (uint8_t v = 0; v < std::size(want); ++v)
        EXPECT_EQ(dram_memory_event_type(v), want[v]) << "DRAM wire value " << +v;

    auto w = makeWire(dramUuid);
    w[0x39] = 0x03;
    EXPECT_EQ(decode_dram_event(decodeOne(w))->memoryEventType, M::DataPathError);
}

// ---- Table 8-47 Memory Module Event Record ----

TEST(MemoryModuleEvent, Table8_47Offsets)
{
    using D = MemoryModuleEvent;
    const std::vector<Row<D>> rows = {
        {"Device Event Type", 0x30, 1, 0x07,
         [](const D& d) { return d.deviceEventType; }},
        // 31h: Device Health Information, Table 8-133 at 31h + n.
        {"Health: Health Status", 0x31, 1, 0x05,
         [](const D& d) { return d.health.healthStatus; }},
        {"Health: Media Status", 0x32, 1, 0x02,
         [](const D& d) { return d.health.mediaStatus; }},
        {"Health: Additional Status", 0x33, 1, 0x15,
         [](const D& d) { return d.health.additionalStatus; }},
        {"Health: Life Used", 0x34, 1, 0x40,
         [](const D& d) { return d.health.lifeUsed; }},
        {"Health: Device Temperature", 0x35, 2, 0xFFFB,
         [](const D& d) { return static_cast<uint16_t>(d.health.deviceTemperature); }},
        {"Health: Dirty Shutdown Count", 0x37, 4, 0x01020304,
         [](const D& d) { return d.health.dirtyShutdownCount; }},
        {"Health: Corrected Volatile Error Count", 0x3B, 4, 0x05060708,
         [](const D& d) { return d.health.correctedVolatileErrors; }},
        {"Health: Corrected Persistent Error Count", 0x3F, 4, 0x090A0B0C,
         [](const D& d) { return d.health.correctedPersistentErrors; }},
        {"Validity Flags", 0x43, 2, 0x0003, [](const D& d) { return d.validity; }},
        {"Component Identifier[0]", 0x45, 1, 0xD0,
         [](const D& d) { return d.componentId[0]; }},
        {"Component Identifier[15]", 0x54, 1, 0xDF,
         [](const D& d) { return d.componentId[15]; }},
        {"Device Event Sub-Type", 0x55, 1, 0x02,
         [](const D& d) { return d.subType; }},
    };
    checkRows(memoryModuleUuid, rows, decode_memory_module_event);
}

TEST(MemoryModuleEvent, SubTypeOnlyForMemoryMediaFruError)
{
    EXPECT_EQ(device_event_sub_type(0x07, 0x02),
              DeviceEventSubType::UnsupportedConfigurationData);
    EXPECT_EQ(device_event_sub_type(0x03, 0x00), DeviceEventSubType::NotReported);
    EXPECT_FALSE(device_event_sub_type(0x03, 0x02));
    EXPECT_FALSE(device_event_sub_type(0x07, 0x04));
}

// ---- Table 8-133 Get Health Info Output Payload ----

TEST(HealthInfo, Table8_133Offsets)
{
    std::array<uint8_t, 0x12> pl{};
    auto put8 = [&](unsigned off, unsigned len, uint64_t v) {
        for (unsigned i = 0; i < len; ++i)
            pl[off + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    put8(0x00, 1, 0x0F);
    put8(0x01, 1, 0x09);
    put8(0x02, 1, 0x39);
    put8(0x03, 1, 0x64);
    put8(0x04, 2, 0xFFF6);
    put8(0x06, 4, 0x11223344);
    put8(0x0A, 4, 0x55667788);
    put8(0x0E, 4, 0xFFFFFFFF);

    HealthInfoResult h{};
    ASSERT_TRUE(decode_get_health_info_rsp(pl, h));
    EXPECT_EQ(h.healthStatus, 0x0F);
    EXPECT_EQ(h.mediaStatus, 0x09);
    EXPECT_EQ(h.additionalStatus, 0x39);
    EXPECT_EQ(h.lifeUsed, 0x64);
    EXPECT_EQ(h.deviceTemperature, -10) << "2's complement";
    EXPECT_EQ(h.dirtyShutdownCount, 0x11223344u);
    EXPECT_EQ(h.correctedVolatileErrors, 0x55667788u);
    EXPECT_EQ(h.correctedPersistentErrors, 0xFFFFFFFFu);
}

TEST(HealthInfo, AdditionalStatusAndHealthStatus)
{
    // 0x39 = 0b0011_1001: Life Used 01b Warning, Temperature 10b Critical,
    // bit4 and bit5 set.
    EXPECT_EQ(life_used_level(0x39), HealthLevel::Warning);
    EXPECT_EQ(temperature_level(0x39), HealthLevel::Critical);
    EXPECT_FALSE(life_used_level(0x03)) << "11b is reserved";
    EXPECT_TRUE(0x39 & additional_status::CorrectedVolatileErrorWarning);
    EXPECT_TRUE(0x39 & additional_status::CorrectedPersistentErrorWarning);
    EXPECT_EQ(health_status_to_str(0x08), "MemoryCapacityDegraded");
    EXPECT_EQ(health_status_to_str(0x00), "Normal");
    EXPECT_EQ(media_status_to_str(0x09), "All Data Loss Imminent");
    EXPECT_EQ(media_status_to_str(0x0A), "Unknown(10)");
}

// ---- Table 8-48 Memory Sparing Event Record ----

TEST(MemorySparingEvent, Table8_48Offsets)
{
    using D = MemorySparingEvent;
    const std::vector<Row<D>> rows = {
        {"Maintenance Operation Class", 0x30, 1, 0x91,
         [](const D& d) { return d.maintOpClass; }},
        {"Maintenance Operation Subclass", 0x31, 1, 0x92,
         [](const D& d) { return d.maintOpSubclass; }},
        {"Flags", 0x32, 1, 0x07, [](const D& d) { return d.flags; }},
        {"Result", 0x33, 1, 0x01, [](const D& d) { return d.result; }},
        {"Validity Flags", 0x34, 2, 0x03FF, [](const D& d) { return d.validity; }},
        {"Spare Resource Available", 0x3C, 2, 0x0002,
         [](const D& d) { return d.spareResourceAvailable; }},
        {"Channel", 0x3E, 1, 0xC1, [](const D& d) { return d.channel; }},
        {"Rank", 0x3F, 1, 0xC2, [](const D& d) { return d.rank; }},
        {"Nibble Mask", 0x40, 3, 0x0A0B0C, [](const D& d) { return d.nibbleMask; }},
        {"Bank Group", 0x43, 1, 0xB1, [](const D& d) { return d.bankGroup; }},
        {"Bank", 0x44, 1, 0xB2, [](const D& d) { return d.bank; }},
        {"Row", 0x45, 3, 0x123456, [](const D& d) { return d.row; }},
        {"Column", 0x48, 2, 0x789A, [](const D& d) { return d.column; }},
        {"Component Identifier[0]", 0x4A, 1, 0xD0,
         [](const D& d) { return d.componentId[0]; }},
        {"Component Identifier[15]", 0x59, 1, 0xDF,
         [](const D& d) { return d.componentId[15]; }},
        {"Sub-Channel", 0x5A, 1, 0x5C, [](const D& d) { return d.subChannel; }},
    };
    checkRows(memorySparingUuid, rows, decode_memory_sparing_event);
}

TEST(MemorySparingEvent, Result)
{
    EXPECT_EQ(sparing_result(0x00), SparingResult::Success);
    EXPECT_EQ(sparing_result(0x01), SparingResult::ResourcesExhausted);
    EXPECT_EQ(sparing_result(0xFF), SparingResult::GeneralFailure);
    EXPECT_FALSE(sparing_result(0x02));
}

// ---- Tables 8-50 / 8-51 Dynamic Capacity Event Record and Extent ----

TEST(DynamicCapacityEvent, Table8_50And8_51Offsets)
{
    using D = DynamicCapacityEvent;
    const std::vector<Row<D>> rows = {
        {"Dynamic Capacity Event Type", 0x30, 1, 0x03,
         [](const D& d) { return d.eventType; }},
        {"Validity Flags", 0x31, 1, 0x01, [](const D& d) { return d.validity; }},
        {"Host ID", 0x32, 2, 0xABCD, [](const D& d) { return d.hostId; }},
        {"Updated Region Index", 0x34, 1, 0x07,
         [](const D& d) { return d.updatedRegionIndex; }},
        {"Flags", 0x35, 1, 0x01, [](const D& d) { return d.flags; }},
        // Dynamic Capacity Extent, Table 8-51, at 38h + n.
        {"Extent: Starting DPA", 0x38, 8, 0x0000001000000000,
         [](const D& d) { return d.extent.startDpa; }},
        {"Extent: Length", 0x40, 8, 0x0000000010000000,
         [](const D& d) { return d.extent.length; }},
        {"Extent: Tag[0]", 0x48, 1, 0xA0, [](const D& d) { return d.extent.tag[0]; }},
        {"Extent: Tag[15]", 0x57, 1, 0xAF, [](const D& d) { return d.extent.tag[15]; }},
        {"Extent: Shared Extent Sequence", 0x58, 2, 0x4321,
         [](const D& d) { return d.extent.sharedExtentSeq; }},
        {"Number of Available Extents", 0x78, 4, 0x11223344,
         [](const D& d) { return d.availableExtents; }},
        {"Number of Available Tags", 0x7C, 4, 0x55667788,
         [](const D& d) { return d.availableTags; }},
    };
    checkRows(dynamicCapacityUuid, rows, decode_dynamic_capacity_event);
}

TEST(DynamicCapacityEvent, StartingDpaReservedBits)
{
    auto w = makeWire(dynamicCapacityUuid);
    put(w, 0x38, 8, 0x0000001000000000 | 0x3F); // Table 8-51: bits[5:0] reserved
    EXPECT_EQ(decode_dynamic_capacity_event(decodeOne(w))->extent.startDpa,
              0x0000001000000000u);
}

TEST(DynamicCapacityEvent, EventType)
{
    EXPECT_EQ(dc_event_type(0x03), DcEventType::RegionConfigurationUpdated);
    EXPECT_EQ(dc_event_type(0x05), DcEventType::CapacityReleased);
    EXPECT_FALSE(dc_event_type(0x06));
}

// ---- Common Event Record (Table 8-43) ----

TEST(EventRecord, HeaderOffsets)
{
    auto w = makeWire(generalMediaUuid);
    w[0x10] = 0x70;                       // Event Record Length
    put(w, 0x11, 3, 0x000040);            // Event Record Flags
    put(w, 0x14, 2, 0x1234);              // Event Record Handle
    put(w, 0x16, 2, 0x5678);              // Related Event Record Handle
    put(w, 0x18, 8, 0x1122334455667788);  // Event Record Timestamp
    put(w, 0x20, 1, 0x9A);                // Maintenance Operation Class
    put(w, 0x21, 1, 0xBC);                // Maintenance Operation Subclass
    const auto r = parse_event_record(w);
    EXPECT_EQ(r.uuid, generalMediaUuid);
    EXPECT_EQ(r.length, 0x70);
    EXPECT_EQ(event_flags_value(r), 0x000040u);
    EXPECT_EQ(r.handle, 0x1234);
    EXPECT_EQ(r.relatedHandle, 0x5678);
    EXPECT_EQ(r.timestamp, 0x1122334455667788u);
    EXPECT_EQ(r.maintOpClass, 0x9A);
    EXPECT_EQ(r.maintOpSubclass, 0xBC);
}

TEST(EventRecord, RawKeepsTheWholeRecord)
{
    auto w = makeWire(generalMediaUuid);
    w[0x30] = 0xA5;
    w[0x7F] = 0x5A;
    const auto r = parse_event_record(w);
    EXPECT_EQ(r.raw, w);
    EXPECT_EQ(r.data[0x00], 0xA5);
    EXPECT_EQ(r.data[0x4F], 0x5A);
}
