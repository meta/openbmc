// SPDX-License-Identifier: Apache-2.0
// EventRecordHandler hierarchy and dispatch.
// The class tree is drawn in record_handler.hpp.

#include "record_handler.hpp"

#include <array>
#include <format>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace cxl {

// ---- EventRecordHandler helpers ----

void EventRecordHandler::add(DecodedRecord& out, std::string key,
                             std::string label, std::string value,
                             FieldKind kind, uint8_t code)
{
    out.fields.push_back(
        {std::move(key), std::move(label), std::move(value), kind, code});
}

void EventRecordHandler::summarized(
    DecodedRecord& out, std::initializer_list<std::string_view> keys)
{
    for (auto& f : out.fields)
        for (const auto key : keys)
            if (f.key == key)
                f.inSummary = true;
}

void EventRecordHandler::addComponentId(DecodedRecord& out,
                                        const std::array<uint8_t, 16>& id,
                                        bool pldm)
{
    add(out, "COMPONENT_ID", "Component ID", bytes_to_hex(id));
    add(out, "COMPONENT_ID_FORMAT", "Component ID format",
        pldm ? "PLDM" : "DeviceSpecific");
}

namespace {

/** "0x" + `digits` upper-case hex digits, zero padded. */
std::string hex(uint64_t v, int digits)
{
    return std::format("0x{:0{}X}", v, digits);
}

/** "true" / "false". */
std::string flag(bool b)
{
    return std::format("{}", b);
}

void add_plain(DecodedRecord& out, std::string key, std::string label,
               std::string value)
{
    out.fields.push_back({std::move(key), std::move(label), std::move(value)});
}

/** The valid parts of a memory location, joined into one LOCATION field,
 *  e.g. "Channel 0, Rank 0, Bank Group 0, Bank 1, Row 2054, Column 1632".
 *  Numbers are decimal, as in Linux's cxl_dram / cxl_general_media traces. */
class Location {
  public:
    void add(bool valid, std::string_view name, uint64_t value)
    {
        if (valid)
            parts.push_back(std::format("{} {}", name, value));
    }
    void addHex(bool valid, std::string_view name, uint64_t value, int digits)
    {
        if (valid)
            parts.push_back(std::format("{} {}", name, hex(value, digits)));
    }
    void emit(DecodedRecord& out) const
    {
        if (parts.empty())
            return;
        std::string s = parts.front();
        for (std::size_t i = 1; i < parts.size(); ++i)
            s += ", " + parts[i];
        add_plain(out, "LOCATION", "Location", std::move(s));
    }

