#pragma once
// Event record types shared by the record decoders, ccid and ccitool.
// libcxlmi sends the commands; this only parses the records it returns.

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace cxl {

/** Event Log selector of Get / Clear Event Records (CXL r3.1
 *  section 8.2.9.2.2). */
enum class EventLog : uint8_t {
    Informational = 0x00,
    Warning       = 0x01,
    Failure       = 0x02,
    Fatal         = 0x03,
    DynCap        = 0x04,
};

/** Size of one Event Record in Get Event Records (CXL r3.1 Table 8-43). */
inline constexpr std::size_t eventRecordSize = 0x80;

/** Common Event Record (CXL r3.1 Table 8-43); the body stays in `data`. */
struct EventRecord {
    std::array<uint8_t, 16> uuid;
    uint8_t  length;               // valid bytes in the record (not its stride)
    std::array<uint8_t, 3> flags;
    uint16_t handle;
    uint16_t relatedHandle;
    uint64_t timestamp;            // ns since epoch
    uint8_t  maintOpClass;
    uint8_t  maintOpSubclass;      // valid when flags bit6
    std::array<uint8_t, 80>  data; // record offset 30h..7Fh
    std::array<uint8_t, eventRecordSize> raw; // the whole record, for dumps
};

/** Device health information, CXL r3.1 Table 8-133 (12h bytes). Returned by
 *  Get Health Info and embedded in the Memory Module Event Record. Helpers
 *  that interpret the fields are in event.hpp. */
struct HealthInfoResult {
    uint8_t  healthStatus;         // 00h, see health_status
    uint8_t  mediaStatus;          // 01h, see media_status_to_str()
    uint8_t  additionalStatus;     // 02h, see life_used_level() etc.
    uint8_t  lifeUsed;             // 03h, percent; 0xFF = not implemented
    int16_t  deviceTemperature;    // 04h, degrees C, 2's complement; 0x7FFF = not implemented
    uint32_t dirtyShutdownCount;   // 06h
    uint32_t correctedVolatileErrors;   // 0Ah, saturates at FFFF FFFFh
    uint32_t correctedPersistentErrors; // 0Eh, saturates at FFFF FFFFh
    std::size_t unparsedBytes;          // bytes after 12h, not decoded
};

/** @brief Parse one Event Record as it is on the wire.
 *  @param[in] raw The 80h-byte record, little-endian.
 *  @return The common header fields, the body and the raw bytes.
 */
EventRecord parse_event_record(std::span<const uint8_t, eventRecordSize> raw);

/** @brief Decode the health information (CXL r3.1 Table 8-133).
 *  @param[in] payload Get Health Info output, or the 12h bytes embedded in a
 *             Memory Module Event Record.
 *  @param[out] out Decoded health information.
 *  @return true on success.
 */
bool decode_get_health_info_rsp(std::span<const uint8_t> payload,
                                HealthInfoResult& out);

} // namespace cxl
