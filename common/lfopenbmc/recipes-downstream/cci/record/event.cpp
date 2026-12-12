// SPDX-License-Identifier: Apache-2.0
// Common Event Record and record body decode.

#include "event.hpp"

#include "msg_reader.hpp"

#include <endian.h>

#include <cinttypes>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <iterator>

namespace cxl {

namespace {

struct UuidEntry {
    RecordType type;
    std::array<uint8_t, 16> uuid;
};

// UUIDs in RFC 4122 byte order (the order they are written in the spec).
constexpr UuidEntry kUuids[] = {
    {RecordType::GeneralMedia,
     {0xfb, 0xcd, 0x0a, 0x77, 0xc2, 0x60, 0x41, 0x7f, 0x85, 0xa9, 0x08, 0x8b, 0x16, 0x21, 0xeb, 0xa6}},
    {RecordType::DRAM,
     {0x60, 0x1d, 0xcb, 0xb3, 0x9c, 0x06, 0x4e, 0xab, 0xb8, 0xaf, 0x4e, 0x9b, 0xfb, 0x5c, 0x96, 0x24}},
    {RecordType::MemoryModule,
     {0xfe, 0x92, 0x74, 0x75, 0xdd, 0x59, 0x43, 0x39, 0xa5, 0x86, 0x79, 0xba, 0xb1, 0x13, 0xb7, 0x74}},
    {RecordType::DynamicCapacity,
     {0xca, 0x95, 0xaf, 0xa7, 0xf1, 0x83, 0x40, 0x18, 0x8c, 0x2f, 0x95, 0x26, 0x8e, 0x10, 0x1a, 0x2a}},
    {RecordType::PhysicalSwitch,
     {0x77, 0xcf, 0x92, 0x71, 0x9c, 0x02, 0x47, 0x0b, 0x9f, 0xe4, 0xbc, 0x7b, 0x75, 0xf2, 0xda, 0x97}},
    {RecordType::VirtualSwitch,
     {0x40, 0xd2, 0x64, 0x25, 0x33, 0x96, 0x4c, 0x4d, 0xa5, 0xda, 0x3d, 0x47, 0x26, 0x3a, 0xf4, 0x25}},
    {RecordType::MLDPort,
     {0x8d, 0xc4, 0x43, 0x63, 0x0c, 0x96, 0x47, 0x10, 0xb7, 0xbf, 0x04, 0xbb, 0x99, 0x53, 0x4c, 0x3f}},
    {RecordType::MemorySparing,
     {0xe7, 0x1f, 0x3a, 0x40, 0x2d, 0x29, 0x40, 0x92, 0x8a, 0x39, 0x4d, 0x1c, 0x96, 0x6c, 0x7c, 0x65}},
};

std::string unknown(uint8_t v)
{
    return "Unknown(" + std::to_string(v) + ")";
}

} // namespace

uint32_t event_flags_value(const EventRecord& rec)
{
    return rec.flags[0] | (rec.flags[1] << 8) | (rec.flags[2] << 16);
}

Severity event_severity(const EventRecord& rec)
{
    return static_cast<Severity>(rec.flags[0] & 0x3);
}

RecordType event_record_type(const EventRecord& rec)
{
    for (const auto& e : kUuids)
        if (e.uuid == rec.uuid)
            return e.type;
    return RecordType::VendorSpecific;
}

std::optional<MemoryEventType> gm_memory_event_type(uint8_t wire)
{
    // CXL r3.1 Table 8-45: the enumerator values are the GM encoding.
    if (wire > static_cast<uint8_t>(MemoryEventType::CkidViolation))
        return std::nullopt;
    return static_cast<MemoryEventType>(wire);
}

std::optional<MemoryEventType> dram_memory_event_type(uint8_t wire)
{
    // CXL r3.1 Table 8-46: 01h..04h are ordered differently from GM.
    switch (wire) {
    case 0x00: return MemoryEventType::MediaEccError;
    case 0x01: return MemoryEventType::ScrubMediaEccError;
    case 0x02: return MemoryEventType::InvalidAddress;
    case 0x03: return MemoryEventType::DataPathError;
    case 0x04: return MemoryEventType::TeStateViolation;
    case 0x05: return MemoryEventType::AdvProgCmeCounterExpiration;
    case 0x06: return MemoryEventType::CkidViolation;
    default:   return std::nullopt;
    }
}

// The body decoders read EventRecord::data (record offsets 30h..7Fh) with a
// MsgReader based at 30h, so the offsets below are the record offsets as
// printed in the spec tables. The body is always 50h bytes, so these reads
// cannot run short; expectOffset() catches a field missed in the sequence.

namespace {

detail::MsgReader body_reader(const EventRecord& rec)
{
    return detail::MsgReader(rec.data, 0x30);
}

} // namespace

// CXL r3.1 Table 8-45
std::optional<GeneralMediaEvent> decode_general_media_event(const EventRecord& rec)
{
    if (event_record_type(rec) != RecordType::GeneralMedia)
        return std::nullopt;
    GeneralMediaEvent e{};
    auto buf = body_reader(rec);
    buf.extract<uint64_t>(e.physicalAddress);     // 30h Physical Address
    buf.extract<uint8_t>(e.descriptor);           // 38h Memory Event Descriptor
    buf.extract<uint8_t>(e.eventType);            // 39h Memory Event Type
    buf.extract<uint8_t>(e.transactionType);      // 3Ah Transaction Type
    buf.extract<uint16_t>(e.validity);            // 3Bh Validity Flags
    buf.extract<uint8_t>(e.channel);              // 3Dh Channel
    buf.extract<uint8_t>(e.rank);                 // 3Eh Rank
    buf.extract24(e.device);                      // 3Fh Device
    buf.extractBytes(e.componentId);              // 42h Component Identifier
    buf.expectOffset(0x52);
    buf.extract<uint8_t>(e.advThresholdFlags);    // 52h Adv. Threshold Event Flags
    buf.extract24(e.correctedErrorCount);         // 53h Corrected Mem Err Count
    buf.extract<uint8_t>(e.subType);              // 56h Memory Event Sub-Type
    if (!buf.complete())                          // 57h..7Fh reserved
        return std::nullopt;
    e.memoryEventType = gm_memory_event_type(e.eventType);
    return e;
}

// CXL r3.1 Table 8-46
std::optional<DramEvent> decode_dram_event(const EventRecord& rec)
{
    if (event_record_type(rec) != RecordType::DRAM)
        return std::nullopt;
    DramEvent e{};
    auto buf = body_reader(rec);
    buf.extract<uint64_t>(e.physicalAddress);     // 30h Physical Address
    buf.extract<uint8_t>(e.descriptor);           // 38h Memory Event Descriptor
    buf.extract<uint8_t>(e.eventType);            // 39h Memory Event Type
    buf.extract<uint8_t>(e.transactionType);      // 3Ah Transaction Type
    buf.extract<uint16_t>(e.validity);            // 3Bh Validity Flags
    buf.extract<uint8_t>(e.channel);              // 3Dh Channel
    buf.extract<uint8_t>(e.rank);                 // 3Eh Rank
    buf.extract24(e.nibbleMask);                  // 3Fh Nibble Mask
    buf.extract<uint8_t>(e.bankGroup);            // 42h Bank Group
    buf.extract<uint8_t>(e.bank);                 // 43h Bank
    buf.extract24(e.row);                         // 44h Row
    buf.extract<uint16_t>(e.column);              // 47h Column
    for (auto& mask : e.correctionMask)           // 49h Correction Mask 0..3
        buf.extract<uint64_t>(mask);
    buf.expectOffset(0x69);
    buf.extractBytes(e.componentId);              // 69h Component Identifier
    buf.extract<uint8_t>(e.subChannel);           // 79h Sub-channel
    buf.extract<uint8_t>(e.advThresholdFlags);    // 7Ah Adv. Threshold Event Flags
    buf.extract24(e.correctedErrorCount);         // 7Bh CVME Count at Event
    buf.extract<uint8_t>(e.subType);              // 7Eh Memory Event Sub-Type
    if (!buf.complete())                          // 7Fh reserved
        return std::nullopt;
    e.memoryEventType = dram_memory_event_type(e.eventType);
    return e;
}

// CXL r3.1 Table 8-47
std::optional<MemoryModuleEvent> decode_memory_module_event(const EventRecord& rec)
{
    if (event_record_type(rec) != RecordType::MemoryModule)
        return std::nullopt;
    MemoryModuleEvent e{};
    auto buf = body_reader(rec);
    buf.extract<uint8_t>(e.deviceEventType);      // 30h Device Event Type
    // 31h Device Health Information: the Get Health Info output (Table
    // 8-133), so reuse that decoder.
    if (!decode_get_health_info_rsp(buf.bytes(0x12), e.health))
        return std::nullopt;
    buf.expectOffset(0x43);
    buf.extract<uint16_t>(e.validity);            // 43h Validity Flags
    buf.extractBytes(e.componentId);              // 45h Component Identifier
    buf.extract<uint8_t>(e.subType);              // 55h Device Event Sub-Type
    if (!buf.complete())                          // 56h..7Fh reserved
        return std::nullopt;
    return e;
}

// CXL r3.1 Table 8-48
std::optional<MemorySparingEvent> decode_memory_sparing_event(const EventRecord& rec)
{
    if (event_record_type(rec) != RecordType::MemorySparing)
        return std::nullopt;
    MemorySparingEvent e{};
    auto buf = body_reader(rec);
    buf.extract<uint8_t>(e.maintOpClass);         // 30h Maintenance Operation Class
    buf.extract<uint8_t>(e.maintOpSubclass);      // 31h Maintenance Operation Subclass
    buf.extract<uint8_t>(e.flags);                // 32h Flags
    buf.extract<uint8_t>(e.result);               // 33h Result
    buf.extract<uint16_t>(e.validity);            // 34h Validity Flags
    buf.skip(6);                                  // 36h reserved
    buf.extract<uint16_t>(e.spareResourceAvailable); // 3Ch Spare Resource Available
    buf.extract<uint8_t>(e.channel);              // 3Eh Channel
    buf.extract<uint8_t>(e.rank);                 // 3Fh Rank
    buf.extract24(e.nibbleMask);                  // 40h Nibble Mask
    buf.extract<uint8_t>(e.bankGroup);            // 43h Bank Group
    buf.extract<uint8_t>(e.bank);                 // 44h Bank
    buf.extract24(e.row);                         // 45h Row
    buf.extract<uint16_t>(e.column);              // 48h Column
    buf.expectOffset(0x4A);
    buf.extractBytes(e.componentId);              // 4Ah Component Identifier
    buf.extract<uint8_t>(e.subChannel);           // 5Ah Sub-Channel
    if (!buf.complete())                          // 5Bh..7Fh reserved
        return std::nullopt;
    return e;
}

// CXL r3.1 Tables 8-50 and 8-51
std::optional<DynamicCapacityEvent> decode_dynamic_capacity_event(const EventRecord& rec)
{
    if (event_record_type(rec) != RecordType::DynamicCapacity)
        return std::nullopt;
    DynamicCapacityEvent e{};
    auto buf = body_reader(rec);
    buf.extract<uint8_t>(e.eventType);            // 30h Dynamic Capacity Event Type
    buf.extract<uint8_t>(e.validity);             // 31h Validity Flags
    buf.extract<uint16_t>(e.hostId);              // 32h Host ID
    buf.extract<uint8_t>(e.updatedRegionIndex);   // 34h Updated Region Index
    buf.extract<uint8_t>(e.flags);                // 35h Flags
    buf.skip(2);                                  // 36h reserved
    buf.expectOffset(0x38);
    // 38h Dynamic Capacity Extent (Table 8-51)
    buf.extract<uint64_t>(e.extent.startDpa);     // +00h Starting DPA
    buf.extract<uint64_t>(e.extent.length);       // +08h Length
    buf.extractBytes(e.extent.tag);               // +10h Tag
    buf.extract<uint16_t>(e.extent.sharedExtentSeq); // +20h Shared Extent Sequence
    buf.skip(6);                                  // +22h reserved
    buf.skip(0x18);                               // 60h reserved
    buf.expectOffset(0x78);
    buf.extract<uint32_t>(e.availableExtents);    // 78h Number of Available Extents
    buf.extract<uint32_t>(e.availableTags);       // 7Ch Number of Available Tags
    if (!buf.complete())
        return std::nullopt;
    e.extent.startDpa = dpa_of(e.extent.startDpa); // bits[5:0] reserved
    return e;
}

std::optional<DeviceEventSubType> device_event_sub_type(uint8_t deviceEventType,
                                                        uint8_t raw)
{
    if (raw == 0x00)
        return DeviceEventSubType::NotReported;
    if (deviceEventType == deviceEventMemoryMediaFruError &&
        raw <= static_cast<uint8_t>(DeviceEventSubType::UnsupportedMemoryMediaFru))
        return static_cast<DeviceEventSubType>(raw);
    return std::nullopt;
}

std::optional<SparingResult> sparing_result(uint8_t raw)
{
    switch (raw) {
    case 0x00: return SparingResult::Success;
    case 0x01: return SparingResult::ResourcesExhausted;
    case 0xFF: return SparingResult::GeneralFailure;
    default:   return std::nullopt;
    }
}

std::optional<DcEventType> dc_event_type(uint8_t raw)
{
    if (raw > static_cast<uint8_t>(DcEventType::CapacityReleased))
        return std::nullopt;
    return static_cast<DcEventType>(raw);
}

std::optional<HealthLevel> life_used_level(uint8_t additionalStatus)
{
    const uint8_t v = additionalStatus & 0x3;
    if (v == 0x3)
        return std::nullopt;
    return static_cast<HealthLevel>(v);
}

std::optional<HealthLevel> temperature_level(uint8_t additionalStatus)
{
    const uint8_t v = (additionalStatus >> 2) & 0x3;
    if (v == 0x3)
        return std::nullopt;
    return static_cast<HealthLevel>(v);
}

std::string health_status_to_str(uint8_t healthStatus)
{
    struct Bit { uint8_t mask; const char* name; };
    static constexpr Bit bits[] = {
        {health_status::MaintenanceNeeded,         "MaintenanceNeeded"},
        {health_status::PerformanceDegraded,       "PerformanceDegraded"},
        {health_status::HardwareReplacementNeeded, "HardwareReplacementNeeded"},
        {health_status::MemoryCapacityDegraded,    "MemoryCapacityDegraded"},
    };
    std::string s;
    for (const auto& b : bits) {
        if (!(healthStatus & b.mask))
            continue;
        if (!s.empty())
            s += '|';
        s += b.name;
    }
    return s.empty() ? "Normal" : s;
}

std::string media_status_to_str(uint8_t mediaStatus)
{
    static const char* const n[] = {
        "Normal",
        "Not Ready",
        "Write Persistency Lost",
        "All Data Lost",
        "Write Persistency Loss in Event of Power Loss",
        "Write Persistency Loss in Event of Shutdown",
        "Write Persistency Loss Imminent",
        "All Data Loss in Event of Power Loss",
        "All Data Loss in Event of Shutdown",
        "All Data Loss Imminent"};
    static_assert(std::size(n) == mediaStatusMax + 1);
    return mediaStatus <= mediaStatusMax ? n[mediaStatus] : unknown(mediaStatus);
}

std::string health_level_to_str(std::optional<HealthLevel> level)
{
    if (!level)
        return "Reserved";
    switch (*level) {
    case HealthLevel::Normal:   return "Normal";
    case HealthLevel::Warning:  return "Warning";
    case HealthLevel::Critical: return "Critical";
    }
    return "Reserved";
}

std::string severity_to_str(Severity s)
{
    switch (s) {
    case Severity::Informational: return "Informational";
    case Severity::Warning:       return "Warning";
    case Severity::Failure:       return "Failure";
    case Severity::Fatal:         return "Fatal";
    }
    return unknown(static_cast<uint8_t>(s));
}

std::string record_type_to_str(RecordType t)
{
    switch (t) {
    case RecordType::GeneralMedia:    return "General Media Event";
    case RecordType::DRAM:            return "DRAM Event";
    case RecordType::MemoryModule:    return "Memory Module Event";
    case RecordType::DynamicCapacity: return "Dynamic Capacity Event";
    case RecordType::PhysicalSwitch:  return "Physical Switch Event";
    case RecordType::VirtualSwitch:   return "Virtual Switch Event";
    case RecordType::MLDPort:         return "MLD Port Event";
    case RecordType::MemorySparing:   return "Memory Sparing Event";
    case RecordType::VendorSpecific:  return "Vendor Specific Event";
    }
    return unknown(static_cast<uint8_t>(t));
}

std::string event_log_to_str(EventLog l)
{
    switch (l) {
    case EventLog::Informational: return "Informational";
    case EventLog::Warning:       return "Warning";
    case EventLog::Failure:       return "Failure";
    case EventLog::Fatal:         return "Fatal";
    case EventLog::DynCap:        return "Dynamic Capacity";
    }
    return unknown(static_cast<uint8_t>(l));
}

std::string memory_event_type_to_str(std::optional<MemoryEventType> type,
                                     uint8_t raw)
{
    if (!type)
        return unknown(raw);
    switch (*type) {
    case MemoryEventType::MediaEccError:      return "Media ECC Error";
    case MemoryEventType::InvalidAddress:     return "Invalid Address";
    case MemoryEventType::DataPathError:      return "Data Path Error";
    case MemoryEventType::TeStateViolation:   return "TE State Violation";
    case MemoryEventType::ScrubMediaEccError: return "Scrub Media ECC Error";
    case MemoryEventType::AdvProgCmeCounterExpiration:
        return "Advanced Programmable CME Counter Expiration";
    case MemoryEventType::CkidViolation:      return "CKID Violation";
    }
    return unknown(raw);
}

std::optional<MemoryEventSubType> memory_event_sub_type(
    std::optional<MemoryEventType> type, uint8_t raw)
{
    if (raw == 0x00)
        return MemoryEventSubType::NotReported;
    if (type == MemoryEventType::DataPathError &&
        raw <= static_cast<uint8_t>(MemoryEventSubType::MediaLinkCrcError))
        return static_cast<MemoryEventSubType>(raw);
    return std::nullopt;
}

std::string memory_event_sub_type_to_str(std::optional<MemoryEventSubType> sub,
                                         uint8_t raw)
{
    if (!sub)
        return unknown(raw);
    switch (*sub) {
    case MemoryEventSubType::NotReported:           return "Not Reported";
    case MemoryEventSubType::InternalDatapathError: return "Internal Datapath Error";
    case MemoryEventSubType::MediaLinkCommandTrainingError:
        return "Media Link Command Training Error";
    case MemoryEventSubType::MediaLinkControlTrainingError:
        return "Media Link Control Training Error";
    case MemoryEventSubType::MediaLinkDataTrainingError:
        return "Media Link Data Training Error";
    case MemoryEventSubType::MediaLinkCrcError:     return "Media Link CRC Error";
    }
    return unknown(raw);
}

std::string transaction_type_to_str(uint8_t v)
{
    static const char* const n[] = {
        "Unknown", "Host Read", "Host Write", "Host Scan Media",
        "Host Inject Poison", "Media Patrol Scrub", "Media Management",
        "Internal Media Error Check Scrub", "Media Initialization"};
    return v < std::size(n) ? n[v] : unknown(v);
}

std::string sparing_result_to_str(uint8_t raw)
{
    const auto r = sparing_result(raw);
    if (!r)
        return unknown(raw);
    switch (*r) {
    case SparingResult::Success:            return "Success";
    case SparingResult::ResourcesExhausted: return "Resources Exhausted";
    case SparingResult::GeneralFailure:     return "General Failure";
    }
    return unknown(raw);
}

std::string dc_event_type_to_str(uint8_t raw)
{
    static const char* const n[] = {
        "Add Capacity", "Release Capacity", "Forced Capacity Release",
        "Region Configuration Updated", "Add Capacity Response",
        "Capacity Released"};
    return dc_event_type(raw) ? n[raw] : unknown(raw);
}

std::string sparing_flags_to_str(uint8_t flags)
{
    std::string s;
    auto add = [&](const char* name) {
        if (!s.empty())
            s += '|';
        s += name;
    };
    if (flags & sparing_flags::QueryResources)
        add("QueryResources");
    if (flags & sparing_flags::HardSparing)
        add("HardSparing");
    if (flags & sparing_flags::DeviceInitiated)
        add("DeviceInitiated");
    return s;
}

std::string device_event_sub_type_to_str(uint8_t deviceEventType, uint8_t raw)
{
    static const char* const n[] = {
        "Not Reported", "Invalid Configuration Data",
        "Unsupported Configuration Data", "Unsupported Memory Media FRU"};
    return device_event_sub_type(deviceEventType, raw) ? n[raw] : unknown(raw);
}

std::string device_event_type_to_str(uint8_t v)
{
    static const char* const n[] = {
        "Health Status Change", "Media Status Change", "Life Used Change",
        "Temperature Change", "Data Path Error", "LSA Error",
        "Unrecoverable Internal Sideband Bus Error",
        "Memory Media FRU Error", "Power Management Fault"};
    return v < std::size(n) ? n[v] : unknown(v);
}

std::string event_flags_to_str(uint32_t flags)
{
    struct Bit { uint32_t mask; const char* name; };
    static constexpr Bit bits[] = {
        {event_flags::PermanentCondition,  "PermanentCondition"},
        {event_flags::MaintenanceNeeded,   "MaintenanceNeeded"},
        {event_flags::PerformanceDegraded, "PerformanceDegraded"},
        {event_flags::HardwareReplacement, "HardwareReplacementNeeded"},
    };
    std::string s;
    for (const auto& b : bits) {
        if (!(flags & b.mask))
            continue;
        if (!s.empty())
            s += '|';
        s += b.name;
    }
    return s;
}

std::string uuid_to_str(const std::array<uint8_t, 16>& u)
{
    char buf[37];
    std::snprintf(buf, sizeof(buf),
                  "%02x%02x%02x%02x-%02x%02x-%02x%02x-%02x%02x-%02x%02x%02x%02x%02x%02x",
                  u[0], u[1], u[2], u[3], u[4], u[5], u[6], u[7], u[8], u[9],
                  u[10], u[11], u[12], u[13], u[14], u[15]);
    return buf;
}

std::string timestamp_ns_to_str(uint64_t ns)
{
    const time_t sec = static_cast<time_t>(ns / 1000000000ULL);
    const unsigned frac = static_cast<unsigned>(ns % 1000000000ULL);
    struct tm tm;
    if (!gmtime_r(&sec, &tm))
        return "invalid";
    char buf[96]; // worst-case int widths, keeps -Wformat-truncation quiet
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02dT%02d:%02d:%02d.%09uZ",
                  tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour,
                  tm.tm_min, tm.tm_sec, frac);
    return buf;
}

std::string bytes_to_hex(std::span<const uint8_t> bytes)
{
    static constexpr char hex[] = "0123456789abcdef";
    std::string s;
    s.reserve(bytes.size() * 2);
    for (uint8_t b : bytes) {
        s += hex[b >> 4];
        s += hex[b & 0xF];
    }
    return s;
}

std::string event_record_raw_hex(const EventRecord& rec)
{
    return bytes_to_hex(rec.raw);
}

} // namespace cxl