  private:
    std::vector<std::string> parts;
};

// Location fields DRAM and Memory Sparing records share (Sparing reports
// "the spared address as reported in the DRAM event"). Each record has its
// own validity bit for each field, so the caller passes the tests.
struct DramLocation {
    bool hasChannel, hasRank, hasSubChannel;
    bool hasNibbleMask, hasBankGroup, hasBank, hasRow, hasColumn;
    uint8_t  channel, rank, subChannel;
    uint32_t nibbleMask;
    uint8_t  bankGroup, bank;
    uint32_t row;
    uint16_t column;
};

void add_dram_location(DecodedRecord& out, const DramLocation& l)
{
    Location loc;
    loc.add(l.hasChannel, "Channel", l.channel);
    loc.add(l.hasSubChannel, "Sub-channel", l.subChannel);
    loc.add(l.hasRank, "Rank", l.rank);
    loc.add(l.hasBankGroup, "Bank Group", l.bankGroup);
    loc.add(l.hasBank, "Bank", l.bank);
    loc.add(l.hasRow, "Row", l.row);
    loc.add(l.hasColumn, "Column", l.column);
    loc.emit(out);
    // Which DRAM devices (nibbles) were in error: a mask, not a location.
    if (l.hasNibbleMask)
        add_plain(out, "NIBBLE_MASK", "Nibble mask", hex(l.nibbleMask, 6));
}

/** The set bits of the 256-bit Correction Mask (4 x 64-bit fields; field n
 *  holds bits n*64 .. n*64+63), e.g. "bits 0, 65"; "none" when all clear. */
std::string correction_mask_to_str(const std::array<uint64_t, 4>& mask)
{
    std::string bits;
    for (std::size_t n = 0; n < mask.size(); ++n)
        for (unsigned b = 0; b < 64; ++b)
            if (mask[n] >> b & 1)
                bits += (bits.empty() ? "" : ", ") + std::to_string(n * 64 + b);
    if (bits.empty())
        return "none";
    return (bits.find(',') == std::string::npos ? "bit " : "bits ") + bits;
}

// =========================================================================
// MediaEventHandler: shared by General Media (Table 8-45) and DRAM (8-46).
//
// Both records share the layout of 30h..3Eh (Physical Address, Memory Event
// Descriptor, Memory Event Type, Transaction Type, Validity Flags, Channel,
// Rank) and the r3.1 threshold / sub-type fields, which sit at 52h..56h in
// General Media and at 7Ah..7Eh in DRAM. A subclass decodes its record and
// passes the shared values in a Media; it adds only its own fields.
// =========================================================================

class MediaEventHandler : public EventRecordHandler {
  protected:
    struct Media {
        uint64_t physicalAddress;
        uint8_t  descriptor;
        std::optional<MemoryEventType> memoryEventType; // already per-record decoded
        uint8_t  rawEventType;
        uint8_t  transactionType;
        uint16_t validity;           // bit0 channel, bit1 rank in both records
        uint8_t  channel;
        uint8_t  rank;
        uint8_t  advThresholdFlags;
        uint32_t correctedErrorCount;
        uint8_t  subType;
    };

    /** "General Media Event: Media ECC Error (uncorrectable), Host Read, DPA 0x..." */
    void setSummary(const Media& m, DecodedRecord& out) const
    {
        out.summary =
            record_type_to_str(type()) + ": " +
            memory_event_type_to_str(m.memoryEventType, m.rawEventType) +
            ((m.descriptor & media_descriptor::Uncorrectable) ? " (uncorrectable)"
                                                              : " (corrected)") +
            ", " + transaction_type_to_str(m.transactionType) + ", DPA " +
            hex(dpa_of(m.physicalAddress), 16);
    }

    /** Physical Address .. Transaction Type (record offsets 30h..3Ah).
     *  Channel and Rank go into each record's LOCATION field. */
    static void describeMedia(const Media& m, DecodedRecord& out)
    {
        // Physical Address bit0 Volatile, bit1 DPA not repairable.
        const uint64_t pa = m.physicalAddress;
        add(out, "DPA", "DPA",
            hex(dpa_of(pa), 16) + " (" +
                (pa_volatile(pa) ? "volatile" : "persistent") + ", " +
                (pa_not_repairable(pa) ? "not repairable" : "repairable") +
                ")");
        add(out, "UNCORRECTABLE", "Uncorrectable",
            flag(m.descriptor & media_descriptor::Uncorrectable));
        // Rarely set: listed only when they are.
        if (m.descriptor & media_descriptor::Threshold)
            add(out, "THRESHOLD_EVENT", "Threshold event", flag(true));
        if (m.descriptor & media_descriptor::PoisonListOverflow)
            add(out, "POISON_LIST_OVERFLOW", "Poison list overflow", flag(true));

        const auto eventType =
            memory_event_type_to_str(m.memoryEventType, m.rawEventType);
        if (m.memoryEventType)
            add(out, "MEMORY_EVENT_TYPE", "Event type", eventType,
                FieldKind::MemoryEventType,
                static_cast<uint8_t>(*m.memoryEventType));
        else
            add(out, "MEMORY_EVENT_TYPE", "Event type", eventType);

        const auto transType = transaction_type_to_str(m.transactionType);
        if (transType.starts_with("Unknown("))
            add(out, "TRANSACTION_TYPE", "Transaction", transType);
        else
            add(out, "TRANSACTION_TYPE", "Transaction", transType,
                FieldKind::TransactionType, m.transactionType);

        // setSummary() names all three; DPA stays (it adds the PA flags).
        summarized(out, {"UNCORRECTABLE", "MEMORY_EVENT_TYPE",
                         "TRANSACTION_TYPE"});
    }

