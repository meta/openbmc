// SPDX-License-Identifier: Apache-2.0

#include "ccid/common/cxlmi.hpp"
#include "record/event.hpp"
#include "record/record_handler.hpp"
#include "record/types.hpp"

#include <libcxlmi.h>

#include <array>
#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <exception>
#include <memory>
#include <string>
#include <vector>

using namespace ccid;

// Code Events Log (CXL r3.1 Table 8-65).
static constexpr std::array<uint8_t, 16> celUuid = {
    0x0d, 0xa9, 0xc0, 0xb5, 0xbf, 0x41, 0x4b, 0x78,
    0x8f, 0x79, 0x96, 0xb1, 0x62, 0x3b, 0x3f, 0x17};

// Unit of the Identify Memory Device capacities and partition alignment.
static constexpr uint64_t memdevCapacityUnit = 256ULL << 20; // 256 MiB

// Run a libcxlmi command; report a failure and return non-zero.
template <typename F>
static int run(const char* command, F&& f)
{
    errno = 0; // see cxlmi::toRc()
    const int rc = cxlmi::toRc(f());
    if (rc)
    {
        fprintf(stderr, "%s failed: %s (%d)\n", command,
                cxlmi::describeRc(rc).c_str(), rc);
        return 1;
    }
    return 0;
}

static int cmd_identify(cxlmi_endpoint* ep)
{
    cxlmi_cmd_identify_rsp r{};
    if (run("Identify", [&] { return cxlmi_cmd_identify(ep, nullptr, &r); }))
    {
        return 1;
    }
    printf("VendorID:       0x%04X\n", r.vendor_id);
    printf("DeviceID:       0x%04X\n", r.device_id);
    printf("SubsysVendorID: 0x%04X\n", r.subsys_vendor_id);
    printf("SubsysID:       0x%04X\n", r.subsys_id);
    printf("SerialNum:      0x%016llX\n",
           static_cast<unsigned long long>(r.serial_num));
    printf("MaxMsgSize:     %u bytes (2^%u)\n",
           r.max_msg_size < 32 ? 1U << r.max_msg_size : 0U, r.max_msg_size);
    printf("ComponentType:  0x%02X%s\n", r.component_type,
           r.component_type == 0x03 ? " (Type3)" : "");
    return 0;
}

// One "label: value" line per decoded field.
static void print_fields(const std::vector<cxl::DecodedField>& fields,
                         const char* indent)
{
    for (const auto& f : fields)
    {
        printf("%s%-36s %s\n", indent, (f.label + ":").c_str(),
               f.value.c_str());
    }
}

// All record-specific formatting lives in the EventRecordHandlers.
static void print_event_record(const cxl::EventRecord& rec)
{
    const auto d = cxl::decode_event_record(rec);
    printf("  [handle 0x%04X] %s\n", d.handle, d.summary.c_str());
    printf("    %-36s %s\n", "Severity:",
           cxl::severity_to_str(d.severity).c_str());
    printf("    %-36s %s\n", "Timestamp:",
           cxl::timestamp_ns_to_str(d.timestamp).c_str());
    print_fields(d.fields, "    ");
    if (!d.bodyDecoded)
    {
        // No handler for this record type: show the raw record.
        printf("    %-36s %s\n", "Raw:", cxl::event_record_raw_hex(rec).c_str());
    }
}

static int cmd_get_events(cxlmi_endpoint* ep, uint8_t log)
{
    const auto eventLog = static_cast<cxl::EventLog>(log);
    cxlmi::GetEventRecordsResult result;
    if (run("Get Event Records",
            [&] { return cxlmi::getEventRecords(ep, eventLog, result); }))
    {
        return 1;
    }
    printf("Log %s: %zu record(s) overflow=%d more=%d\n",
           cxl::event_log_to_str(eventLog).c_str(), result.records.size(),
           result.overflow, result.moreRecords);
    for (const auto& record : result.records)
    {
        print_event_record(record);
    }
    return 0;
}

// CLOCK_REALTIME in nanoseconds since the epoch: the CCI timestamp unit.
static uint64_t now_ns()
{
    timespec t{};
    clock_gettime(CLOCK_REALTIME, &t);
    return static_cast<uint64_t>(t.tv_sec) * 1'000'000'000ULL +
           static_cast<uint64_t>(t.tv_nsec);
}

