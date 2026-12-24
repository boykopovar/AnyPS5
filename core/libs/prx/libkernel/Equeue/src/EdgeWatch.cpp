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

bool Watch::TakeEdge() {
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

bool Watch::TakeEdge() {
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
    std::atomic<std::uint64_t> read{0};
    std::atomic<std::uint64_t> refusedWrites{0};
};

namespace {

std::atomic<std::size_t> g_watchedPipeCount{0};
std::mutex g_watchedPipesMutex;
std::map<std::int64_t, std::weak_ptr<PipeTraffic>> g_watchedPipes;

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

std::shared_ptr<PipeTraffic> WatchPipe(int descriptor) {
    std::int64_t identity = 0;
    if (!PipeIdentity(descriptor, identity)) {
        throw std::runtime_error("kevent: EV_CLEAR: identifying pipe descriptor " + std::to_string(descriptor) + " failed");
    }
    std::lock_guard lock(g_watchedPipesMutex);
    std::erase_if(g_watchedPipes, [](const auto& entry) { return entry.second.expired(); });
    auto traffic = g_watchedPipes[identity].lock();
    if (!traffic) {
        traffic = std::make_shared<PipeTraffic>();
        g_watchedPipes[identity] = traffic;
    }
    return traffic;
}

}

void NotePipeTransfer(int descriptor, bool write, std::size_t requested, std::int64_t moved) {
    if (g_watchedPipeCount.load() == 0 || (!write && moved <= 0) || (write && moved == static_cast<std::int64_t>(requested))) {
        return;
    }
    const int savedErrno = errno;
    const auto savedHostErrno = _doserrno;
    std::int64_t identity = 0;
    if (PipeIdentity(descriptor, identity)) {
        std::lock_guard lock(g_watchedPipesMutex);
        const auto found = g_watchedPipes.find(identity);
        if (const auto traffic = found == g_watchedPipes.end() ? nullptr : found->second.lock()) {
            if (write) {
                traffic->refusedWrites.fetch_add(1);
            } else {
                traffic->read.fetch_add(static_cast<std::uint64_t>(moved));
            }
        }
    }
    _doserrno = savedHostErrno;
    errno = savedErrno;
}

std::shared_ptr<Watch> Watch::Open(std::intptr_t, std::intptr_t guestDescriptor, bool write) {
    auto watch = std::make_shared<Watch>(std::numeric_limits<int>::max());
    watch->m_guestDescriptor = static_cast<int>(guestDescriptor);
    watch->m_writeInterest = write;
    if (!GuestSockets::IsOpen(watch->m_guestDescriptor)) {
        watch->m_pipe = WatchPipe(watch->m_guestDescriptor);
        g_watchedPipeCount.fetch_add(1);
    }
    return watch;
}

Watch::~Watch() {
    if (m_pipe) {
        g_watchedPipeCount.fetch_sub(1);
    }
}

GuestSockets::Traffic Watch::Measure() const {
    GuestSockets::Traffic traffic{};
    if (!m_pipe) {
        GuestSockets::MeasureTraffic(m_guestDescriptor, m_writeInterest, traffic);
        return traffic;
    }
    traffic.arrived = m_pipe->read.load();
    traffic.refusedSends = m_pipe->refusedWrites.load();
    std::int64_t unread = 0;
    bool eof = false;
    if (!m_writeInterest && GuestSockets::PipeReadState(m_guestDescriptor, &unread, &eof)) {
        traffic.arrived += static_cast<std::uint64_t>(unread);
    }
    return traffic;
}

bool Watch::TakeEdge() {
    std::int64_t data = 0;
    bool eof = false;
    if (!GuestSockets::Ready(m_guestDescriptor, m_writeInterest, &data, &eof)) {
        m_wasReady = false;
        m_sawEof = false;
        return false;
    }
    auto traffic = Measure();
    const bool resized = traffic.unsizedReceives != m_seen.unsizedReceives;
    const bool moved = resized || traffic.arrived > m_seen.arrived || traffic.refusedSends != m_seen.refusedSends;
    const bool edge = eof ? !m_sawEof : !m_wasReady || moved;
    if (!resized) {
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

bool Watch::TakeEdge() {
    return false;
}

#endif

}
