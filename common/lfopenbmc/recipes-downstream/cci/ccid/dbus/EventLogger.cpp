#include "EventLogger.hpp"

#include "record/event.hpp"
#include "record/record_handler.hpp"

#include <phosphor-logging/commit.hpp>
#include <phosphor-logging/lg2.hpp>
#include <xyz/openbmc_project/CXL/event.hpp>

#include <algorithm>
#include <format>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

PHOSPHOR_LOG2_USING;

namespace ccid {

namespace {

namespace cxl_error = sdbusplus::error::xyz::openbmc_project::CXL;
namespace cxl_event = sdbusplus::event::xyz::openbmc_project::CXL;

int severityLevel(cxl::Severity s)
{
    switch (s)
    {
        case cxl::Severity::Informational:
            return static_cast<int>(lg2::level::info);
        case cxl::Severity::Warning:
            return static_cast<int>(lg2::level::warning);
        case cxl::Severity::Failure:
            return static_cast<int>(lg2::level::error);
        case cxl::Severity::Fatal:
            return static_cast<int>(lg2::level::critical);
    }
    return static_cast<int>(lg2::level::error);
}

std::string fieldValue(const cxl::DecodedRecord& r, std::string_view key)
{
    for (const auto& f : r.fields)
        if (f.key == key)
            return f.value;
    return {};
}

/** Decoded fields as "Label: value; ...", without the ones already passed
 *  as event metadata. */
std::string failureData(const cxl::DecodedRecord& r,
                        std::initializer_list<std::string_view> skip = {})
{
    std::string s;
    for (const auto& f : r.fields)
    {
        if (f.key == "UUID" || std::ranges::find(skip, f.key) != skip.end())
            continue;
        if (!s.empty())
            s += "; ";
        s += f.label + ": " + f.value;
    }
    return s;
}

/** Overall device health as "MaintenanceNeeded, LifeUsedWarning": the set
 *  Health Status bits, the corrected error warnings and the non-normal Life
 *  Used and Device Temperature levels. Empty if healthy. */
std::string healthStatus(const cxl::HealthInfoResult& h)
{
    namespace hs = cxl::health_status;
    struct Bit
    {
        uint8_t mask;
        const char* name;
    };
    static constexpr Bit bits[] = {
        {hs::MaintenanceNeeded, "MaintenanceNeeded"},
        {hs::PerformanceDegraded, "PerformanceDegraded"},
        {hs::HardwareReplacementNeeded, "HardwareReplacementNeeded"},
        {hs::MemoryCapacityDegraded, "MemoryCapacityDegraded"},
    };
    std::string s;
    const auto append = [&s](std::string_view item) {
        if (!s.empty())
            s += ", ";
        s += item;
    };
    for (const auto& b : bits)
        if (h.healthStatus & b.mask)
            append(b.name);
    namespace as = cxl::additional_status;
    if (h.additionalStatus & as::CorrectedVolatileErrorWarning)
        append("CorrectedVolatileErrorWarning");
    if (h.additionalStatus & as::CorrectedPersistentErrorWarning)
        append("CorrectedPersistentErrorWarning");
    // A reserved level encoding (11b) says nothing about the health.
    const auto level = [&append](std::string_view name,
                                 std::optional<cxl::HealthLevel> l) {
        if (l && *l != cxl::HealthLevel::Normal)
            append(std::string(name) + cxl::health_level_to_str(l));
    };
    level("LifeUsed", cxl::life_used_level(h.additionalStatus));
    level("Temperature", cxl::temperature_level(h.additionalStatus));
    return s;
}

template <typename M>
std::optional<EventChoice> media(const std::optional<M>& m,
                                 const cxl::DecodedRecord& d, int level)
{
    using T = cxl::MemoryEventType;
    if (!m)
        return std::nullopt;
    switch (m->memoryEventType.value_or(T::MediaEccError))
    {
        case T::DataPathError:
            return EventChoice{EventKind::DataPathError, {}, failureData(d),
                               level};
        case T::TeStateViolation:
        case T::CkidViolation:
            return EventChoice{EventKind::AccessViolation,
                               fieldValue(d, "MEMORY_EVENT_TYPE"),
                               failureData(d, {"MEMORY_EVENT_TYPE"}), level};
        default:
            // Including reserved encodings, named "Unknown(<raw>)".
            return EventChoice{EventKind::MediaError,
                               fieldValue(d, "MEMORY_EVENT_TYPE"),
                               failureData(d, {"MEMORY_EVENT_TYPE"}), level};
    }
}

std::optional<EventChoice> memoryModule(const cxl::EventRecord& rec,
                                        const cxl::DecodedRecord& d, int level)
{
    const auto mm = cxl::decode_memory_module_event(rec);
    if (!mm)
        return std::nullopt;
    switch (mm->deviceEventType)
    {
        case 0x00: // Health Status Change
        case 0x02: // Life Used Change
        case 0x03: // Temperature Change
        {
            auto status = healthStatus(mm->health);
            if (status.empty())
                return EventChoice{EventKind::DeviceHealthNormal, {}, {},
                                   level};
            return EventChoice{EventKind::DeviceHealthDegraded,
                               std::move(status), {}, level};
        }
        case 0x01: // Media Status Change
            if (mm->health.mediaStatus == 0)
                return EventChoice{EventKind::MediaStatusNormal, {}, {},
                                   level};
            return EventChoice{EventKind::MediaStatusDegraded,
                               cxl::media_status_to_str(mm->health.mediaStatus),
                               {}, level};
        case 0x04: // Data Path Error
            return EventChoice{EventKind::DataPathError, {}, failureData(d),
                               level};
        case cxl::deviceEventMemoryMediaFruError:
        {
            using Sub = cxl::DeviceEventSubType;
            const auto sub =
                cxl::device_event_sub_type(mm->deviceEventType, mm->subType);
            if (sub == Sub::InvalidConfigurationData ||
                sub == Sub::UnsupportedConfigurationData)
                return EventChoice{EventKind::ConfigurationDataError, {},
                                   failureData(d), level};
            break;
        }
        default:
            break;
    }
    // LSA Error, Unrecoverable Internal Sideband Bus Error, Power Management
    // Fault, other Memory Media FRU Errors and reserved types.
    return EventChoice{EventKind::DeviceInternalError,
                       fieldValue(d, "DEVICE_EVENT_TYPE"),
                       failureData(d, {"DEVICE_EVENT_TYPE"}), level};
}

std::optional<EventChoice> memorySparing(const cxl::EventRecord& rec, int level)
{
    const auto sp = cxl::decode_memory_sparing_event(rec);
    if (!sp || cxl::sparing_result(sp->result) == cxl::SparingResult::Success)
        return std::nullopt;
    return EventChoice{EventKind::MemorySparingFailed, {},
                       cxl::sparing_result_to_str(sp->result), level};
}

} // namespace

std::optional<EventChoice> selectEvent(const cxl::EventRecord& rec,
                                       const cxl::DecodedRecord& decoded)
{
    using RT = cxl::RecordType;
    const int level = severityLevel(decoded.severity);
    switch (decoded.type)
    {
        case RT::GeneralMedia:
            return media(cxl::decode_general_media_event(rec), decoded, level);
        case RT::DRAM:
            return media(cxl::decode_dram_event(rec), decoded, level);
        case RT::MemoryModule:
            return memoryModule(rec, decoded, level);
        case RT::MemorySparing:
            return memorySparing(rec, level);
        case RT::DynamicCapacity:
        case RT::PhysicalSwitch:
        case RT::VirtualSwitch:
        case RT::MLDPort:
        case RT::VendorSpecific:
            break;
    }
    return std::nullopt;
}

namespace {

/** What the event metadata does not carry; the decoded fields are already in
 *  FAILURE_DATA. RAW keeps decode mistakes analysable. */
lg2::AdditionalData_t additionalData(const cxl::EventRecord& rec,
                                     const cxl::DecodedRecord& d)
{
    lg2::AdditionalData_t data;
    data["HANDLE"] = std::format("0x{:04X}", d.handle);
    // When the device recorded the event; the entry's Timestamp is when ccid
    // logged it.
    data["CCI_TIMESTAMP"] = cxl::timestamp_ns_to_str(d.timestamp);
    data["RAW"] = cxl::event_record_raw_hex(rec);
    return data;
}

void commit(const EventChoice& c, const sdbusplus::object_path& device,
            lg2::AdditionalData_t data)
{
    const auto put = [&](auto&& e) {
        lg2::commit(std::move(e), c.level, std::move(data));
    };
    using K = EventKind;
    switch (c.kind)
    {
        case K::MediaError:
            put(cxl_error::MediaError("DEVICE", device, "ERROR_TYPE", c.arg,
                                      "FAILURE_DATA", c.failureData));
            break;
        case K::DataPathError:
            put(cxl_error::DataPathError("DEVICE", device, "FAILURE_DATA",
                                         c.failureData));
            break;
        case K::AccessViolation:
            put(cxl_error::AccessViolation("DEVICE", device, "ERROR_TYPE",
                                           c.arg, "FAILURE_DATA",
                                           c.failureData));
            break;
        case K::MediaStatusDegraded:
            put(cxl_error::MediaStatusDegraded("DEVICE", device, "STATUS",
                                               c.arg));
            break;
        case K::MediaStatusNormal:
            put(cxl_event::MediaStatusNormal("DEVICE", device));
            break;
        case K::DeviceHealthDegraded:
            put(cxl_error::DeviceHealthDegraded("DEVICE", device, "STATUS",
                                                c.arg));
            break;
        case K::DeviceHealthNormal:
            put(cxl_event::DeviceHealthNormal("DEVICE", device));
            break;
        case K::ConfigurationDataError:
            put(cxl_error::ConfigurationDataError("DEVICE", device,
                                                  "FAILURE_DATA",
                                                  c.failureData));
            break;
        case K::DeviceInternalError:
            put(cxl_error::DeviceInternalError("DEVICE", device, "ERROR_TYPE",
                                               c.arg, "FAILURE_DATA",
                                               c.failureData));
            break;
        case K::MemorySparingFailed:
            put(cxl_error::MemorySparingFailed("DEVICE", device,
                                               "FAILURE_DATA", c.failureData));
            break;
    }
}

// Validity Flags bit0 Channel, bit1 Rank, in General Media and DRAM records.
template <typename M>
std::optional<std::pair<unsigned, unsigned>>
    channelRank(const std::optional<M>& m)
{
    if (!m || (m->validity & 0x3) != 0x3)
        return std::nullopt;
    return std::pair<unsigned, unsigned>{m->channel, m->rank};
}

} // namespace

void addDimm(const DimmMap& dimms, std::string_view device,
             const cxl::EventRecord& rec, cxl::DecodedRecord& decoded)
{
    using RT = cxl::RecordType;
    std::optional<std::pair<unsigned, unsigned>> cr;
    if (decoded.type == RT::GeneralMedia)
        cr = channelRank(cxl::decode_general_media_event(rec));
    else if (decoded.type == RT::DRAM)
        cr = channelRank(cxl::decode_dram_event(rec));
    if (!cr)
        return;
    auto dimm = dimms.find(device, cr->first, cr->second);
    if (!dimm)
        return;

    auto& fields = decoded.fields;
    auto at = std::ranges::find(fields, std::string_view("LOCATION"),
                                &cxl::DecodedField::key);
    if (at != fields.end())
        ++at;
    fields.insert(at, {"DIMM", "DIMM", std::move(*dimm)});
}

bool EventLogger::log(const std::string& source, const cxl::EventRecord& rec)
{
    auto decoded = cxl::decode_event_record(rec);
    addDimm(dimms, source, rec, decoded);
    const auto choice = selectEvent(rec, decoded);
    if (!choice)
    {
        info("{DEVICE}: no event for CXL record handle {HDL}: {SUMMARY}",
             "DEVICE", source, "HDL", lg2::hex, rec.handle, "SUMMARY",
             decoded.summary, "RAW", cxl::event_record_raw_hex(rec));
        return true;
    }
    try
    {
        commit(*choice, sdbusplus::object_path(source),
               additionalData(rec, decoded));
    }
    catch (const std::exception& e)
    {
        error("{DEVICE}: failed to commit event for handle {HDL}: {ERR}",
              "DEVICE", source, "HDL", lg2::hex, rec.handle, "ERR", e.what());
        return false;
    }
    return true;
}

} // namespace ccid
