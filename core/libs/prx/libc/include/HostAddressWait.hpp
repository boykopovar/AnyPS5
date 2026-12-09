#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_HOSTADDRESSWAIT_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_HOSTADDRESSWAIT_HPP

#include <cstdint>

#ifdef _WIN32
namespace HostAddressWait {

extern "C" {

bool HostAddressWaitAvailable_nid_no_patch() noexcept;
bool HostAddressWait_nid_no_patch(const volatile std::uint32_t* word, std::uint32_t value) noexcept;
void HostAddressWakeOne_nid_no_patch(volatile std::uint32_t* word) noexcept;
void HostAddressWakeAll_nid_no_patch(volatile std::uint32_t* word) noexcept;

}

}
#endif

#endif
