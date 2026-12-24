#include "prx/libkernel/Equeue/include/EdgeWatch.hpp"
#include "prx/libc/include/General.hpp"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>
#include <string>

#ifdef __linux__
#include <sys/epoll.h>
#include <unistd.h>
#elif defined(__APPLE__)
#include <fcntl.h>
#include <sys/event.h>
#include <unistd.h>
#endif

#if defined(_WIN32)
#include <windows.h>
#include <cstdlib>
#include "prx/libc/include/WindowsDescriptor.hpp"
#endif

namespace EdgeWatch {

#ifdef __linux__

std::shared_ptr<Watch> Watch::Open(std::intptr_t hostDescriptor, std::intptr_t, bool write) {
    auto watch = std::make_shared<Watch>(-1);
    const int descriptor = ::epoll_create1(EPOLL_CLOEXEC);
    if (descriptor < 0) {
        throw std::runtime_error("kevent: EV_CLEAR: epoll_create1 failed, host errno " + std::to_string(errno));
    }
    watch->m_descriptor = descriptor;
    epoll_event interest{};
    interest.events = EPOLLET | (write ? EPOLLOUT : (EPOLLIN | EPOLLRDHUP));
    if (::epoll_ctl(descriptor, EPOLL_CTL_ADD, static_cast<int>(hostDescriptor), &interest) != 0) {
        throw std::runtime_error("kevent: EV_CLEAR: watching host descriptor " + std::to_string(hostDescriptor) + " failed, host errno " + std::to_string(errno));
    }
    return watch;
}

Watch::~Watch() {
    if (m_descriptor >= 0) ::close(m_descriptor);
}

std::optional<bool> Watch::TakeEdge() {
    epoll_event ready{};
    const int result = ::epoll_wait(m_descriptor, &ready, 1, 0);
    if (result < 0) {
        throw std::runtime_error("kevent: EV_CLEAR: retrieving host event failed, host errno " + std::to_string(errno));
    }
    return result > 0;
}

#elif defined(__APPLE__)

std::shared_ptr<Watch> Watch::Open(std::intptr_t hostDescriptor, std::intptr_t, bool write) {
    auto watch = std::make_shared<Watch>(-1);
    const int descriptor = ::kqueue();
    if (descriptor < 0) {
        throw std::runtime_error("kevent: EV_CLEAR: kqueue failed, host errno " + std::to_string(errno));
    }
    watch->m_descriptor = descriptor;
    if (::fcntl(descriptor, F_SETFD, FD_CLOEXEC) != 0) {
        throw std::runtime_error("kevent: EV_CLEAR: setting close-on-exec failed, host errno " + std::to_string(errno));
    }
    struct kevent interest{};
    EV_SET(&interest, static_cast<std::uintptr_t>(hostDescriptor), write ? EVFILT_WRITE : EVFILT_READ, EV_ADD | EV_CLEAR, 0, 0, nullptr);
    if (::kevent(descriptor, &interest, 1, nullptr, 0, nullptr) != 0) {
        throw std::runtime_error("kevent: EV_CLEAR: watching host descriptor " + std::to_string(hostDescriptor) + " failed, host errno " + std::to_string(errno));
    }
    return watch;
}

Watch::~Watch() {
    if (m_descriptor >= 0) ::close(m_descriptor);
}

std::optional<bool> Watch::TakeEdge() {
    struct kevent ready{};
    const timespec timeout{};
    int result;
    do {
        result = ::kevent(m_descriptor, nullptr, 0, &ready, 1, &timeout);
    } while (result < 0 && errno == EINTR);
    if (result < 0) {
        throw std::runtime_error("kevent: EV_CLEAR: retrieving host event failed, host errno " + std::to_string(errno));
    }
    return result > 0;
}

#elif defined(_WIN32)

struct PipeTraffic {
    ArrivalCount arrivals;
    std::atomic<std::uint64_t> refusedWrites{0};
};

namespace {

std::atomic<std::size_t> g_watchedPipeCount{0};
std::mutex g_watchedPipesMutex;
std::map<std::int64_t, std::weak_ptr<PipeTraffic>> g_watchedPipes;
std::atomic<void (*)()> g_raceHook{nullptr};
constexpr std::chrono::milliseconds SettleLimit{20};

bool PipeIdentity(int descriptor, std::int64_t& identity) {
    struct IoStatus {
        std::uintptr_t status;
        std::uintptr_t information;
    };
    using QueryInformationFile = LONG(NTAPI*)(HANDLE, IoStatus*, void*, ULONG, int);
    constexpr int fileInternalInformation = 6;
    const HANDLE handle = WindowsDescriptorHandle_nid_no_patch(descriptor);
    if (handle == INVALID_HANDLE_VALUE || ::GetFileType(handle) != FILE_TYPE_PIPE) {
        return false;
    }
    static const auto query = reinterpret_cast<QueryInformationFile>(
        reinterpret_cast<void*>(::GetProcAddress(::GetModuleHandleW(L"ntdll.dll"), "NtQueryInformationFile")));
    IoStatus status{};
    return query != nullptr && query(handle, &status, &identity, sizeof(identity), fileInternalInformation) >= 0;
}

std::shared_ptr<PipeTraffic> WatchPipe(std::int64_t identity) {
    std::lock_guard lock(g_watchedPipesMutex);
    std::erase_if(g_watchedPipes, [](const auto& entry) { return entry.second.expired(); });
    auto traffic = g_watchedPipes[identity].lock();
    if (!traffic) {
        traffic = std::make_shared<PipeTraffic>();
        g_watchedPipes[identity] = traffic;
    }
    return traffic;
}

std::shared_ptr<PipeTraffic> WatchedTraffic(int descriptor) {
    if (g_watchedPipeCount.load() == 0) {
        return nullptr;
    }
    const int savedErrno = errno;
    const auto savedHostErrno = _doserrno;
    std::shared_ptr<PipeTraffic> traffic;
    std::int64_t identity = 0;
    if (PipeIdentity(descriptor, identity)) {
        std::lock_guard lock(g_watchedPipesMutex);
        if (const auto found = g_watchedPipes.find(identity); found != g_watchedPipes.end()) {
            traffic = found->second.lock();
        }
    }
    _doserrno = savedHostErrno;
    errno = savedErrno;
    return traffic;
}

}

void RunRaceHook() {
    if (const auto hook = g_raceHook.load()) {
        hook();
    }
}

PipeTransfer::PipeTransfer(int descriptor, bool write) : m_descriptor(descriptor), m_write(write), m_traffic(WatchedTraffic(descriptor)) {
    if (m_traffic && !write) {
        m_transfer.emplace(m_traffic->arrivals);
    }
}

void PipeTransfer::Moved(std::size_t requested, std::int64_t moved) {
    if (m_write ? moved == static_cast<std::int64_t>(requested) : moved <= 0) {
        return;
    }
    if (!m_traffic) {
        m_traffic = WatchedTraffic(m_descriptor);
    }
    if (!m_traffic) {
        return;
    }
    if (m_write) {
        m_traffic->refusedWrites.fetch_add(1);
        return;
    }
    RunRaceHook();
    if (!m_transfer) {
        m_transfer.emplace(m_traffic->arrivals);
    }
    m_transfer->Took(static_cast<std::uint64_t>(moved));
}

std::shared_ptr<Watch> Watch::Open(std::intptr_t, std::intptr_t guestDescriptor, bool write) {
    auto watch = std::make_shared<Watch>(std::numeric_limits<int>::max());
    watch->m_guestDescriptor = static_cast<int>(guestDescriptor);
    watch->m_writeInterest = write;
    if (!GuestSockets::IsOpen(watch->m_guestDescriptor)) {
        RunRaceHook();
        if (!PipeIdentity(watch->m_guestDescriptor, watch->m_pipeIdentity)) {
            return nullptr;
        }
        watch->m_pipe = WatchPipe(watch->m_pipeIdentity);
        g_watchedPipeCount.fetch_add(1);
        RunRaceHook();
    }
    return watch;
}

Watch::~Watch() {
    if (m_pipe) {
        g_watchedPipeCount.fetch_sub(1);
    }
}

bool Watch::Replaced() const {
    if (!m_pipe) {
        return !GuestSockets::IsOpen(m_guestDescriptor);
    }
    std::int64_t identity = 0;
    return !PipeIdentity(m_guestDescriptor, identity) || identity != m_pipeIdentity;
}

GuestSockets::Traffic Watch::Measure() const {
    GuestSockets::Traffic traffic{};
    if (!m_pipe) {
        GuestSockets::MeasureTraffic(m_guestDescriptor, m_writeInterest, traffic);
        return traffic;
    }
    if (m_writeInterest) {
        traffic.arrived = m_pipe->arrivals.Taken();
        traffic.refusedSends = m_pipe->refusedWrites.load();
        return traffic;
    }
    traffic.settled = m_pipe->arrivals.Measure([this] {
        std::int64_t unread = 0;
        bool eof = false;
        GuestSockets::PipeReadState(m_guestDescriptor, &unread, &eof);
        return static_cast<std::uint64_t>(unread);
    }, traffic.arrived);
    return traffic;
}

std::optional<bool> Watch::TakeEdge() {
    std::int64_t data = 0;
    bool eof = false;
    if (!GuestSockets::Ready(m_guestDescriptor, m_writeInterest, &data, &eof)) {
        m_wasReady = false;
        m_sawEof = false;
        m_unsettledSince.reset();
        m_seen = {};
        return false;
    }
    if (m_pipe && Replaced()) {
        return std::nullopt;
    }
    auto traffic = Measure();
    if (!traffic.settled && m_wasReady && !eof) {
        const auto now = std::chrono::steady_clock::now();
        if (!m_unsettledSince) {
            m_unsettledSince = now;
        }
        if (now - *m_unsettledSince < SettleLimit) {
            return std::nullopt;
        }
    }
    m_unsettledSince.reset();
    const bool resized = traffic.unsizedReceives != m_seen.unsizedReceives;
    const bool moved = resized || traffic.arrived > m_seen.arrived || traffic.refusedSends != m_seen.refusedSends;
    const bool edge = eof ? !m_sawEof : !m_wasReady || moved;
    if (!resized && !traffic.settled) {
        traffic.arrived = std::max(traffic.arrived, m_seen.arrived);
    }
    m_seen = traffic;
    m_wasReady = true;
    m_sawEof = m_sawEof || eof;
    return edge;
}

#else

std::shared_ptr<Watch> Watch::Open(std::intptr_t, std::intptr_t, bool) {
    NotImplemented_nid_no_patch("kevent: EV_CLEAR on a socket or a pipe on this host");
    return nullptr;
}

Watch::~Watch() = default;

std::optional<bool> Watch::TakeEdge() {
    return false;
}

#endif

}

#ifdef _WIN32
extern "C" void EdgeWatchRaceForTests_nid_no_patch(void (*hook)()) {
    EdgeWatch::g_raceHook.store(hook);
}
#endif
