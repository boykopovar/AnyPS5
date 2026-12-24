#ifndef CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EDGEWATCH_HPP
#define CORE_LIBS_PRX_LIBKERNEL_EQUEUE_EDGEWATCH_HPP

#include <cstddef>
#include <cstdint>
#include <memory>
#ifdef _WIN32
#include "prx/libkernel/Socket/include/SocketRuntime.hpp"
#endif

namespace EdgeWatch {

#ifdef _WIN32
struct PipeTraffic;
void NotePipeTransfer(int descriptor, bool write, std::size_t requested, std::int64_t moved);
#endif

class Watch {
public:
    static std::shared_ptr<Watch> Open(std::intptr_t hostDescriptor, std::intptr_t guestDescriptor, bool write);

    explicit Watch(int descriptor) : m_descriptor(descriptor) {}
    ~Watch();
    Watch(const Watch&) = delete;
    Watch& operator=(const Watch&) = delete;

    bool TakeEdge();
    int Descriptor() const { return m_descriptor; }

    bool armed = true;

private:
#ifdef _WIN32
    GuestSockets::Traffic Measure() const;

    std::shared_ptr<PipeTraffic> m_pipe;
    GuestSockets::Traffic m_seen;
    int m_guestDescriptor = -1;
    bool m_writeInterest = false;
    bool m_wasReady = false;
    bool m_sawEof = false;
#endif
    int m_descriptor;
};

}

#endif