    // Validity Flags bit0 Channel, bit1 Rank: the same in both records.
    static bool hasChannel(const Media& m) { return m.validity & 0x1; }
    static bool hasRank(const Media& m) { return m.validity & 0x2; }

    /** r3.1 threshold fields and Memory Event Sub-Type. */
    static void describeMediaR31(const Media& m, DecodedRecord& out)
    {
        // Only meaningful for threshold events (the spec also requires the
        // Advanced Programmable Threshold Feature to be enabled).
        if (m.descriptor & media_descriptor::Threshold)
        {
            add(out, "ADV_THRESHOLD_FLAGS", "Threshold flags",
                hex(m.advThresholdFlags, 2));
            add(out, "CORRECTED_ERROR_COUNT", "Corrected error count",
                std::to_string(m.correctedErrorCount));
        }
        if (m.memoryEventType == MemoryEventType::DataPathError || m.subType)
        {
            const auto sub = memory_event_sub_type(m.memoryEventType, m.subType);
            const auto text = memory_event_sub_type_to_str(sub, m.subType);
            if (sub)
                add(out, "MEMORY_EVENT_SUB_TYPE", "Sub-type", text,
                    FieldKind::MemoryEventSubType, static_cast<uint8_t>(*sub));
            else
                add(out, "MEMORY_EVENT_SUB_TYPE", "Sub-type", text);
        }
    }
};

// ---- GeneralMediaHandler: CXL r3.1 Table 8-45 ----

class GeneralMediaHandler final : public MediaEventHandler {
  public:
    RecordType type() const override { return RecordType::GeneralMedia; }

    void describe(const EventRecord& rec, DecodedRecord& out) const override
    {
        const auto gm = decode_general_media_event(rec);
        if (!gm)
            return;
        const Media m{gm->physicalAddress, gm->descriptor, gm->memoryEventType,
                      gm->eventType,       gm->transactionType, gm->validity,
                      gm->channel,         gm->rank, gm->advThresholdFlags,
                      gm->correctedErrorCount, gm->subType};

        setSummary(m, out);
        describeMedia(m, out);
        // General Media only: Device (3Fh) and Component Identifier (42h).
        Location loc;
        loc.add(hasChannel(m), "Channel", m.channel);
        loc.add(hasRank(m), "Rank", m.rank);
        loc.addHex(gm->validity & 0x4, "Device", gm->device, 6);
        loc.emit(out);
        if (gm->validity & media_validity::GmComponentId)
            addComponentId(out, gm->componentId,
                           gm->validity & media_validity::GmComponentIdPldm);
        describeMediaR31(m, out);
    }
};

// ---- DramHandler: CXL r3.1 Table 8-46 ----

class DramHandler final : public MediaEventHandler {
  public:
    RecordType type() const override { return RecordType::DRAM; }

    void describe(const EventRecord& rec, DecodedRecord& out) const override
    {
        const auto dram = decode_dram_event(rec);
        if (!dram)
            return;
        const Media m{dram->physicalAddress, dram->descriptor,
                      dram->memoryEventType, dram->eventType,
                      dram->transactionType, dram->validity, dram->channel,
                      dram->rank, dram->advThresholdFlags,
                      dram->correctedErrorCount, dram->subType};
        const auto v = dram->validity;

        setSummary(m, out);
        describeMedia(m, out);
        // DRAM only: location (3Fh..48h), Correction Mask (49h),
        // Component Identifier (69h) and Sub-channel (79h).
        add_dram_location(
            out, {hasChannel(m), hasRank(m),
                  static_cast<bool>(v & media_validity::DramSubChannel),
                  static_cast<bool>(v & 0x04), static_cast<bool>(v & 0x08),
                  static_cast<bool>(v & 0x10), static_cast<bool>(v & 0x20),
                  static_cast<bool>(v & 0x40), m.channel, m.rank,
                  dram->subChannel, dram->nibbleMask, dram->bankGroup,
                  dram->bank, dram->row, dram->column});
        if (v & 0x80)
            add(out, "CORRECTION_MASK", "Correction mask",
                correction_mask_to_str(dram->correctionMask));
        if (v & media_validity::DramComponentId)
            addComponentId(out, dram->componentId,
                           v & media_validity::DramComponentIdPldm);
        describeMediaR31(m, out);
    }
};

// ---- MemoryModuleHandler: CXL r3.1 Table 8-47 ----

class MemoryModuleHandler final : public EventRecordHandler {
  public:
    RecordType type() const override { return RecordType::MemoryModule; }

