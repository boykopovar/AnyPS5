#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_HOSTTHREAD_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_HOSTTHREAD_HPP

#include <functional>
#include <memory>
#include <system_error>
#include <thread>
#include <stop_token>
#include <tuple>
#include <type_traits>
#include <utility>

#ifdef __MINGW32__
#include <pthread.h>
#endif

#if defined(__SSE__) || defined(_M_X64) || (defined(_M_IX86_FP) && _M_IX86_FP >= 1)
#include <immintrin.h>
#define ANYPS5_HOST_HAS_MXCSR 1
#endif

namespace Libc {

inline void SetHostMxcsr() {
#ifdef ANYPS5_HOST_HAS_MXCSR
    _mm_setcsr(0x1f80u);
#endif
}

template<class Function, class... Arguments>
std::thread StartHostThread(Function&& function, Arguments&&... arguments) {
    return std::thread([task = std::decay_t<Function>(std::forward<Function>(function)), values = std::tuple<std::decay_t<Arguments>...>(std::forward<Arguments>(arguments)...)]() mutable {
        SetHostMxcsr();
        std::apply(std::move(task), std::move(values));
    });
}

template<class Function, class... Arguments>
void StartDetachedHostThread(Function&& function, Arguments&&... arguments) {
#ifdef __MINGW32__
    auto run = [task = std::decay_t<Function>(std::forward<Function>(function)), values = std::tuple<std::decay_t<Arguments>...>(std::forward<Arguments>(arguments)...)]() mutable {
        SetHostMxcsr();
        std::apply(std::move(task), std::move(values));
    };
    using Run = decltype(run);
    auto owned = std::make_unique<Run>(std::move(run));
    pthread_attr_t attributes;
    int result = pthread_attr_init(&attributes);
    if (result == 0) {
        result = pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
        pthread_t thread;
        if (result == 0) {
            result = pthread_create(&thread, &attributes, [](void* argument) noexcept -> void* {
                const std::unique_ptr<Run> started(static_cast<Run*>(argument));
                (*started)();
                return nullptr;
            }, owned.get());
        }
        pthread_attr_destroy(&attributes);
    }
    if (result != 0) throw std::system_error(result, std::generic_category(), "Starting a detached host thread");
    static_cast<void>(owned.release());
#else
    StartHostThread(std::forward<Function>(function), std::forward<Arguments>(arguments)...).detach();
#endif
}

template<class Function, class... Arguments>
std::jthread StartHostJThread(Function&& function, Arguments&&... arguments) {
    return std::jthread([task = std::decay_t<Function>(std::forward<Function>(function)), values = std::tuple<std::decay_t<Arguments>...>(std::forward<Arguments>(arguments)...)](std::stop_token token) mutable {
        SetHostMxcsr();
        if constexpr (std::is_invocable_v<std::decay_t<Function>, std::stop_token, std::decay_t<Arguments>...>) {
            std::apply(std::move(task), std::tuple_cat(std::tuple<std::stop_token>(std::move(token)), std::move(values)));
        } else {
            std::apply(std::move(task), std::move(values));
        }
    });
}

}

#endif