#pragma once
// Receives the CCI requests a device sends to the BMC (Event Notification).
// libcxlmi sends ccid's own commands and reads their responses on its own
// sockets; it has no API for requests coming from the device.

#include "types.hpp"

#include <sdeventplus/event.hpp>
#include <sdeventplus/source/io.hpp>

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace ccid {

/** A CCI request received from a device. */
struct Request
{
    Eid eid;                  //!< source MCTP endpoint ID
    NetworkId net;            //!< MCTP network it came from
    uint8_t mctpTag;          //!< MCTP message tag, echoed in the response
    uint8_t tag;              //!< CCI message tag, echoed in the response
    uint8_t commandSet;       //!< CCI command opcode bits[15:8]
    uint8_t command;          //!< CCI command opcode bits[7:0]
    std::vector<uint8_t> payload;
};

using RequestCb = std::function<void(const Request& request)>;

class Transport
{
  public:
    /** @brief Open the AF_MCTP socket that receives CCI requests.
     *  @param[in] event Main sd-event loop used to dispatch MCTP input.
     */
    explicit Transport(sdeventplus::Event& event);
    ~Transport();

    Transport(const Transport&) = delete;
    Transport& operator=(const Transport&) = delete;

    /** @brief Set the callback for received CCI requests. */
    void setRequestCb(RequestCb cb) { requestCb = std::move(cb); }

    /** @brief Send a Success response with no payload to a request.
     *  @param[in] request The request being answered.
     */
    void sendResponse(const Request& request);

  private:
    /** @brief Read one incoming message and pass a request to the callback. */
    void dispatch();

    int fd = -1;
    std::unique_ptr<sdeventplus::source::IO> ioSource;
    RequestCb requestCb;
};

/** @brief Parse a received CCI message into a Request.
 *  @param[in] msg The CCI message, without the MCTP type byte.
 *  @return The request, or nullopt for a response or a message whose
 *          Message Payload Length does not match its size.
 */
std::optional<Request> parse_request(std::span<const uint8_t> msg);

} // namespace ccid
