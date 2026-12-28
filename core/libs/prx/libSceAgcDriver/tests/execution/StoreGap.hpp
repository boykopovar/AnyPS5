#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_EXECUTION_STOREGAP_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_EXECUTION_STOREGAP_HPP

#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Draw.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Texture.hpp"
#include <cstddef>
#include <cstdint>
#include <exception>
#include <functional>
#include <thread>
#include <utility>

namespace StoreGap {

inline std::uint64_t Address = 0;
inline std::function<void()> Work;
inline std::exception_ptr Failure;

inline void Run(std::uint64_t address, std::size_t) {
    if (address != Address || !Work || AgcDriver::GuestMemory::GpuMutex().HeldByThisThread()) return;
    std::thread([work = std::exchange(Work, nullptr)] {
        try {
            work();
        } catch (...) {
            Failure = std::current_exception();
        }
    }).join();
}

inline void Reset() {
    AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(nullptr);
    Work = nullptr;
    Failure = nullptr;
}

inline void Around(std::uint64_t address, const std::function<void()>& work, const std::function<void()>& store) {
    Address = address;
    Work = work;
    AgcDriver::Graphics::StorageTexture::SetFlushingCheckHookForTest(&Run);
    store();
    const bool ran = !Work;
    const auto failure = Failure;
    Reset();
    if (failure) std::rethrow_exception(failure);
    AgcDriver::Graphics::Require(ran, "nothing ran while the store had given its locks back");
}

}

#endif
