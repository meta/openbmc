// SPDX-License-Identifier: Apache-2.0

#include "types.hpp"

#include "msg_reader.hpp"

#include <algorithm>

namespace cxl {

EventRecord parse_event_record(std::span<const uint8_t, eventRecordSize> raw)
{
    EventRecord r{};
    std::ranges::copy(raw, r.raw.begin());
    detail::MsgReader buf(raw);
    buf.extractBytes(r.uuid);                  // 00h Event Record Identifier
    buf.extract<uint8_t>(r.length);            // 10h Event Record Length
    buf.extractBytes(r.flags);                 // 11h Event Record Flags
    buf.extract<uint16_t>(r.handle);           // 14h Event Record Handle
    buf.extract<uint16_t>(r.relatedHandle);    // 16h Related Event Record Handle
    buf.extract<uint64_t>(r.timestamp);        // 18h Event Record Timestamp
    buf.extract<uint8_t>(r.maintOpClass);      // 20h Maintenance Operation Class
    buf.extract<uint8_t>(r.maintOpSubclass);   // 21h Maintenance Operation Subclass
    buf.skip(0x0E);                            // 22h reserved
    buf.expectOffset(0x30);
    buf.extractBytes(r.data);                  // 30h Event Record Data
    return r;
}

bool decode_get_health_info_rsp(std::span<const uint8_t> pl, HealthInfoResult& out)
{
    out = {};
    detail::MsgReader buf(pl);
    buf.extract<uint8_t>(out.healthStatus);              // 00h
    buf.extract<uint8_t>(out.mediaStatus);               // 01h
    buf.extract<uint8_t>(out.additionalStatus);          // 02h
    buf.extract<uint8_t>(out.lifeUsed);                  // 03h
    buf.extract<int16_t>(out.deviceTemperature);         // 04h, 2's complement
    buf.extract<uint32_t>(out.dirtyShutdownCount);       // 06h
    buf.extract<uint32_t>(out.correctedVolatileErrors);  // 0Ah
    buf.extract<uint32_t>(out.correctedPersistentErrors);// 0Eh
    out.unparsedBytes = buf.unparsed();
    return buf.complete();
}

} // namespace cxl
