#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_HOSTFAULT_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_HOSTFAULT_HPP

#ifdef _WIN32
using LibcHostFaultHandler = bool (*)(void* exceptionPointers) noexcept;

extern "C" void LibcSetHostFaultHandler_nid_no_patch(LibcHostFaultHandler handler) noexcept;
#elif defined(__linux__) && defined(__x86_64__)
extern "C" bool LibcTryEmulateMonitorx_nid_no_patch(const void* siginfo, void* context) noexcept;
#endif

#endif