static int cmd_get_timestamp(cxlmi_endpoint* ep)
{
    cxlmi_cmd_get_timestamp_rsp r{};
    if (run("Get Timestamp",
            [&] { return cxlmi_cmd_get_timestamp(ep, nullptr, &r); }))
    {
        return 1;
    }
    const auto offsetMs = static_cast<long long>(
        static_cast<int64_t>(r.timestamp - now_ns()) / 1'000'000);
    printf("Timestamp: %llu ns (%s)\n",
           static_cast<unsigned long long>(r.timestamp),
           cxl::timestamp_ns_to_str(r.timestamp).c_str());
    printf("Offset from the BMC clock: %lld ms\n", offsetMs);
    return 0;
}

static int cmd_set_timestamp(cxlmi_endpoint* ep, const char* value)
{
    // Set Timestamp takes nanoseconds since the epoch (CXL r3.1). The command
    // line takes seconds, as before, and converts.
    uint64_t timestamp = 0;
    if (!strcmp(value, "now") || !strcmp(value, "date"))
    {
        timestamp = now_ns();
    }
    else
    {
        char* end = nullptr;
        const unsigned long long seconds = strtoull(value, &end, 0);
        if (!end || *end != '\0' || seconds > UINT64_MAX / 1'000'000'000ULL)
        {
            fprintf(stderr,
                    "timestamp must be 'now', 'date', or seconds since epoch\n");
            return 1;
        }
        timestamp = seconds * 1'000'000'000ULL;
    }

    cxlmi_cmd_set_timestamp_req req{timestamp};
    if (run("Set Timestamp",
            [&] { return cxlmi_cmd_set_timestamp(ep, nullptr, &req); }))
    {
        return 1;
    }
    printf("Timestamp set to %llu ns (%s)\n",
           static_cast<unsigned long long>(timestamp),
           cxl::timestamp_ns_to_str(timestamp).c_str());
    return 0;
}

static int cmd_set_mctp_event_irq_policy(cxlmi_endpoint* ep, const char* value)
{
    char* end = nullptr;
    const unsigned long mask = strtoul(value, &end, 0);
    if (!end || *end != '\0' || mask > UINT16_MAX)
    {
        fprintf(stderr, "MCTP event policy mask must be a 16-bit value\n");
        return 1;
    }
    cxlmi_cmd_set_mctp_event_interrupt_policy_req req{
        static_cast<uint16_t>(mask)};
    if (run("Set MCTP Event Interrupt Policy", [&] {
            return cxlmi_cmd_set_mctp_event_interrupt_policy(ep, nullptr, &req);
        }))
    {
        return 1;
    }
    printf("MCTP Event Notification policy requested: 0x%04X\n",
           req.event_interrupt_settings);
    // libcxlmi does not return the Set output (the settings now in effect,
    // CXL r3.1 Table 8-57), so read them back.
    cxlmi_cmd_get_mctp_event_interrupt_policy_rsp applied{};
    if (run("Get MCTP Event Interrupt Policy", [&] {
            return cxlmi_cmd_get_mctp_event_interrupt_policy(ep, nullptr,
                                                             &applied);
        }))
    {
        return 1;
    }
    printf("MCTP Event Notification policy applied:   0x%04X%s\n",
           applied.event_interrupt_settings,
           applied.event_interrupt_settings == req.event_interrupt_settings
               ? ""
               : "  (differs from the request)");
    return 0;
}

static int cmd_get_mctp_event_irq_policy(cxlmi_endpoint* ep)
{
    cxlmi_cmd_get_mctp_event_interrupt_policy_rsp r{};
    if (run("Get MCTP Event Interrupt Policy", [&] {
            return cxlmi_cmd_get_mctp_event_interrupt_policy(ep, nullptr, &r);
        }))
    {
        return 1;
    }
    const auto mask = r.event_interrupt_settings;
    printf("MCTP Event Notification policy: 0x%04X\n", mask);
    printf("  Informational:    %s\n", mask & (1U << 0) ? "enabled" : "disabled");
    printf("  Warning:          %s\n", mask & (1U << 1) ? "enabled" : "disabled");
    printf("  Failure:          %s\n", mask & (1U << 2) ? "enabled" : "disabled");
    printf("  Fatal:            %s\n", mask & (1U << 3) ? "enabled" : "disabled");
    printf("  Dynamic Capacity: %s\n", mask & (1U << 4) ? "enabled" : "disabled");
    printf("  Background op:    %s\n", mask & (1U << 15) ? "enabled" : "disabled");
    return 0;
}

static int cmd_get_logs(cxlmi_endpoint* ep)
{
    // libcxlmi fills at most CXLMI_MAX_SUPPORTED_LOGS entries. The structs
    // are packed, so a byte buffer is aligned enough.
    std::vector<uint8_t> buf(sizeof(cxlmi_cmd_get_supported_logs_rsp) +
                             CXLMI_MAX_SUPPORTED_LOGS *
                                 sizeof(cxlmi_supported_log_entry));
    auto* rsp = reinterpret_cast<cxlmi_cmd_get_supported_logs_rsp*>(buf.data());
    if (run("Get Supported Logs",
            [&] { return cxlmi_cmd_get_supported_logs(ep, nullptr, rsp); }))
    {
        return 1;
    }
    printf("Supported logs: %u\n", rsp->num_supported_log_entries);
    for (unsigned i = 0; i < rsp->num_supported_log_entries; ++i)
    {
        const auto& log = rsp->entries[i];
        printf("  UUID: %02X%02X%02X%02X... size=%u bytes\n", log.uuid[0],
               log.uuid[1], log.uuid[2], log.uuid[3], log.log_size);
    }
    return 0;
}

static int cmd_get_log(cxlmi_endpoint* ep, const char* uuidHex,
                       uint32_t offset, uint32_t length)
{
    cxlmi_cmd_get_log_req req{};
    if (std::string(uuidHex) == "cel")
    {
        std::memcpy(req.uuid, celUuid.data(), celUuid.size());
    }
    else
    {
        for (int index = 0; index < 16; ++index)
        {
            unsigned byte = 0;
            sscanf(uuidHex + index * 2, "%02x", &byte);
            req.uuid[index] = static_cast<uint8_t>(byte);
        }
    }
    req.offset = offset;
    req.length = length;

    std::vector<uint8_t> data(length);
    if (run("Get Log",
            [&] { return cxlmi_cmd_get_log(ep, nullptr, &req, data.data()); }))
    {
        return 1;
    }

    printf("Log data (%zu bytes):\n", data.size());
    for (std::size_t index = 0; index < data.size(); ++index)
    {
        printf("%02X ", data[index]);
        if ((index + 1) % 16 == 0)
        {
            printf("\n");
        }
    }
    if (data.size() % 16 != 0)
    {
        printf("\n");
    }
    return 0;
}

static int cmd_health(cxlmi_endpoint* ep)
{
    cxlmi_cmd_memdev_get_health_info_rsp r{};
    if (run("Get Health Info", [&] {
            return cxlmi_cmd_memdev_get_health_info(ep, nullptr, &r);
        }))
    {
        return 1;
    }
    const cxl::HealthInfoResult h{
        .healthStatus = r.health_status,
        .mediaStatus = r.media_status,
        .additionalStatus = r.additional_status,
        .lifeUsed = r.life_used,
        .deviceTemperature = static_cast<int16_t>(r.device_temperature),
        .dirtyShutdownCount = r.dirty_shutdown_count,
        .correctedVolatileErrors = r.corrected_volatile_error_count,
        .correctedPersistentErrors = r.corrected_persistent_error_count,
        .unparsedBytes = 0,
    };
    print_fields(cxl::describe_health_info(h), "");
    return 0;
}

static void print_capacity(const char* name, uint64_t units)
{
    printf("%-26s %llu x 256 MiB (%llu GiB)\n", name,
           static_cast<unsigned long long>(units),
           static_cast<unsigned long long>(units * memdevCapacityUnit >> 30));
}

static int cmd_memdev_identify(cxlmi_endpoint* ep)
{
    cxlmi_cmd_memdev_identify_rsp r{};
    if (run("Identify Memory Device",
            [&] { return cxlmi_cmd_memdev_identify(ep, nullptr, &r); }))
    {
        return 1;
    }
    printf("%-26s %.*s\n", "FW revision:",
           static_cast<int>(strnlen(r.fw_revision, sizeof(r.fw_revision))),
           r.fw_revision);
    print_capacity("Total capacity:", r.total_capacity);
    print_capacity("Volatile only capacity:", r.volatile_capacity);
    print_capacity("Persistent only capacity:", r.persistent_capacity);
    print_capacity("Partition alignment:", r.partition_align);
    printf("Event log sizes (records):\n");
    printf("  %-24s %u\n", "Informational:", r.info_event_log_size);
    printf("  %-24s %u\n", "Warning:", r.warning_event_log_size);
    printf("  %-24s %u\n", "Failure:", r.failure_event_log_size);
    printf("  %-24s %u\n", "Fatal:", r.fatal_event_log_size);
    printf("  %-24s %u%s\n", "Dynamic Capacity:", r.dc_event_log_size,
           r.dc_event_log_size ? "" : "  (no Dynamic Capacity event log)");
    printf("%-26s %u bytes\n", "LSA size:", r.lsa_size);
    printf("%-26s %u\n", "Poison list max MER:",
           r.poison_list_max_mer[0] | (r.poison_list_max_mer[1] << 8) |
               (r.poison_list_max_mer[2] << 16));
    printf("%-26s %u\n", "Inject poison limit:", r.inject_poison_limit);
    printf("%-26s 0x%02X\n", "Poison capabilities:", r.poison_caps);
    printf("%-26s 0x%02X\n", "QoS telemetry caps:", r.qos_telemetry_caps);
    return 0;
}

static void usage(const char* program)
{
    fprintf(stderr,
            "Usage: %s <eid> <command> [args...]\n"
            "Commands:\n"
            "  identify\n"
            "  get-events <log>        log: 0=info 1=warn 2=fail 3=fatal 4=dcd\n"
            "  get-timestamp\n"
            "  set-timestamp <now|date|seconds>\n"
            "  get-mctp-event-irq-policy\n"
            "  set-mctp-event-irq-policy <mask>\n"
            "  get-logs\n"
            "  get-log <uuid> <offset> <length>   uuid: 'cel' or 32-char hex\n"
            "  health\n"
            "  memdev-identify\n",
            program);
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        usage(argv[0]);
        return 1;
    }

    const uint8_t eid = static_cast<uint8_t>(atoi(argv[1]));
    const char* command = argv[2];

    std::unique_ptr<cxlmi::Endpoint> endpoint;
    try
    {
        // Network 0 (MCTP_NET_ANY): the kernel picks the default network.
        endpoint = std::make_unique<cxlmi::Endpoint>(0, eid);
    }
    catch (const std::exception& e)
    {
        fprintf(stderr, "Failed to open MCTP endpoint %u: %s\n", eid, e.what());
        return 1;
    }
    cxlmi_endpoint* ep = endpoint->get();

    int rc = 1;
    if (!strcmp(command, "identify"))
    {
        rc = cmd_identify(ep);
    }
    else if (!strcmp(command, "get-events"))
    {
        rc = cmd_get_events(ep, argc > 3 ? atoi(argv[3]) : 0);
    }
    else if (!strcmp(command, "get-timestamp"))
    {
        rc = cmd_get_timestamp(ep);
    }
    else if (!strcmp(command, "set-timestamp") && argc == 4)
    {
        rc = cmd_set_timestamp(ep, argv[3]);
    }
    else if (!strcmp(command, "get-mctp-event-irq-policy"))
    {
        rc = cmd_get_mctp_event_irq_policy(ep);
    }
    else if (!strcmp(command, "set-mctp-event-irq-policy") && argc == 4)
    {
        rc = cmd_set_mctp_event_irq_policy(ep, argv[3]);
    }
    else if (!strcmp(command, "get-logs"))
    {
        rc = cmd_get_logs(ep);
    }
    else if (!strcmp(command, "get-log") && argc >= 6)
    {
        rc = cmd_get_log(ep, argv[3], atoi(argv[4]), atoi(argv[5]));
    }
    else if (!strcmp(command, "health"))
    {
        rc = cmd_health(ep);
    }
    else if (!strcmp(command, "memdev-identify"))
    {
        rc = cmd_memdev_identify(ep);
    }
    else
    {
        usage(argv[0]);
    }
    return rc;
}
