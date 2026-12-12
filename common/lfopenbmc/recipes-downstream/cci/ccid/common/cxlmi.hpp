#pragma once
// libcxlmi helpers shared by ccid and ccitool. libcxlmi sends every CCI
// command; the functions here only adapt its C API.

#include "record/types.hpp"

#include <libcxlmi.h>

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace ccid::cxlmi {

/** @brief One CXL CCI endpoint reached over MCTP.
 *
 *  Each endpoint has its own libcxlmi context, so endpoints share no
 *  libcxlmi state and can be used from different threads.
 */
class Endpoint
{
  public:
    /** @brief Open the endpoint. Sends nothing: libcxlmi's Identify probe
     *         is disabled.
     *  @param[in] net MCTP network ID.
     *  @param[in] eid MCTP endpoint ID.
     *  @throws std::system_error when the endpoint cannot be opened.
     */
    Endpoint(unsigned net, uint8_t eid);

    cxlmi_endpoint* get() const { return ep; }

  private:
    struct CtxDeleter
    {
        void operator()(cxlmi_ctx* ctx) const { cxlmi_free_ctx(ctx); }
    };
    std::unique_ptr<cxlmi_ctx, CtxDeleter> ctx; // also closes ep
    cxlmi_endpoint* ep = nullptr;
};

/** @brief Map a libcxlmi return value to the ccid convention.
 *
 *  libcxlmi returns 0, the CCI Return Code the device sent, or -1 with errno
 *  set for a failure on the BMC side. ccid uses 0, the Return Code (> 0) or
 *  -errno. A rejected response (wrong tag, bad length) leaves errno alone,
 *  so errno must be cleared before the call; it then maps to -EBADMSG.
 *  @param[in] rc libcxlmi return value.
 *  @return 0, the CCI Return Code, or -errno.
 */
int toRc(int rc);

/** @brief Text for a toRc() value, to log next to the number:
 *         "Busy..." for a CCI Return Code, "Connection timed out" for
 *         -ETIMEDOUT. */
std::string describeRc(int rc);

/** Get Event Records output (CXL r3.1 section 8.2.9.2.2). */
struct GetEventRecordsResult
{
    bool     overflow;             // the log overflowed; records were lost
    bool     moreRecords;          // more records than fit in this response
    uint16_t overflowErrorCount;   // records lost while overflowed
    uint64_t firstOverflowTimestamp; // ns since epoch, valid when overflow
    uint64_t lastOverflowTimestamp;
    std::vector<cxl::EventRecord> records;
};

/** @brief Send Get Event Records.
 *  @return libcxlmi return value.
 */
int getEventRecords(cxlmi_endpoint* ep, cxl::EventLog log,
                    GetEventRecordsResult& out);

/** @brief Send Clear Event Records for the given handles.
 *  @return libcxlmi return value.
 */
int clearEventRecords(cxlmi_endpoint* ep, cxl::EventLog log,
                      std::span<const uint16_t> handles);

/** @brief Turn a record from libcxlmi back into its wire bytes and parse
 *         it, so every record is decoded from the layout in the spec. */
cxl::EventRecord toEventRecord(const cxlmi_event_record& rec);

} // namespace ccid::cxlmi
