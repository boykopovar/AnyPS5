#ifndef CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EDGEWATCH_HPP
#define CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EDGEWATCH_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#ifdef _WIN32
#include <chrono>
#include "prx/libkernel/Equeue/include/ArrivalCount.hpp"
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#endif

namespace EdgeWatch {

#ifdef _WIN32
struct PipeTraffic;
void RunRaceHook();

class PipeTransfer {
public:
    PipeTransfer(int descriptor, bool write);
    PipeTransfer(const PipeTransfer&) = delete;
    PipeTransfer& operator=(const PipeTransfer&) = delete;

    void Moved(std::size_t requested, std::int64_t moved);

private:
    int m_descriptor;
    bool m_write;
    std::shared_ptr<PipeTraffic> m_traffic;
    std::optional<ArrivalCount::Transfer> m_transfer;
};
#endif

class Watch {
public:
    static std::shared_ptr<Watch> Open(std::intptr_t hostDescriptor, std::intptr_t guestDescriptor, bool write);

    explicit Watch(int descriptor) : m_descriptor(descriptor) {}
    ~Watch();
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;

    std::optional<bool> TakeEdge();
#ifdef _WIN32
    bool Replaced() const;
#endif
    int Descriptor() const { return m_descriptor; }

    bool armed = true;

private:
#ifdef _WIN32
    GuestSockets::Traffic Measure() const;

    std::shared_ptr<PipeTraffic> m_pipe;
    std::int64_t m_pipeIdentity = 0;
    GuestSockets::Traffic m_seen;
    std::optional<std::chrono::steady_clock::time_point> m_unsettledSince;
    int m_guestDescriptor = -1;
    bool m_writeInterest = false;
    bool m_wasReady = false;
    bool m_sawEof = false;
#endif
    int m_descriptor;
};

}

#ifdef _WIN32
extern "C" void EdgeWatchRaceForTests_nid_no_patch(void (*hook)());
#endif

#endif
