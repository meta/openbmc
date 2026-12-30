#pragma once
// Commits decoded CXL event records to phosphor-logging as the
// xyz.openbmc_project.CXL events.

#include "DimmMap.hpp"
#include "record/record_handler.hpp"
#include "record/types.hpp"

#include <optional>
#include <string>
#include <string_view>

namespace ccid {

/** @brief The xyz.openbmc_project.CXL event a record is committed as. */
enum class EventKind
{
    MediaError,
    DataPathError,
    AccessViolation,
    MediaStatusDegraded,
    MediaStatusNormal,
    DeviceHealthDegraded,
    DeviceHealthNormal,
    ConfigurationDataError,
    DeviceInternalError,
    MemorySparingFailed,
};

/** @brief The event chosen for a record, with its metadata and level. */
struct EventChoice
{
    EventKind kind;
    std::string arg;         // ErrorType or Status; empty if the event has none
    std::string failureData; // empty if the event has none
    int level;               // overrideLevel from the Event Record Flags
};

/** @brief Choose the event for a record.
 *  @param[in] rec Record returned by Get Event Records.
 *  @param[in] decoded decode_event_record(rec).
 *  @return nullopt if no event describes the record.
 */
std::optional<EventChoice> selectEvent(const cxl::EventRecord& rec,
                                       const cxl::DecodedRecord& decoded);

/** @brief Add a DIMM field after the LOCATION field of a General Media or
 *         DRAM record whose Channel and Rank are both valid.
 *  @param[in] dimms Platform DIMM map; the record is left as is when it
 *             does not list the device's board, Channel and Rank.
 *  @param[in] device Inventory object path of the device.
 *  @param[in] rec Record returned by Get Event Records.
 *  @param[in,out] decoded decode_event_record(rec).
 */
void addDimm(const DimmMap& dimms, std::string_view device,
             const cxl::EventRecord& rec, cxl::DecodedRecord& decoded);

class EventLogger
{
  public:
    /** @brief Commit the phosphor-logging event for a CXL record.
     *  @param[in] source Inventory object path of the device.
     *  @param[in] rec Record returned by Get Event Records.
     *  @return true if the record was handled: committed, or only journaled
     *          because no event describes it. The caller must not Clear the
     *          record when this is false, or it would be lost.
     */
    bool log(const std::string& source, const cxl::EventRecord& rec);

  private:
    DimmMap dimms = DimmMap::load(DimmMap::defaultPath);
};

} // namespace ccid
