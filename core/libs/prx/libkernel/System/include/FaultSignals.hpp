#ifndef CORE_LIBS_PRX_LIBKERNEL_SYSTEM_FAULTSIGNALS_HPP
#define CORE_LIBS_PRX_LIBKERNEL_SYSTEM_FAULTSIGNALS_HPP

#include <cstdint>

extern "C" void RaiseBrokenPipeSignal_nid_no_patch();
bool SiginfoFaultHandlerInstalled(int guest);
bool PlainFaultHandlerInstalled(int guest);
void RunSiginfoFaultHandler(int guest, std::int32_t code, std::uintptr_t address, std::uint32_t trap, void* ucontext);
void InstallSiginfoFaultDelivery(int guest, void (*dispatcher)(int));
#ifdef __linux__
void InstallPastObjectDelivery();
#endif

#endif
