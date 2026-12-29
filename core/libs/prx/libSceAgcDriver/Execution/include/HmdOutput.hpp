#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HMDOUTPUT_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_HMDOUTPUT_HPP

#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include <cstdint>
#include <functional>

namespace AgcDriver::Hmd {

inline constexpr std::uint32_t MaxBuffers = 16;

inline constexpr float TanOut = 1.84177089f;
inline constexpr float TanIn = 0.947190642f;
inline constexpr float TanTop = 1.32898104f;
inline constexpr float TanBottom = 1.32898104f;

struct Region {
    std::int32_t sourceLeft;
    std::int32_t sourceRight;
    std::int32_t targetWidth;

    bool operator==(const Region&) const = default;
};

Region RegionOf(std::uint32_t eye, bool monoscopic, std::uint32_t width, std::uint32_t targetWidth);

void SetMonoscopic(bool enabled);
bool Monoscopic();

bool RegisterBuffer(std::uint32_t index, const DisplayBuffer& buffer);
void UnregisterBuffer(std::uint32_t index);
bool Submit(std::uint32_t index);
void SetSession(bool running);
void SetVrMode(bool enabled);
bool Show(const std::function<bool(const DisplayBuffer&)>& copy);
void WaitUnused();

}

extern "C" bool AgcDriverHmdRegisterBuffer_nid_no_patch(std::uint32_t index, const AgcDriver::DisplayBuffer* buffer);
extern "C" void AgcDriverHmdUnregisterBuffer_nid_no_patch(std::uint32_t index);
extern "C" bool AgcDriverHmdSubmit_nid_no_patch(std::uint32_t index);
extern "C" void AgcDriverHmdSetVrMode_nid_no_patch(bool enabled);
extern "C" void AgcDriverHmdWaitUnused_nid_no_patch();
extern "C" void AgcDriverHmdSetMonoscopic_nid_no_patch(bool enabled);

#endif
