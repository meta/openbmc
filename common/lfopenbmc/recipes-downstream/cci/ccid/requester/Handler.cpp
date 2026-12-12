#include "Handler.hpp"

#include <sys/eventfd.h>
#include <unistd.h>

#include <phosphor-logging/lg2.hpp>

#include <cstring>
#include <stdexcept>
#include <system_error>

PHOSPHOR_LOG2_USING;

namespace ccid::requester
{

class Handler::Worker
{
  public:
    Worker(Eid eid, NetworkId net, std::chrono::milliseconds timeout,
           uint8_t numRetries, Completions& completions) :
        endpoint(net, eid), completions(completions), numRetries(numRetries)
    {
        if (cxlmi_endpoint_set_timeout(
                endpoint.get(), static_cast<unsigned>(timeout.count())))
            warning("EID {EID}: response timeout {MS} ms not accepted, "
                    "using {DEFAULT} ms",
                    "EID", static_cast<unsigned>(eid), "MS", timeout.count(),
                    "DEFAULT", cxlmi_endpoint_get_timeout(endpoint.get()));
        thread = std::thread([this] { run(); });
    }

    ~Worker()
    {
        stop();
        thread.join();
    }

    Worker(const Worker&) = delete;
    Worker& operator=(const Worker&) = delete;

    void push(uint64_t id, std::function<int(cxlmi_endpoint*)> command)
    {
        {
            std::lock_guard lock(mutex);
            jobs.emplace_back(id, std::move(command));
        }
        cv.notify_one();
    }

    /** Drop the queued commands; the running one still finishes. */
    void stop()
    {
        {
            std::lock_guard lock(mutex);
            stopping = true;
            jobs.clear();
        }
        cv.notify_one();
    }

    bool exited() const { return exitedRun; }

  private:
    bool isStopping()
    {
        std::lock_guard lock(mutex);
        return stopping;
    }

    void run()
    {
        std::unique_lock lock(mutex);
        while (!stopping)
        {
            cv.wait(lock, [this] { return stopping || !jobs.empty(); });
            if (stopping)
                break;
            auto job = std::move(jobs.front());
            jobs.pop_front();

            // Do not hold the lock for up to the response timeout.
            lock.unlock();
            // Like pldmd: a device still starting up drops a request.
            // libcxlmi gives every send a new Message Tag.
            int rc = 0;
            for (uint8_t attempt = 0;; ++attempt)
            {
                errno = 0; // see cxlmi::toRc()
                rc = cxlmi::toRc(job.second(endpoint.get()));
                if (rc != -ETIMEDOUT || attempt >= numRetries || isStopping())
                    break;
            }
            completions.post(job.first, rc);
            lock.lock();
        }
        exitedRun = true;
    }

    cxlmi::Endpoint endpoint;
    Completions& completions;
    uint8_t numRetries;
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<std::pair<uint64_t, std::function<int(cxlmi_endpoint*)>>> jobs;
    bool stopping = false;
    std::atomic<bool> exitedRun = false; // run() returned
    std::thread thread;
};

void Handler::Completions::post(uint64_t id, int rc)
{
    {
        std::lock_guard lock(mutex);
        results.emplace_back(id, rc);
    }
    const uint64_t one = 1;
    if (::write(fd, &one, sizeof(one)) < 0)
        error("Failed to wake the event loop: {ERR}", "ERR",
              std::strerror(errno));
}

Handler::Handler(sdeventplus::Event& event,
                 std::chrono::milliseconds responseTimeout,
                 uint8_t numRetries) :
    responseTimeout(responseTimeout), numRetries(numRetries)
{
    completions.fd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    if (completions.fd < 0)
        throw std::system_error(errno, std::generic_category(), "eventfd");
    completionSource = std::make_unique<sdeventplus::source::IO>(
        event, completions.fd, EPOLLIN,
        [this](sdeventplus::source::IO&, int, uint32_t) { dispatch(); });
}

Handler::~Handler()
{
    // Join every worker before the completion queue goes away.
    workers.clear();
    retired.clear();
    completionSource.reset();
    ::close(completions.fd);
}

bool Handler::addEndpoint(Eid eid, NetworkId net)
{
    reap();
    if (workers.contains(eid))
        return true;
    try
    {
        workers.emplace(eid, std::make_unique<Worker>(eid, net, responseTimeout,
                                                      numRetries, completions));
    }
    catch (const std::exception& e)
    {
        error("EID {EID}: cannot open the CCI endpoint: {ERR}", "EID",
              static_cast<unsigned>(eid), "ERR", e.what());
        return false;
    }
    return true;
}

void Handler::removeEndpoint(Eid eid)
{
    if (auto it = workers.find(eid); it != workers.end())
    {
        // Joining would block the event loop until the command in flight
        // times out; let it finish on its own and join it later.
        it->second->stop();
        retired.push_back(std::move(it->second));
        workers.erase(it);
    }

    for (auto it = inFlight.begin(); it != inFlight.end();)
    {
        if (it->second.eid != eid)
        {
            ++it;
            continue;
        }
        auto done = std::move(it->second.done);
        it = inFlight.erase(it);
        done(-ECANCELED);
    }
    reap();
}

void Handler::submit(Eid eid, std::function<int(cxlmi_endpoint*)> run,
                     std::function<void(int rc)> done)
{
    const auto it = workers.find(eid);
    if (it == workers.end())
    {
        done(-ENODEV);
        return;
    }
    const uint64_t id = nextId++;
    inFlight.emplace(id, InFlight{eid, std::move(done)});
    it->second->push(id, std::move(run));
}

void Handler::dispatch()
{
    uint64_t count = 0;
    if (::read(completions.fd, &count, sizeof(count)) < 0 && errno != EAGAIN)
        error("Failed to read the completion eventfd: {ERR}", "ERR",
              std::strerror(errno));

    std::vector<std::pair<uint64_t, int>> results;
    {
        std::lock_guard lock(completions.mutex);
        results.swap(completions.results);
    }
    for (const auto& [id, rc] : results)
    {
        const auto it = inFlight.find(id);
        if (it == inFlight.end())
            continue; // cancelled: the endpoint was removed
        const Eid eid = it->second.eid;
        auto done = std::move(it->second.done);
        inFlight.erase(it);
        if (rc == -ETIMEDOUT && timeoutCb)
            timeoutCb(eid);
        done(rc);
    }
    reap();
}

void Handler::reap()
{
    std::erase_if(retired, [](const auto& w) { return w->exited(); });
}

} // namespace ccid::requester
