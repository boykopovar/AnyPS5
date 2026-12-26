#ifndef CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EDGEWATCH_HPP
#define CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EDGEWATCH_HPP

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

class PipeRead {
public:
    explicit PipeRead(int descriptor);
    PipeRead(const PipeRead&) = delete;
    PipeRead& operator=(const PipeRead&) = delete;

    void Took(std::int64_t bytes);

private:
    int m_descriptor;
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

    std::weak_ptr<const void> m_socket;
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
