#pragma once
// Turn any CXL event record into one uniform,
// already-formatted description that ccitool prints and ccid logs.
//
//   decode_event_record(rec)
//     1. common header (every record): severity, handle, timestamp, flags...
//     2. pick the EventRecordHandler registered for the record type
//     3. handler->describe(): summary line + body fields
//
// Handlers only format; the offsets live in the typed decoders of event.hpp
// (decode_general_media_event() etc.), which the handlers call.
//
//   EventRecordHandler
//     MediaEventHandler          shared General Media / DRAM fields
//       GeneralMediaHandler      Table 8-45
//       DramHandler              Table 8-46
//     MemoryModuleHandler        Table 8-47 (+ health, Table 8-133)
//     MemorySparingHandler       Table 8-48
//     DynamicCapacityHandler     Tables 8-50 / 8-51
//   Records of other types (switch, MLD port, vendor specific) have no
//   handler: header fields only, and the consumer shows the raw record.
// Pure decode with no D-Bus dependency.

#include "types.hpp"
#include "event.hpp"

#include <array>
#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <vector>

namespace cxl {

/** Which enumeration a field's value belongs to, so a consumer can map the
 *  value to its own vocabulary. None = plain value, use DecodedField::value
 *  as is. */
enum class FieldKind : uint8_t {
    None,
    MemoryEventType,     // code = MemoryEventType
    MemoryEventSubType,  // code = MemoryEventSubType
    TransactionType,     // code = wire value, 00h..08h
    DeviceEventType,     // code = wire value, 00h..08h
    DeviceEventSubType,  // code = DeviceEventSubType
    MediaStatus,         // code = wire value, 00h..09h
    HealthLevel,         // code = HealthLevel
    DcEventType,         // code = DcEventType
    SparingResult,       // code = SparingResult
};

/** One decoded field. Only fields that are valid for this record are listed
 *  (validity flags and spec conditions are already applied). */
struct DecodedField {
    std::string key;     // stable name, e.g. "DPA"
    std::string label;   // display name
    std::string value;   // display value, e.g. "0x0000000040001000"
    FieldKind kind = FieldKind::None;
    uint8_t   code = 0;  // the enum value when kind != None
    bool inSummary = false; // the record's summary line already says this
};

/** A record, decoded. */
struct DecodedRecord {
    RecordType type;
    Severity   severity;
    uint16_t   handle;
    uint64_t   timestamp;          // ns since epoch
    bool       bodyDecoded;        // false: no handler, only header and raw
    std::string summary;           // one line
    std::vector<DecodedField> fields; // common header fields first, then body
};

/** Base class of the per-record-type handlers.
 *
 *  A handler formats the body (record offset 30h..7Fh) of one record type.
 *  The common header is formatted once by decode_event_record(), not by the
 *  handlers. Handlers keep no state; one static instance of each is
 *  registered in record_handler.cpp. */
class EventRecordHandler {
  public:
    virtual ~EventRecordHandler() = default;

    /// The record type this handler formats.
    virtual RecordType type() const = 0;

    /** @brief Fill out.summary and append the body fields to out.fields.
     *  @param[in] rec The record; its type is type().
     *  @param[in,out] out Already holds the common header fields.
     */
    virtual void describe(const EventRecord& rec, DecodedRecord& out) const = 0;

  protected:
    /** @brief Append one field to out.fields.
     *  @param[in,out] out Record being described.
     *  @param[in] key Stable name.
     *  @param[in] label Display name.
     *  @param[in] value Display value.
     *  @param[in] kind Enumeration the value belongs to, so consumers can
     *                  map it; leave out for a plain value.
     *  @param[in] code The enumeration value when kind is not None.
     */
    static void add(DecodedRecord& out, std::string key, std::string label,
                    std::string value, FieldKind kind = FieldKind::None,
                    uint8_t code = 0);
    /** @brief Mark the fields whose value the summary line already carries,
     *         so a consumer that shows the summary can leave them out.
     *  @param[in,out] out Record being described.
     *  @param[in] keys Keys of the fields to mark.
     */
    static void summarized(DecodedRecord& out,
                           std::initializer_list<std::string_view> keys);
    /** @brief Append the COMPONENT_ID and COMPONENT_ID_FORMAT fields.
     *  @param[in,out] out Record being described.
     *  @param[in] id Component Identifier bytes.
     *  @param[in] pldm true if id is in the PLDM format of Table 8-44.
     */
    static void addComponentId(DecodedRecord& out,
                               const std::array<uint8_t, 16>& id, bool pldm);
};

/** @brief Decode any event record: the common header, then the body
 *         through the handler registered for its type.
 *  @param[in] rec Event record.
 *  @return The decoded record. For a type with no handler, only the header
 *          fields, and bodyDecoded is false.
 */
DecodedRecord decode_event_record(const EventRecord& rec);

/** @brief Fields of the device health information (Table 8-133). Shared by
 *         the Memory Module handler and ccitool's Get Health Info output.
 *  @param[in] h Health information.
 *  @return One field per health information item.
 */
std::vector<DecodedField> describe_health_info(const HealthInfoResult& h);

} // namespace cxl
