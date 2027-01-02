#ifndef CORE_LIBS_PRX_LIBC_INCLUDE_GUESTSTACKS_HPP
#define CORE_LIBS_PRX_LIBC_INCLUDE_GUESTSTACKS_HPP

#include "prx/libc/include/general/VabiMacros.hpp"
#include <cstddef>
#include <cstdint>

namespace GuestStacks {

extern "C" {

void GuestStackRegister_nid_no_patch(const void* pointer, std::size_t bytes);
bool GuestStackWritable_nid_no_patch(const void* pointer, std::size_t bytes);
void APS5_VABI GuestStackSwitch_nid_no_patch(std::uintptr_t stackPointer);
#ifdef _WIN32
[[noreturn]] void APS5_VABI EnterGuestMainStack_nid_no_patch(void* arguments, void (APS5_VABI* entry)(void*));
[[noreturn]] void APS5_VABI EnterHostStack_nid_no_patch(void* allocation, std::size_t bytes, void* arguments, void (APS5_VABI* entry)(void*));
#endif

}

}

#endif