    void describe(const EventRecord& rec, DecodedRecord& out) const override
    {
        const auto mm = decode_memory_module_event(rec);
        if (!mm)
            return;
        const auto eventType = device_event_type_to_str(mm->deviceEventType);

        out.summary = record_type_to_str(type()) + ": " + eventType +
                      ", health " + health_status_to_str(mm->health.healthStatus) +
                      ", media " + media_status_to_str(mm->health.mediaStatus);

        if (eventType.starts_with("Unknown("))
            add(out, "DEVICE_EVENT_TYPE", "Device event type", eventType);
        else
            add(out, "DEVICE_EVENT_TYPE", "Device event type", eventType,
                FieldKind::DeviceEventType, mm->deviceEventType);

        if (mm->deviceEventType == deviceEventMemoryMediaFruError || mm->subType)
        {
            const auto sub =
                device_event_sub_type(mm->deviceEventType, mm->subType);
            const auto text =
                device_event_sub_type_to_str(mm->deviceEventType, mm->subType);
            if (sub)
                add(out, "DEVICE_EVENT_SUB_TYPE", "Sub-type", text,
                    FieldKind::DeviceEventSubType, static_cast<uint8_t>(*sub));
            else
                add(out, "DEVICE_EVENT_SUB_TYPE", "Sub-type", text);
        }
        if (mm->validity & mm_validity::ComponentId)
            addComponentId(out, mm->componentId,
                           mm->validity & mm_validity::ComponentIdPldm);

        // 31h: device health at the time of the event.
        for (auto& f : describe_health_info(mm->health))
            out.fields.push_back(std::move(f));
        summarized(out, {"DEVICE_EVENT_TYPE", "HEALTH_STATUS", "MEDIA_STATUS"});
    }
};

// ---- MemorySparingHandler: CXL r3.1 Table 8-48 ----

class MemorySparingHandler final : public EventRecordHandler {
  public:
    RecordType type() const override { return RecordType::MemorySparing; }

    void describe(const EventRecord& rec, DecodedRecord& out) const override
    {
        namespace sv = sparing_validity;
        const auto sp = decode_memory_sparing_event(rec);
        if (!sp)
            return;
        const auto result = sparing_result(sp->result);
        const auto resultText = sparing_result_to_str(sp->result);
        const auto flags = sparing_flags_to_str(sp->flags);

        out.summary = record_type_to_str(type()) + ": result " + resultText +
                      (flags.empty() ? "" : " (" + flags + ")");

        // Not MAINTENANCE_OP_CLASS: that key is the common header's (20h).
        add(out, "SPARING_MAINTENANCE_OP_CLASS", "Sparing op class",
            hex(sp->maintOpClass, 2));
        add(out, "SPARING_MAINTENANCE_OP_SUBCLASS", "Sparing op subclass",
            hex(sp->maintOpSubclass, 2));
        if (result)
            add(out, "SPARING_RESULT", "Result", resultText,
                FieldKind::SparingResult, static_cast<uint8_t>(*result));
        else
            add(out, "SPARING_RESULT", "Result", resultText);
        add(out, "SPARING_FLAGS", "Sparing flags", flags);
        // Only valid when Result is Success; 3 means "3 or more".
        if (result == SparingResult::Success)
            add(out, "SPARE_RESOURCES_AVAILABLE", "Spare resources left",
                sp->spareResourceAvailable >= 3
                    ? std::string("3 or more")
                    : std::to_string(sp->spareResourceAvailable));

        const auto v = sp->validity;
        add_dram_location(out,
                          {static_cast<bool>(v & sv::Channel),
                           static_cast<bool>(v & sv::Rank),
                           static_cast<bool>(v & sv::SubChannel),
                           static_cast<bool>(v & sv::NibbleMask),
                           static_cast<bool>(v & sv::BankGroup),
                           static_cast<bool>(v & sv::Bank),
                           static_cast<bool>(v & sv::Row),
                           static_cast<bool>(v & sv::Column), sp->channel,
                           sp->rank, sp->subChannel, sp->nibbleMask,
                           sp->bankGroup, sp->bank, sp->row, sp->column});
        if (v & sv::ComponentId)
            addComponentId(out, sp->componentId, v & sv::ComponentIdPldm);
        summarized(out, {"SPARING_RESULT", "SPARING_FLAGS"});
    }
};

// ---- DynamicCapacityHandler: CXL r3.1 Tables 8-50 and 8-51 ----

class DynamicCapacityHandler final : public EventRecordHandler {
  public:
    RecordType type() const override { return RecordType::DynamicCapacity; }

