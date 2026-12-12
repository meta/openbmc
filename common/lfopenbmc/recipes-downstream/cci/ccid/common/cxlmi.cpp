// SPDX-License-Identifier: Apache-2.0

#include "cxlmi.hpp"

#include <endian.h>

#include <array>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <format>
#include <limits>
#include <syslog.h>
#include <system_error>

namespace ccid::cxlmi {

static_assert(sizeof(cxlmi_event_record) == cxl::eventRecordSize);

Endpoint::Endpoint(unsigned net, uint8_t eid) :
    ctx(cxlmi_new_ctx(stderr, LOG_WARNING))
{
    if (!ctx)
        throw std::system_error(ENOMEM, std::generic_category(),
                                "cxlmi_new_ctx");
    // The probe sends Identify and opens an FM-API socket; neither is needed.
    cxlmi_set_probe_enabled(ctx.get(), false);
    errno = 0;
    ep = cxlmi_open_mctp(ctx.get(), net, eid);
    if (!ep)
        throw std::system_error(errno ? errno : EIO, std::generic_category(),
                                std::format("cxlmi_open_mctp {}:{}", net, eid));
}

int toRc(int rc)
{
    if (rc >= 0)
        return rc;
    return errno ? -errno : -EBADMSG;
}

std::string describeRc(int rc)
{
    if (rc > 0)
    {
        const char* s =
            cxlmi_cmd_retcode_tostr(static_cast<cxlmi_cmd_retcode>(rc));
        return s ? s : std::format("Unknown CCI Return Code {:#x}", rc);
    }
    if (rc < 0)
        return std::strerror(-rc);
    return "Success";
}

int getEventRecords(cxlmi_endpoint* ep, cxl::EventLog log,
                    GetEventRecordsResult& out)
{
    out = {};
    // libcxlmi fills at most CXLMI_MAX_SUPPORTED_EVENT_RECORDS records. The
    // structs are packed, so a byte buffer is aligned enough.
    std::vector<uint8_t> buf(sizeof(cxlmi_cmd_get_event_records_rsp) +
                             CXLMI_MAX_SUPPORTED_EVENT_RECORDS *
                                 sizeof(cxlmi_event_record));
    auto& rsp = *reinterpret_cast<cxlmi_cmd_get_event_records_rsp*>(buf.data());
    cxlmi_cmd_get_event_records_req req{static_cast<uint8_t>(log)};
    const int rc = cxlmi_cmd_get_event_records(ep, nullptr, &req, &rsp);
    if (rc)
        return rc;

    out.overflow = rsp.flags & 0x01;
    out.moreRecords = rsp.flags & 0x02;
    out.overflowErrorCount = rsp.overflow_err_count;
    out.firstOverflowTimestamp = rsp.first_overflow_timestamp;
    out.lastOverflowTimestamp = rsp.last_overflow_timestamp;
    out.records.reserve(rsp.record_count);
    for (uint16_t i = 0; i < rsp.record_count; ++i)
        out.records.push_back(toEventRecord(rsp.records[i]));
    return 0;
}

int clearEventRecords(cxlmi_endpoint* ep, cxl::EventLog log,
                      std::span<const uint16_t> handles)
{
    // Number of Event Record Handles is one byte (CXL r3.1 Table 8-54).
    if (handles.size() > std::numeric_limits<uint8_t>::max())
    {
        errno = EINVAL;
        return -1;
    }
    std::vector<uint8_t> buf(sizeof(cxlmi_cmd_clear_event_records_req) +
                             handles.size_bytes());
    auto* req = reinterpret_cast<cxlmi_cmd_clear_event_records_req*>(buf.data());
    req->event_log = static_cast<uint8_t>(log);
    req->nr_recs = static_cast<uint8_t>(handles.size());
    std::memcpy(buf.data() + sizeof(*req), handles.data(), handles.size_bytes());
    return cxlmi_cmd_clear_event_records(ep, nullptr, req);
}

cxl::EventRecord toEventRecord(const cxlmi_event_record& rec)
{
    // libcxlmi converted the multi-byte header fields to host order.
    std::array<uint8_t, cxl::eventRecordSize> wire{};
    auto put = [&wire](std::size_t off, auto v) {
        for (std::size_t i = 0; i < sizeof(v); ++i)
            wire[off + i] = static_cast<uint8_t>(v >> (8 * i));
    };
    std::memcpy(wire.data(), rec.uuid, sizeof(rec.uuid));     // 00h
    wire[0x10] = rec.length;                                  // 10h
    std::memcpy(wire.data() + 0x11, rec.flags, sizeof(rec.flags));
    put(0x14, rec.handle);
    put(0x16, rec.related_handle);
    put(0x18, rec.timestamp);
    wire[0x20] = rec.maint_op_class;
    wire[0x21] = rec.maint_op_subclass;
    put(0x22, rec.ld_id);
    wire[0x24] = rec.head_id;
    std::memcpy(wire.data() + 0x30, rec.data, sizeof(rec.data));
    return cxl::parse_event_record(wire);
}

} // namespace ccid::cxlmi
