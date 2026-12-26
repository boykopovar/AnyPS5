#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_LABELDEMAND_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_LABELDEMAND_HPP

#include <cstddef>
#include <cstdint>

namespace AgcDriver::Graphics {

struct Context;
class Recorder;

namespace LabelDemand {

bool Enabled();
bool Arm(const Context& context, std::uint64_t address, std::size_t bytes);
bool Owns(std::uintptr_t begin, std::uintptr_t end);
void ConfirmCovered(std::uint64_t address);
bool NoteImage(std::uintptr_t begin, std::uintptr_t end);
void Resolve(std::uintptr_t begin, std::uintptr_t end);
void Resolved(std::uintptr_t begin, std::uintptr_t end);
void ReleaseSubmitted(const Recorder& recorder);
void ReleaseAll();
std::size_t Armed();
void SetResolveHookForTest(void (*hook)());
bool StillClosed();
void NoteDeadline();

}

}

#endif