    void describe(const EventRecord& rec, DecodedRecord& out) const override
    {
        const auto dc = decode_dynamic_capacity_event(rec);
        if (!dc)
            return;
        const auto t = dc_event_type(dc->eventType);
        const auto typeText = dc_event_type_to_str(dc->eventType);

        out.summary = record_type_to_str(type()) + ": " + typeText + ", DPA " +
                      hex(dc->extent.startDpa, 16) + ", length " +
                      hex(dc->extent.length, 16);

        if (t)
            add(out, "DC_EVENT_TYPE", "DCD event type", typeText,
                FieldKind::DcEventType, static_cast<uint8_t>(*t));
        else
            add(out, "DC_EVENT_TYPE", "DCD event type", typeText);
        add(out, "DC_MORE", "More records follow", flag(dc->flags & dcFlagMore));
        add(out, "EXTENT_START_DPA", "Extent DPA", hex(dc->extent.startDpa, 16));
        add(out, "EXTENT_LENGTH", "Extent length", hex(dc->extent.length, 16));
        add(out, "EXTENT_TAG", "Extent tag", bytes_to_hex(dc->extent.tag));
        add(out, "EXTENT_SHARED_SEQ", "Extent shared seq",
            std::to_string(dc->extent.sharedExtentSeq));
        if (t == DcEventType::RegionConfigurationUpdated)
            add(out, "UPDATED_REGION_INDEX", "Updated region index",
                std::to_string(dc->updatedRegionIndex));
        if (t == DcEventType::AddCapacityResponse ||
            t == DcEventType::CapacityReleased)
            add(out, "HOST_ID", "Host ID", hex(dc->hostId, 4));
        if (dc->validity & dcValidityAvailableCounts)
        {
            add(out, "AVAILABLE_EXTENTS", "Available extents",
                std::to_string(dc->availableExtents));
            add(out, "AVAILABLE_TAGS", "Available tags",
                std::to_string(dc->availableTags));
        }
        summarized(out, {"DC_EVENT_TYPE", "EXTENT_START_DPA", "EXTENT_LENGTH"});
    }
};

// ---- registry: one stateless instance per record type ----

const GeneralMediaHandler    generalMediaHandler;
const DramHandler            dramHandler;
const MemoryModuleHandler    memoryModuleHandler;
const MemorySparingHandler   memorySparingHandler;
const DynamicCapacityHandler dynamicCapacityHandler;

const EventRecordHandler* const kHandlers[] = {
    &generalMediaHandler, &dramHandler, &memoryModuleHandler,
    &memorySparingHandler, &dynamicCapacityHandler,
};

const EventRecordHandler* find_handler(RecordType type)
{
    for (const auto* h : kHandlers)
        if (h->type() == type)
            return h;
    return nullptr;
}

// ---- common event record header (Table 8-43), the same for every record ----

void describe_header(const EventRecord& rec, DecodedRecord& out)
{
    const auto flags = event_flags_value(rec);
    add_plain(out, "UUID", "UUID", uuid_to_str(rec.uuid));
    if (const auto f = event_flags_to_str(flags); !f.empty())
        add_plain(out, "FLAGS", "Flags", f);
    if (rec.relatedHandle)
        add_plain(out, "RELATED_HANDLE", "Related handle",
                  hex(rec.relatedHandle, 4));
    if (rec.maintOpClass)
    {
        add_plain(out, "MAINTENANCE_OP_CLASS", "Maintenance op class",
                  hex(rec.maintOpClass, 2));
        if (flags & event_flags::SubclassValid)
            add_plain(out, "MAINTENANCE_OP_SUBCLASS", "Maintenance op subclass",
                      hex(rec.maintOpSubclass, 2));
    }
}

} // namespace

