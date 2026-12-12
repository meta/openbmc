#pragma once
// Event record decode (CXL r3.1 section 8.2.9.2.1): the Common Event
// Record (Table 8-43) and the General Media, DRAM, Memory Module, Memory
// Sparing and Dynamic Capacity record bodies (Tables 8-45 to 8-51).
// Pure decode with no I/O and no D-Bus dependency; ccid maps the records to
// phosphor-logging events.

#include "types.hpp"

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>

namespace cxl {

/** Severity, bits [1:0] of the Event Record Flags. */
enum class Severity : uint8_t {
    Informational = 0,
    Warning       = 1,
    Failure       = 2,
    Fatal         = 3,
};

/** Record type, selected by the Event Record Identifier UUID. */
enum class RecordType : uint8_t {
    GeneralMedia,
    DRAM,
    MemoryModule,
    DynamicCapacity,
    PhysicalSwitch,
    VirtualSwitch,
    MLDPort,
    MemorySparing,
    VendorSpecific,
};

/** Memory Event Type of a General Media or DRAM record, by meaning.
 *  The two record types encode it differently (CXL r3.1 Tables 8-45 and
 *  8-46), so never compare the raw wire byte against these values; use the
 *  decoded GeneralMediaEvent/DramEvent::memoryEventType instead.
 *  The enumerator values happen to follow the General Media encoding. */
enum class MemoryEventType : uint8_t {
    MediaEccError               = 0x00,
    InvalidAddress              = 0x01,
    DataPathError               = 0x02,
    TeStateViolation            = 0x03,
    ScrubMediaEccError          = 0x04,
    AdvProgCmeCounterExpiration = 0x05,
    CkidViolation               = 0x06,
};

/** Memory Event Sub-Type (GM 56h, DRAM 7Eh). Only defined for Data Path
 *  Error; for every other Memory Event Type only NotReported is defined. */
enum class MemoryEventSubType : uint8_t {
    NotReported                   = 0x00,
    InternalDatapathError         = 0x01,
    MediaLinkCommandTrainingError = 0x02,
    MediaLinkControlTrainingError = 0x03,
    MediaLinkDataTrainingError    = 0x04,
    MediaLinkCrcError             = 0x05,
};

/** Memory Event Descriptor bits (GM / DRAM offset 38h). */
namespace media_descriptor {
inline constexpr uint8_t Uncorrectable      = 1u << 0;
inline constexpr uint8_t Threshold          = 1u << 1;
inline constexpr uint8_t PoisonListOverflow = 1u << 2;
} // namespace media_descriptor

/** Advanced Programmable Corrected Memory Error Threshold Event Flags
 *  (GM 52h, DRAM 7Ah). Valid only when the descriptor Threshold bit is set
 *  and the Advanced Programmable Threshold Feature is enabled. */
namespace adv_threshold_flags {
inline constexpr uint8_t MultipleComponents = 1u << 0;
inline constexpr uint8_t ThresholdExceeded  = 1u << 1;
} // namespace adv_threshold_flags

/** Event Record Flags (24 bits) other than severity. */
namespace event_flags {
inline constexpr uint32_t PermanentCondition     = 1u << 2;
inline constexpr uint32_t MaintenanceNeeded      = 1u << 3;
inline constexpr uint32_t PerformanceDegraded    = 1u << 4;
inline constexpr uint32_t HardwareReplacement    = 1u << 5;
inline constexpr uint32_t SubclassValid          = 1u << 6;
// Bits [23:7] are reserved in CXL r3.1.
} // namespace event_flags

/** General Media Event Record body (CXL r3.1 Table 8-45, record offset 30h). */
struct GeneralMediaEvent {
    uint64_t physicalAddress;      // raw: bit0 volatile, bit1 not repairable
    uint8_t  descriptor;           // bit0 uncorrectable, bit1 threshold, bit2 poison list overflow
    uint8_t  eventType;            // raw wire value, General Media encoding
    std::optional<MemoryEventType> memoryEventType; // nullopt = reserved encoding
    uint8_t  transactionType;
    uint16_t validity;             // bit0 channel, bit1 rank, bit2 device, bit3 component id,
                                   // bit4 component id format (set = Table 8-44, PLDM)
    uint8_t  channel;
    uint8_t  rank;
    uint32_t device;               // 24 bit
    std::array<uint8_t, 16> componentId;
    uint8_t  advThresholdFlags;    // 52h, see adv_threshold_flags
    uint32_t correctedErrorCount;  // 53h, 24 bit: Corrected Memory Error Count at Event
    uint8_t  subType;              // 56h, raw Memory Event Sub-Type
};

/** DRAM Event Record body (CXL r3.1 Table 8-46, record offset 30h). */
struct DramEvent {
    uint64_t physicalAddress;
    uint8_t  descriptor;
    uint8_t  eventType;            // raw wire value, DRAM encoding (differs from GM)
    std::optional<MemoryEventType> memoryEventType; // nullopt = reserved encoding
    uint8_t  transactionType;
    uint16_t validity;             // bit0 channel .. bit7 correction mask,
                                   // bit8 component id, bit9 id format, bit10 sub-channel
    uint8_t  channel;
    uint8_t  rank;
    uint32_t nibbleMask;           // 24 bit
    uint8_t  bankGroup;
    uint8_t  bank;
    uint32_t row;                  // 24 bit
    uint16_t column;
    std::array<uint64_t, 4> correctionMask;
    std::array<uint8_t, 16> componentId; // valid when validity bit8
    uint8_t  subChannel;                 // valid when validity bit10
    uint8_t  advThresholdFlags;    // 7Ah, see adv_threshold_flags
    uint32_t correctedErrorCount;  // 7Bh, 24 bit: CVME Count at Event
    uint8_t  subType;              // 7Eh, raw Memory Event Sub-Type
};

/** Memory Module Event Record body (CXL r3.1 Table 8-47, record offset 30h). */
struct MemoryModuleEvent {
    uint8_t  deviceEventType;      // 30h
    HealthInfoResult health;       // 31h, 12h bytes, Table 8-133
    uint16_t validity;             // 43h, see mm_validity
    std::array<uint8_t, 16> componentId; // 45h
    uint8_t  subType;              // 55h, raw Device Event Sub-Type
};

// ---- Device health information (CXL r3.1 Table 8-133) ----

/** Health Status bits (offset 00h). All clear = healthy. */
namespace health_status {
inline constexpr uint8_t MaintenanceNeeded         = 1u << 0;
inline constexpr uint8_t PerformanceDegraded       = 1u << 1;
inline constexpr uint8_t HardwareReplacementNeeded = 1u << 2;
inline constexpr uint8_t MemoryCapacityDegraded    = 1u << 3;
} // namespace health_status

/** Additional Status (offset 02h) single-bit warnings. */
namespace additional_status {
inline constexpr uint8_t CorrectedVolatileErrorWarning   = 1u << 4; // set = Warning or Failure
inline constexpr uint8_t CorrectedPersistentErrorWarning = 1u << 5;
} // namespace additional_status

/** Two-bit status level used by Additional Status Life Used (bits 1:0) and
 *  Device Temperature (bits 3:2). 11b is reserved. */
enum class HealthLevel : uint8_t {
    Normal   = 0,
    Warning  = 1,
    Critical = 2,
};

/** HealthInfoResult::lifeUsed / deviceTemperature value of a device that
 *  does not implement the field. */
inline constexpr uint8_t lifeUsedNotImplemented    = 0xFF;
inline constexpr int16_t temperatureNotImplemented = 0x7FFF;

/** @brief Life Used level, Additional Status bits [1:0].
 *  @param[in] additionalStatus HealthInfoResult::additionalStatus.
 *  @return The level, or nullopt for the reserved encoding 11b.
 */
std::optional<HealthLevel> life_used_level(uint8_t additionalStatus);

/** @brief Device Temperature level, Additional Status bits [3:2].
 *  @param[in] additionalStatus HealthInfoResult::additionalStatus.
 *  @return The level, or nullopt for the reserved encoding 11b.
 */
std::optional<HealthLevel> temperature_level(uint8_t additionalStatus);

/// Set Health Status bits joined with '|'; "Normal" if none.
std::string health_status_to_str(uint8_t healthStatus);

/** @brief Name of a Media Status (Table 8-133, offset 01h).
 *  @param[in] mediaStatus HealthInfoResult::mediaStatus.
 *  @return The name, or "Unknown(<raw>)" for a reserved encoding.
 */
std::string media_status_to_str(uint8_t mediaStatus);

/** Highest defined Media Status: 09h, All Data Loss Imminent. */
inline constexpr uint8_t mediaStatusMax = 0x09;

/** @brief Name of a health level.
 *  @param[in] level Level from life_used_level() or temperature_level().
 *  @return "Normal", "Warning" or "Critical", or "Reserved" for nullopt.
 */
std::string health_level_to_str(std::optional<HealthLevel> level);

/** Memory Module Validity Flags (CXL r3.1 Table 8-47, offset 43h). */
namespace mm_validity {
inline constexpr uint16_t ComponentId     = 1u << 0;
inline constexpr uint16_t ComponentIdPldm = 1u << 1; // with bit0: Table 8-44
} // namespace mm_validity

/** Device Event Sub-Type (offset 55h). Only defined for Device Event Type
 *  07h Memory Media FRU Error; otherwise only NotReported is defined. */
enum class DeviceEventSubType : uint8_t {
    NotReported                  = 0x00,
    InvalidConfigurationData     = 0x01,
    UnsupportedConfigurationData = 0x02,
    UnsupportedMemoryMediaFru    = 0x03,
};
/** Device Event Type for which the Device Event Sub-Type is defined. */
inline constexpr uint8_t deviceEventMemoryMediaFruError = 0x07;

/** Memory Sparing Event Record body (CXL r3.1 Table 8-48, record offset 30h).
 *  Location fields are reported as in the DRAM event for the errors. */
struct MemorySparingEvent {
    uint8_t  maintOpClass;         // 30h, Table 8-110
    uint8_t  maintOpSubclass;      // 31h
    uint8_t  flags;                // 32h, see sparing_flags
    uint8_t  result;               // 33h, raw; see sparing_result()
    uint16_t validity;             // 34h, see sparing_validity
    uint16_t spareResourceAvailable; // 3Ch: 0..2 = that many more, 3 = 3 or more;
                                     //      valid only when result is Success
    uint8_t  channel;              // 3Eh
    uint8_t  rank;                 // 3Fh
    uint32_t nibbleMask;           // 40h, 24 bit
    uint8_t  bankGroup;            // 43h
    uint8_t  bank;                 // 44h
    uint32_t row;                  // 45h, 24 bit
    uint16_t column;               // 48h
    std::array<uint8_t, 16> componentId; // 4Ah
    uint8_t  subChannel;           // 5Ah
};

/** Memory Sparing Event Record Flags (offset 32h). */
namespace sparing_flags {
inline constexpr uint8_t QueryResources  = 1u << 0; // responding to a resource check
inline constexpr uint8_t HardSparing     = 1u << 1; // permanent, survives Conventional Reset
inline constexpr uint8_t DeviceInitiated = 1u << 2; // else the host initiated it
} // namespace sparing_flags

/** Memory Sparing Validity Flags (offset 34h). The spec text for bit8 says
 *  "bit[8] and bit[9]", which contradicts bit9 (Sub-channel) and the
 *  Component Identifier description at 4Ah; this follows 4Ah. */
namespace sparing_validity {
inline constexpr uint16_t Channel         = 1u << 0;
inline constexpr uint16_t Rank            = 1u << 1;
inline constexpr uint16_t NibbleMask      = 1u << 2;
inline constexpr uint16_t BankGroup       = 1u << 3;
inline constexpr uint16_t Bank            = 1u << 4;
inline constexpr uint16_t Row             = 1u << 5;
inline constexpr uint16_t Column          = 1u << 6;
inline constexpr uint16_t ComponentId     = 1u << 7;
inline constexpr uint16_t ComponentIdPldm = 1u << 8; // with bit7: Table 8-44
inline constexpr uint16_t SubChannel      = 1u << 9;
} // namespace sparing_validity

/** Memory Sparing Result (offset 33h). */
enum class SparingResult : uint8_t {
    Success            = 0x00,
    ResourcesExhausted = 0x01,
    GeneralFailure     = 0xFF,
};

/** Dynamic Capacity Extent (CXL r3.1 Table 8-51; record offset 38h, 28h bytes). */
struct DcExtent {
    uint64_t startDpa;             // +00h, bits[5:0] reserved and cleared here
    uint64_t length;               // +08h, bytes
    std::array<uint8_t, 16> tag;   // +10h, opaque; may be all zero
    uint16_t sharedExtentSeq;      // +20h, 0 for non-shareable regions
};

/** Dynamic Capacity Event Type (CXL r3.1 Table 8-50, offset 30h). */
enum class DcEventType : uint8_t {
    AddCapacity                = 0x00,
    ReleaseCapacity            = 0x01,
    ForcedCapacityRelease      = 0x02,
    RegionConfigurationUpdated = 0x03,
    AddCapacityResponse        = 0x04,
    CapacityReleased           = 0x05,
};

/** Dynamic Capacity Event Record body (CXL r3.1 Table 8-50, record offset 30h).
 *  The spec requires these records to be Informational and to be logged in
 *  the Dynamic Capacity Event Log. */
struct DynamicCapacityEvent {
    uint8_t  eventType;            // 30h, raw; see dc_event_type()
    uint8_t  validity;             // 31h, bit0: the two "available" counts are valid
    uint16_t hostId;               // 32h, only for AddCapacityResponse / CapacityReleased
    uint8_t  updatedRegionIndex;   // 34h, only for RegionConfigurationUpdated
    uint8_t  flags;                // 35h, bit0 More: the next record continues this event
    DcExtent extent;               // 38h
    uint32_t availableExtents;     // 78h
    uint32_t availableTags;        // 7Ch
};

/** DynamicCapacityEvent::validity bit: availableExtents and availableTags
 *  are valid. */
inline constexpr uint8_t dcValidityAvailableCounts = 1u << 0;
/** DynamicCapacityEvent::flags bit: the next record continues this event. */
inline constexpr uint8_t dcFlagMore                = 1u << 0;

/** Validity Flags bits for the Component ID and Sub-channel fields. */
namespace media_validity {
inline constexpr uint16_t GmComponentId       = 1u << 3;
inline constexpr uint16_t GmComponentIdPldm   = 1u << 4;
inline constexpr uint16_t DramComponentId     = 1u << 8;
inline constexpr uint16_t DramComponentIdPldm = 1u << 9;
inline constexpr uint16_t DramSubChannel      = 1u << 10;
} // namespace media_validity

/** Physical Address helpers (General Media / DRAM offset 30h): the DPA is
 *  bits [63:6]; bit 0 is Volatile and bit 1 is Not Repairable. */
inline constexpr uint64_t dpa_of(uint64_t pa) { return pa & ~uint64_t{0x3F}; }
inline constexpr bool pa_volatile(uint64_t pa) { return pa & 0x1; }
inline constexpr bool pa_not_repairable(uint64_t pa) { return pa & 0x2; }

/** @brief The 24-bit Event Record Flags as one value.
 *  @param[in] rec Event record.
 *  @return Flags bits [23:0], see event_flags.
 */
uint32_t event_flags_value(const EventRecord& rec);

/** @brief Severity of a record, Event Record Flags bits [1:0].
 *  @param[in] rec Event record.
 *  @return The severity.
 */
Severity event_severity(const EventRecord& rec);

/** @brief Record type, from the Event Record Identifier UUID.
 *  @param[in] rec Event record.
 *  @return The record type; VendorSpecific for a UUID not known here.
 */
RecordType event_record_type(const EventRecord& rec);

/** @brief Meaning of a General Media Memory Event Type (Table 8-45).
 *  @param[in] wire Raw Memory Event Type byte (offset 39h).
 *  @return The event type, or nullopt for a reserved encoding.
 */
std::optional<MemoryEventType> gm_memory_event_type(uint8_t wire);

/** @brief Meaning of a DRAM Memory Event Type (Table 8-46). DRAM encodes
 *         the types differently from General Media.
 *  @param[in] wire Raw Memory Event Type byte (offset 39h).
 *  @return The event type, or nullopt for a reserved encoding.
 */
std::optional<MemoryEventType> dram_memory_event_type(uint8_t wire);

/** @brief Meaning of a Memory Event Sub-Type, given the Memory Event Type.
 *  @param[in] type Decoded Memory Event Type.
 *  @param[in] raw Raw Memory Event Sub-Type byte.
 *  @return The sub-type, or nullopt for an encoding the spec reserves for
 *          that event type.
 */
std::optional<MemoryEventSubType> memory_event_sub_type(
    std::optional<MemoryEventType> type, uint8_t raw);

/** @brief Decode the body of a General Media Event Record (Table 8-45).
 *  @param[in] rec Event record.
 *  @return The body, or nullopt if rec is not a General Media record.
 */
std::optional<GeneralMediaEvent> decode_general_media_event(const EventRecord& rec);

/** @brief Decode the body of a DRAM Event Record (Table 8-46).
 *  @param[in] rec Event record.
 *  @return The body, or nullopt if rec is not a DRAM record.
 */
std::optional<DramEvent> decode_dram_event(const EventRecord& rec);

/** @brief Decode the body of a Memory Module Event Record (Table 8-47).
 *  @param[in] rec Event record.
 *  @return The body, or nullopt if rec is not a Memory Module record.
 */
std::optional<MemoryModuleEvent> decode_memory_module_event(const EventRecord& rec);

/** @brief Decode the body of a Memory Sparing Event Record (Table 8-48).
 *  @param[in] rec Event record.
 *  @return The body, or nullopt if rec is not a Memory Sparing record.
 */
std::optional<MemorySparingEvent> decode_memory_sparing_event(const EventRecord& rec);

/** @brief Decode the body of a Dynamic Capacity Event Record (Table 8-50).
 *  @param[in] rec Event record.
 *  @return The body, or nullopt if rec is not a Dynamic Capacity record.
 */
std::optional<DynamicCapacityEvent> decode_dynamic_capacity_event(const EventRecord& rec);

/** @brief Meaning of a Memory Sparing Result.
 *  @param[in] raw Raw Memory Sparing Result byte (offset 33h).
 *  @return The result, or nullopt for a reserved encoding.
 */
std::optional<SparingResult> sparing_result(uint8_t raw);

/** @brief Meaning of a Device Event Sub-Type, given the Device Event Type.
 *  @param[in] deviceEventType Raw Device Event Type byte (offset 30h).
 *  @param[in] raw Raw Device Event Sub-Type byte (offset 55h).
 *  @return The sub-type, or nullopt for an encoding the spec reserves for
 *          that event type.
 */
std::optional<DeviceEventSubType> device_event_sub_type(uint8_t deviceEventType,
                                                        uint8_t raw);

/** @brief Meaning of a Dynamic Capacity Event Type (Table 8-50).
 *  @param[in] raw Raw Dynamic Capacity Event Type byte (offset 30h).
 *  @return The event type, or nullopt for a reserved encoding.
 */
std::optional<DcEventType> dc_event_type(uint8_t raw);

// ---- Text helpers ----
// Names follow the spec. ccitool prints them and ccid logs them. A value
// with no name is shown as "Unknown(<value>)", the value in decimal.

std::string severity_to_str(Severity s);

std::string record_type_to_str(RecordType t);

std::string event_log_to_str(EventLog l);

/// raw is shown when type is nullopt.
std::string memory_event_type_to_str(std::optional<MemoryEventType> type, uint8_t raw);

/// raw is shown when sub is nullopt.
std::string memory_event_sub_type_to_str(std::optional<MemoryEventSubType> sub,
                                         uint8_t raw);

/// General Media / DRAM offset 3Ah.
std::string transaction_type_to_str(uint8_t v);

std::string sparing_result_to_str(uint8_t raw);

std::string dc_event_type_to_str(uint8_t raw);

/// Set sparing_flags joined with '|'; "" if none.
std::string sparing_flags_to_str(uint8_t flags);

/// Memory Module offset 30h.
std::string device_event_type_to_str(uint8_t v);

std::string device_event_sub_type_to_str(uint8_t deviceEventType, uint8_t raw);

/// Event Record Flags (from event_flags_value()) joined with '|'; "" if none.
std::string event_flags_to_str(uint32_t flags);

/// Lower-case 8-4-4-4-12 text of a UUID in wire order.
std::string uuid_to_str(const std::array<uint8_t, 16>& uuid);

/// ns since the epoch as UTC, e.g. "2026-10-12T08:15:30.123456789Z".
std::string timestamp_ns_to_str(uint64_t ns);

/// Lower-case hex, no separator.
std::string bytes_to_hex(std::span<const uint8_t> bytes);

/// The whole 128-byte record as hex, logged so an undecodable record can
/// still be analysed.
std::string event_record_raw_hex(const EventRecord& rec);

} // namespace cxl
