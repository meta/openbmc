#pragma once

#include "common/cxlmi.hpp"
#include "common/types.hpp"

#include <sdbusplus/async.hpp>
#include <sdeventplus/event.hpp>
#include <sdeventplus/source/io.hpp>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace ccid::requester
{

namespace stdexec = sdbusplus::async::execution;

/** @brief The result of one CCI command.
 *
 *  rc == 0: success, `value` holds the output. rc > 0: the CCI Return Code
 *  the device sent. rc < 0: -errno for a failure on the BMC side, the device
 *  sent nothing usable: -ETIMEDOUT no response in time, -ECANCELED endpoint
 *  removed, -EBADMSG a response libcxlmi rejected.
 */
template <typename T>
struct Result
{
    int rc{};
    T value{};
};

/** @brief A libcxlmi call, run on the endpoint's worker thread. It fills
 *         `out` and returns what the libcxlmi function returned. */
template <typename T>
using Command = std::function<int(cxlmi_endpoint* ep, T& out)>;

/** @brief Runs libcxlmi commands without blocking the event loop.
 *
 *  libcxlmi sends a command and waits for its response (up to the response
 *  timeout) in the calling thread. Every endpoint therefore has a worker
 *  thread that runs its commands in order, and the result is handed back
 *  to the event loop, where the awaiting coroutine resumes. A slow or dead
 *  device delays only its own commands; Event Notifications and D-Bus are
 *  still served.
 */
class Handler
{
  public:
    /** @brief Construct the CCI command handler.
     *  @param[in] event Main sd-event loop the results are delivered on.
     *  @param[in] responseTimeout Maximum time to wait for a CCI response.
     *  @param[in] numRetries Resends after a timeout before reporting it.
     */
    explicit Handler(sdeventplus::Event& event,
                     std::chrono::milliseconds responseTimeout =
                         std::chrono::milliseconds{2000},
                     uint8_t numRetries = 2);
    ~Handler();

    Handler(const Handler&) = delete;
    Handler& operator=(const Handler&) = delete;

    /** @brief Open an endpoint and start its worker.
     *  @param[in] eid MCTP endpoint ID.
     *  @param[in] net MCTP network ID.
     *  @return true on success, or when the endpoint is already open.
     */
    bool addEndpoint(Eid eid, NetworkId net);

    /** @brief Close an endpoint. Its outstanding commands complete with
     *         -ECANCELED at once; one already sent finishes on the worker
     *         and its result is dropped.
     *  @param[in] eid MCTP endpoint ID that was removed.
     */
    void removeEndpoint(Eid eid);

    /** @brief Called on the event loop when a command got no response in
     *         time, before the awaiting coroutine resumes. */
    using TimeoutCb = std::function<void(Eid eid)>;

    /** @brief Register the callback for commands that timed out.
     *  @param[in] cb Callback; an empty one unregisters.
     */
    void setTimeoutCb(TimeoutCb cb)
    {
        timeoutCb = std::move(cb);
    }

    /** @brief Run a libcxlmi command on an endpoint.
     *  @param[in] eid Destination MCTP endpoint ID.
     *  @param[in] command The libcxlmi call; it must not touch anything
     *             but its arguments and what it captured by value.
     *  @return Sender yielding the Result.
     */
    template <typename T>
    stdexec::sender_of<stdexec::set_value_t(Result<T>)> auto
        send(Eid eid, Command<T> command);

  private:
    template <typename T, stdexec::receiver Receiver>
    friend struct SendOperation;

    /** Runs one endpoint's commands in order on its own thread. */
    class Worker;

    /** @brief Queue a command; `done` is called on the event loop with the
     *         converted return value, or -ECANCELED / -ENODEV.
     *  @param[in] eid Destination MCTP endpoint ID.
     *  @param[in] run Runs the command on the worker, returns libcxlmi rc.
     *  @param[in] done Delivers the result; called exactly once.
     */
    void submit(Eid eid, std::function<int(cxlmi_endpoint*)> run,
                std::function<void(int rc)> done);

    /** Deliver the results the workers posted (event loop). */
    void dispatch();

    /** Join the workers of removed endpoints that have finished. */
    void reap();

    struct InFlight
    {
        Eid eid;
        std::function<void(int rc)> done;
    };

    /** Results posted by the workers, read on the event loop. */
    struct Completions
    {
        int fd = -1; // eventfd
        std::mutex mutex;
        std::vector<std::pair<uint64_t, int>> results; // request id, rc
        void post(uint64_t id, int rc);
    };

    std::chrono::milliseconds responseTimeout;
    uint8_t numRetries;
    TimeoutCb timeoutCb;
    Completions completions;
    std::unique_ptr<sdeventplus::source::IO> completionSource;
    uint64_t nextId = 0;
    std::map<uint64_t, InFlight> inFlight; // submitted, no result yet; by id
    std::map<Eid, std::unique_ptr<Worker>> workers;
    std::list<std::unique_ptr<Worker>> retired;   // removed, still running
};

/** @brief Operation state of Handler::send(). */
template <typename T, stdexec::receiver Receiver>
struct SendOperation
{
    SendOperation(Handler& handler, Eid eid, Command<T> command,
                  Receiver receiver) :
        handler(handler), eid(eid), command(std::move(command)),
        receiver(std::move(receiver))
    {}

    SendOperation(const SendOperation&) = delete;
    SendOperation& operator=(const SendOperation&) = delete;

    void start() noexcept
    {
        // The worker writes here; it is shared because a cancelled request
        // completes while the worker may still be running the command.
        auto out = std::make_shared<T>();
        handler.submit(
            eid,
            [command = std::move(command), out](cxlmi_endpoint* ep) {
                return command(ep, *out);
            },
            [this, out](int rc) {
                Result<T> result{rc, {}};
                if (rc != -ECANCELED && rc != -ENODEV)
                    result.value = std::move(*out);
                stdexec::set_value(std::move(receiver), std::move(result));
            });
    }

  private:
    Handler& handler;
    Eid eid;
    Command<T> command;
    Receiver receiver;
};

/** @brief Sender returned by Handler::send(). */
template <typename T>
struct SendSender
{
    using sender_concept = stdexec::sender_t;

    SendSender(Handler& handler, Eid eid, Command<T> command) :
        handler(handler), eid(eid), command(std::move(command))
    {}

    template <typename... Env>
    auto get_completion_signatures(Env&&...) const
        -> stdexec::completion_signatures<stdexec::set_value_t(Result<T>),
                                          stdexec::set_stopped_t()>;

    template <stdexec::receiver Receiver>
    auto connect(Receiver receiver) &&
    {
        return SendOperation<T, Receiver>(handler, eid, std::move(command),
                                          std::move(receiver));
    }

  private:
    Handler& handler;
    Eid eid;
    Command<T> command;
};

template <typename T>
inline stdexec::sender_of<stdexec::set_value_t(Result<T>)> auto
    Handler::send(Eid eid, Command<T> command)
{
    return SendSender<T>(*this, eid, std::move(command));
}

} // namespace ccid::requester