// ---- device health information (Table 8-133) ----

std::vector<DecodedField> describe_health_info(const HealthInfoResult& h)
{
    namespace as = additional_status;
    std::vector<DecodedField> f;
    const auto level = [&](const char* key, const char* label,
                           std::optional<HealthLevel> l) {
        if (l)
            f.push_back({key, label, health_level_to_str(l),
                         FieldKind::HealthLevel, static_cast<uint8_t>(*l)});
        else
            f.push_back({key, label, health_level_to_str(l)});
    };

    f.push_back({"HEALTH_STATUS", "Health status",
                 health_status_to_str(h.healthStatus)});
    if (h.mediaStatus <= mediaStatusMax)
        f.push_back({"MEDIA_STATUS", "Media status",
                     media_status_to_str(h.mediaStatus), FieldKind::MediaStatus,
                     h.mediaStatus});
    else
        f.push_back({"MEDIA_STATUS", "Media status",
                     media_status_to_str(h.mediaStatus)});
    level("LIFE_USED_STATUS", "Life used status",
          life_used_level(h.additionalStatus));
    level("TEMPERATURE_STATUS", "Temperature status",
          temperature_level(h.additionalStatus));
    if (h.lifeUsed != lifeUsedNotImplemented)
        f.push_back({"LIFE_USED", "Life used (%)", std::to_string(h.lifeUsed)});
    if (h.deviceTemperature != temperatureNotImplemented)
        f.push_back({"TEMPERATURE", "Temperature (C)",
                     std::to_string(h.deviceTemperature)});
    f.push_back({"DIRTY_SHUTDOWN_COUNT", "Dirty shutdowns",
                 std::to_string(h.dirtyShutdownCount)});
    f.push_back({"CORRECTED_VOLATILE_ERRORS", "Corrected volatile errors",
                 std::to_string(h.correctedVolatileErrors)});
    f.push_back({"CORRECTED_VOLATILE_ERROR_WARNING",
                 "Corrected volatile error warning",
                 flag(h.additionalStatus & as::CorrectedVolatileErrorWarning)});
    f.push_back({"CORRECTED_PERSISTENT_ERRORS", "Corrected persistent errors",
                 std::to_string(h.correctedPersistentErrors)});
    f.push_back({"CORRECTED_PERSISTENT_ERROR_WARNING",
                 "Corrected persistent error warning",
                 flag(h.additionalStatus & as::CorrectedPersistentErrorWarning)});
    return f;
}

// ---- entry point ----

DecodedRecord decode_event_record(const EventRecord& rec)
{
    DecodedRecord out{};
    out.type = event_record_type(rec);
    out.severity = event_severity(rec);
    out.handle = rec.handle;
    out.timestamp = rec.timestamp;

    describe_header(rec, out);

    if (const auto* h = find_handler(out.type))
    {
        h->describe(rec, out);
        out.bodyDecoded = true;
    }
    else
    {
        // No handler: the consumer falls back to the raw record.
        out.summary = record_type_to_str(out.type) + ": UUID " +
                      uuid_to_str(rec.uuid);
        out.bodyDecoded = false;
    }
    return out;
}

} // namespace cxl
