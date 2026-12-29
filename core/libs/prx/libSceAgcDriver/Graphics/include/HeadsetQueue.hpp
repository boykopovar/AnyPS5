#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_HEADSETQUEUE_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_HEADSETQUEUE_HPP

#include <mutex>

namespace AgcDriver::Graphics {

inline std::mutex& HeadsetQueueMutex() {
    static std::mutex mutex;
    return mutex;
}

}

#endif
