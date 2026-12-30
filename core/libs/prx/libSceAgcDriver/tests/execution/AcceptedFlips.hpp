#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_ACCEPTEDFLIPS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_TESTS_ACCEPTEDFLIPS_HPP

#include "prx/libSceAgcDriver/Execution/include/Driver.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Recorder.hpp"
#include "prx/libSceAgcDriver/Submit/include/Dcb.hpp"
#include <array>
#include <cstdint>
#include <exception>
#include <memory>

class AcceptedFlipRequest final : public AgcDriver::IFlipRequest {
public:
    void GpuReady(const std::shared_ptr<AgcDriver::FrameTiming>&) override {}
    void Fail(std::exception_ptr) noexcept override {}
};

class AcceptedFlips final : public AgcDriver::IVideoOutput {
public:
    std::shared_ptr<AgcDriver::IFlipRequest> Reserve(const AgcDriver::FlipInfo&) override { return std::make_shared<AcceptedFlipRequest>(); }
    void Fail(std::exception_ptr) noexcept override {}
};

inline constexpr int AcceptedFlipsHandle = 1;

inline void RegisterAcceptedFlips() {
    AgcDriverRegisterVideoOutput_nid_postfix(AcceptedFlipsHandle, std::make_shared<AcceptedFlips>());
}

inline void Flip() {
    std::array<std::uint32_t, 6> words{AgcDriver::FlipPacketHeader, AcceptedFlipsHandle, 0xfffffffeu, 1, 0, 0};
    Packet packet{words.data(), static_cast<std::uint32_t>(words.size()), 0, {}};
    AgcDriver::Graphics::Require(sceAgcDriverSubmitDcb(&packet) == 0, "flip submission failed");
    AgcDriverWaitIdle_nid_postfix();
}

#endif
