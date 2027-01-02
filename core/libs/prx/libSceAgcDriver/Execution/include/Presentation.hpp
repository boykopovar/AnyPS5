#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PRESENTATION_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_PRESENTATION_HPP

#define VK_NO_PROTOTYPES
#include <vulkan/vulkan.h>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <span>
#include <memory>
#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"

struct ImeKeyboardView;
struct ModalDialogView;

namespace AgcDriver {

class FrameTiming;

struct PresentationWindow {
    void* context;
    std::span<const char* const> extensions;
    VkSurfaceKHR (*createSurface)(void* context, VkInstance instance);
    void (*getDrawableSize)(void* context, std::uint32_t* width, std::uint32_t* height);
    std::uint32_t width;
    std::uint32_t height;
    std::shared_ptr<FrameTiming> timing;
};

}

extern "C" void AgcDriverAttachWindow_nid_postfix(const AgcDriver::PresentationWindow& window);
extern "C" void AgcDriverPresentClear_nid_postfix(const AgcDriver::PresentationWindow& window, bool opaque, const AgcDriver::DisplayBuffer* plane, void (*gpuReady)(void*), void* context);
extern "C" void AgcDriverPresentBuffer_nid_postfix(const AgcDriver::PresentationWindow& window, const AgcDriver::DisplayBuffer& buffer, const AgcDriver::DisplayBuffer* plane, void (*gpuReady)(void*), void* context);
extern "C" void AgcDriverReleaseWindow_nid_postfix(void* window);
extern "C" void AgcDriverTogglePerformanceOverlay_nid_postfix();
extern "C" bool AgcDriverShaderPreparationPending_nid_no_patch(bool& pending);
extern "C" void AgcDriverSetSystemOverlay_nid_postfix(const ImeKeyboardView* view);
extern "C" void AgcDriverDialogEventsDrained_nid_postfix();
extern "C" std::uint64_t AgcDriverHitTestDialog_nid_postfix(std::uint32_t x, std::uint32_t y, std::uint32_t width, std::uint32_t height, std::int64_t eventTimeMs, std::size_t& index);
extern "C" void AgcDriverSetSystemDialog_nid_postfix(const ModalDialogView* view);
extern "C" void AgcDriverReportFailure_nid_postfix(std::exception_ptr error);

#endif
