// SPDX-License-Identifier: Apache-2.0

#include "transport.hpp"

#include <libcxlmi.h>
#include <linux/mctp.h>
#include <sys/socket.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>

#include <cerrno>
#include <cstring>
#include <system_error>

PHOSPHOR_LOG2_USING;

namespace ccid {
namespace
{
constexpr uint8_t cciMctpType = 0x08;  // DSP0281
constexpr uint8_t categoryRequest = 0; // CCI Message Category, bits[3:0]
constexpr uint8_t categoryResponse = 1;

std::size_t payload_length(const cxlmi_cci_msg& hdr)
{
    return hdr.pl_length[0] | (hdr.pl_length[1] << 8) |
           (static_cast<std::size_t>(hdr.pl_length[2] & 0x0F) << 16);
}
} // namespace

std::optional<Request> parse_request(std::span<const uint8_t> msg)
{
    cxlmi_cci_msg hdr{};
    if (msg.size() < sizeof(hdr))
        return std::nullopt;
    std::memcpy(&hdr, msg.data(), sizeof(hdr));
    if ((hdr.category & 0x0F) != categoryRequest)
        return std::nullopt;
    if (payload_length(hdr) != msg.size() - sizeof(hdr))
        return std::nullopt;
    Request r{};
    r.tag = hdr.tag;
    r.commandSet = hdr.command_set;
    r.command = hdr.command;
    r.payload.assign(msg.begin() + sizeof(hdr), msg.end());
    return r;
}

Transport::Transport(sdeventplus::Event& event)
{
    fd = ::socket(AF_MCTP, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        throw std::system_error(errno, std::generic_category(), "socket");

    // Requests from any endpoint on any network. The responses to ccid's
    // own requests go to the libcxlmi socket that sent each request.
    sockaddr_mctp addr{};
    addr.smctp_family = AF_MCTP;
    addr.smctp_network = MCTP_NET_ANY;
    addr.smctp_addr.s_addr = MCTP_ADDR_ANY;
    addr.smctp_type = cciMctpType;
    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) < 0)
    {
        const int err = errno;
        ::close(fd);
        throw std::system_error(err, std::generic_category(), "bind");
    }

    ioSource = std::make_unique<sdeventplus::source::IO>(
        event, fd, EPOLLIN,
        [this](sdeventplus::source::IO&, int, uint32_t) { dispatch(); });
}

Transport::~Transport()
{
    ioSource.reset();
    ::close(fd);
}

void Transport::sendResponse(const Request& request)
{
    cxlmi_cci_msg rsp{};
    rsp.category = categoryResponse;
    rsp.tag = request.tag;
    rsp.command = request.command;
    rsp.command_set = request.commandSet;

    // A response carries the request's tag with Tag Owner clear.
    sockaddr_mctp dst{};
    dst.smctp_family = AF_MCTP;
    dst.smctp_network = request.net;
    dst.smctp_addr.s_addr = request.eid;
    dst.smctp_type = cciMctpType;
    dst.smctp_tag = request.mctpTag & MCTP_TAG_MASK;
    if (::sendto(fd, &rsp, sizeof(rsp), 0,
                 reinterpret_cast<const sockaddr*>(&dst), sizeof(dst)) < 0)
        warning("EID {EID}: sending the response failed: {ERR}", "EID",
                static_cast<unsigned>(request.eid), "ERR",
                std::strerror(errno));
}

void Transport::dispatch()
{
    const ssize_t len = ::recv(fd, nullptr, 0, MSG_PEEK | MSG_TRUNC);
    if (len <= 0)
        return;

    std::vector<uint8_t> buf(static_cast<std::size_t>(len));
    sockaddr_mctp src{};
    socklen_t srcLen = sizeof(src);
    const ssize_t n = ::recvfrom(fd, buf.data(), buf.size(), MSG_TRUNC,
                                 reinterpret_cast<sockaddr*>(&src), &srcLen);
    if (n != len)
        return;

    auto request = parse_request(buf);
    if (!request)
        return;
    request->eid = src.smctp_addr.s_addr;
    request->net = src.smctp_network;
    request->mctpTag = src.smctp_tag;
    if (requestCb)
        requestCb(*request);
}

} // namespace ccid
