// SPDX-License-Identifier: Apache-2.0

#include "requester/Handler.hpp"
#include "requester/DeviceManager.hpp"
#include "requester/EventHandler.hpp"
#include "common/transport.hpp"

#include <phosphor-logging/lg2.hpp>
#include <sdbusplus/bus.hpp>
#include <sdeventplus/event.hpp>
#include <sdeventplus/source/signal.hpp>
#include <stdplus/signal.hpp>

#include <csignal>

PHOSPHOR_LOG2_USING;

int main()
{
    try
    {
        auto event = sdeventplus::Event::get_default();
        auto bus   = sdbusplus::bus::new_default();
        bus.attach_event(event.get(), SD_EVENT_PRIORITY_NORMAL);

        ccid::Transport     transport(event);
        ccid::requester::Handler requesterHandler(event);
        ccid::EventHandler  handler(event, transport, requesterHandler);
        ccid::DeviceManager devices(bus, requesterHandler, handler);

        transport.setRequestCb([&handler](const ccid::Request& request) {
            handler.handleNotification(request);
        });

        info("watching MCTP endpoints and scanning the existing ones");
        devices.start();

        stdplus::signal::block(SIGTERM);
        stdplus::signal::block(SIGINT);
        sdeventplus::source::Signal sigTerm(event, SIGTERM,
            [](sdeventplus::source::Signal& s, const signalfd_siginfo*) {
                s.get_event().exit(0); });
        sdeventplus::source::Signal sigInt(event, SIGINT,
            [](sdeventplus::source::Signal& s, const signalfd_siginfo*) {
                s.get_event().exit(0); });

        info("ccid started");
        if (const int rc = event.loop(); rc)
            return EXIT_FAILURE;
    }
    catch (const std::exception& e)
    {
        error("ccid fatal: {ERR}", "ERR", e.what());
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
