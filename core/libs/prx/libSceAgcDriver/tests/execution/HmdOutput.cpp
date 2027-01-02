#include "prx/libSceAgcDriver/Execution/include/HmdOutput.hpp"
#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VulkanDevice.hpp"
#include "prx/libSceAgcDriver/Graphics/include/Resources.hpp"
#include "prx/libc/include/GuestAllocations.hpp"
#include "VulkanTestDevice.hpp"
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <mutex>
#include <string>
#include <vector>

namespace AgcDriver {

struct VulkanDeviceTestAccess {
    static Graphics::Context ContextOf(const VulkanDevice& device) { return device.graphicsContext(); }
};

}

namespace {

using AgcDriver::DisplayBuffer;
using AgcDriver::Graphics::Require;
namespace Hmd = AgcDriver::Hmd;

constexpr std::uint64_t Bgra8 = 0x8000000000000000ull;
constexpr std::uint32_t Width = 257;
constexpr std::uint32_t Height = 256;
constexpr std::uint32_t Half = Width / 2;
constexpr std::size_t BlockBytes = 1024u * 1024u;
constexpr std::uint32_t Red = 0xffff0000u;
constexpr std::uint32_t Yellow = 0xff806000u;
constexpr std::uint32_t Green = 0xff00ff00u;
constexpr std::uint32_t Blue = 0xff204080u;
constexpr std::uint32_t White = 0xffffffffu;
constexpr std::uint32_t Cleared = 0u;
constexpr std::array<VkExtent2D, 2> Extents{VkExtent2D{96, 48}, VkExtent2D{64, 80}};

class GuestBlock {
public:
    GuestBlock() {
#ifdef _WIN32
        block = static_cast<std::uint8_t*>(VirtualAlloc(nullptr, BlockBytes, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
#else
        block = static_cast<std::uint8_t*>(std::aligned_alloc(65536, BlockBytes));
#endif
        Require(block != nullptr, "headset output: cannot allocate the guest block");
        GuestAllocations::Mutation().Add(block, BlockBytes, true, true, true);
    }

    ~GuestBlock() {
        GuestAllocations::Mutation().Remove(block);
#ifdef _WIN32
        VirtualFree(block, 0, MEM_RELEASE);
#else
        std::free(block);
#endif
    }

    GuestBlock(const GuestBlock&) = delete;
    GuestBlock& operator=(const GuestBlock&) = delete;

    std::uint8_t* Data() { return block; }

private:
    std::uint8_t* block = nullptr;
};

void RegionTests() {
    Require(Hmd::RegionOf(0, false, 4000, 2000) == Hmd::Region{0, 2000, 2000}, "the left eye does not show the left half");
    Require(Hmd::RegionOf(1, false, 4000, 1800) == Hmd::Region{2000, 4000, 1800}, "the right eye does not show the right half");
    Require(Hmd::RegionOf(0, false, 4001, 2000) == Hmd::Region{0, 2000, 2000}, "an odd width moves the left eye");
    Require(Hmd::RegionOf(1, false, 4001, 2000) == Hmd::Region{2000, 4000, 2000}, "an odd width moves the right eye");
    Require(Hmd::RegionOf(0, true, 4000, 2000) == Hmd::Region{0, 2000, 2000}, "the left eye of a monoscopic picture is not the left half");
    Require(Hmd::RegionOf(1, true, 4000, 2000) == Hmd::Region{642, 2000, 1358}, "the right eye of a monoscopic picture is not the shifted left half");
    Require(Hmd::RegionOf(1, true, 4001, 1000) == Hmd::Region{642, 2000, 679}, "an odd width moves the right eye of a monoscopic picture");
}

std::uint64_t Shown() {
    std::uint64_t address = 0;
    const auto shown = Hmd::Show([&](const DisplayBuffer& buffer) {
        address = buffer.address;
        return true;
    });
    Require(shown.has_value() == (address != 0), "the result of the copy is not returned");
    return address;
}

bool SubmitAndFlip(std::uint32_t index) {
    static std::uint64_t frame = 100;
    ++frame;
    const bool accepted = Hmd::Submit(index, frame, nullptr);
    Hmd::Flip(static_cast<std::int32_t>(index), frame);
    return accepted;
}

void BufferTests() {
    const DisplayBuffer first{0x10000, Bgra8, 64, 64};
    const DisplayBuffer last{0x20000, Bgra8, 64, 64};
    Require(!SubmitAndFlip(0) && Shown() == 0, "an unregistered buffer is shown");
    Require(Hmd::RegisterBuffer(0, first) && Hmd::RegisterBuffer(Hmd::MaxBuffers - 1, last), "a buffer in range is refused");
    Require(!Hmd::RegisterBuffer(Hmd::MaxBuffers, first), "a buffer past the last slot is registered");
    Require(!SubmitAndFlip(0), "a buffer is accepted without a session");
    Hmd::SetVrMode(true);
    Require(!SubmitAndFlip(0), "a buffer is accepted with VR mode but no session");
    Hmd::SetVrMode(false);
    Hmd::SetSession(true);
    Require(!SubmitAndFlip(0), "a buffer is accepted with a session but no VR mode");
    Hmd::SetVrMode(true);
    Require(Shown() == 0, "a registered buffer is shown before it is submitted");
    Require(SubmitAndFlip(Hmd::MaxBuffers - 1) && Shown() == last.address, "the last slot is not shown");
    Require(!SubmitAndFlip(1) && !SubmitAndFlip(Hmd::MaxBuffers) && !SubmitAndFlip(0xffffffffu), "an unregistered buffer is accepted");
    Require(Shown() == last.address, "a refused buffer replaces the shown one");
    Hmd::UnregisterBuffer(0);
    Require(Shown() == last.address, "unregistering another buffer hides the shown one");
    Hmd::SetVrMode(false);
    Hmd::SetVrMode(true);
    Require(Shown() == 0 && SubmitAndFlip(Hmd::MaxBuffers - 1), "leaving VR mode keeps the buffer shown");
    Hmd::SetSession(false);
    Hmd::SetSession(true);
    Require(Shown() == 0, "a new session shows the buffer of the last one");
    Require(SubmitAndFlip(Hmd::MaxBuffers - 1) && Shown() == last.address, "a buffer cannot be shown in a new session");
    Hmd::UnregisterBuffer(Hmd::MaxBuffers - 1);
    Hmd::WaitUnused();
    Require(Shown() == 0 && !SubmitAndFlip(Hmd::MaxBuffers - 1), "an unregistered buffer stays shown");
}

void FrameTests() {
    const DisplayBuffer first{0x10000, Bgra8, 64, 64};
    const DisplayBuffer second{0x20000, Bgra8, 64, 64};
    Hmd::SetSession(true);
    Hmd::SetVrMode(true);
    Hmd::RegisterBuffer(0, first);
    Hmd::RegisterBuffer(1, second);
    AgcDriverHmdTrackHead_nid_no_patch(true);
    const float head[7] = {1.0f, 2.0f, 3.0f, 0.0f, 0.6f, 0.0f, 0.8f};
    Require(AgcDriverHmdSubmit_nid_no_patch(0, 7, head) && Shown() == 0 && !Hmd::Current(), "a frame is shown before it is flipped");
    Hmd::Flip(1, 7);
    Hmd::Flip(0, 8);
    Hmd::Flip(-1, 7);
    Require(Shown() == 0, "the flip of another buffer or frame shows a frame");
    AgcDriverHmdFlip_nid_no_patch(0, 7);
    const auto shown = Hmd::Current();
    Require(Shown() == first.address && shown && shown->head && shown->head->position[2] == 3.0f && shown->head->orientation[1] == 0.6f, "a flipped frame is not shown with its head pose");
    Require(Hmd::Current()->serial == shown->serial, "a shown frame changes without a flip");
    constexpr float invalid[7] = {};
    Require(AgcDriverHmdSubmit_nid_no_patch(1, 8, invalid) && AgcDriverHmdSubmit_nid_no_patch(0, 9, head) && Shown() == first.address, "a submitted frame replaces the shown one before its flip");
    Hmd::Flip(1, 8);
    Require(Shown() == second.address && !Hmd::Current()->head && Hmd::Current()->serial != shown->serial, "a frame without a valid head pose is not shown without one");
    Hmd::Flip(0, 9);
    Hmd::Flip(1, 8);
    Require(Shown() == first.address, "an older frame is shown again");
    const auto before = Hmd::Current()->serial;
    Hmd::RegisterBuffer(0, first);
    Require(Hmd::Current()->serial != before, "a changed buffer is not copied again");
    AgcDriverHmdTrackHead_nid_no_patch(false);
    Require(AgcDriverHmdSubmit_nid_no_patch(1, 10, head), "a frame is refused without head tracking");
    Hmd::Flip(1, 10);
    Require(Shown() == second.address && !Hmd::Current()->head, "a frame drawn without head tracking is placed in the world");
    Require(Hmd::Submit(0, 11, nullptr), "a frame without a pose is refused");
    Hmd::UnregisterBuffer(0);
    Hmd::RegisterBuffer(0, first);
    Hmd::Flip(0, 11);
    Require(Shown() == second.address, "a frame outlives the buffer it was submitted for");
    Hmd::UnregisterBuffer(0);
    Hmd::UnregisterBuffer(1);
    Hmd::SetVrMode(false);
    Hmd::SetSession(false);

    constexpr float s = 0.70710678f;
    const auto placed = Hmd::Combine({{1.0f, 2.0f, 3.0f}, {0.0f, s, 0.0f, s}}, {{0.5f, 0.25f, 0.0f}, {s, 0.0f, 0.0f, s}});
    const float expected[7] = {1.0f, 2.25f, 2.5f, 0.5f, 0.5f, -0.5f, 0.5f};
    for (int i = 0; i < 7; ++i) Require(std::abs((i < 3 ? placed.position[i] : placed.orientation[i - 3]) - expected[i]) < 1e-5f, "an eye is not placed relative to the head");
}

DisplayBuffer Prepare(std::uint8_t* memory) {
    const DisplayBuffer buffer{reinterpret_cast<std::uintptr_t>(memory), Bgra8, Width, Height};
    Require(AgcDriver::DisplayBufferSize(buffer) <= BlockBytes, "headset output: the eye buffer does not fit the guest block");
    for (std::uint32_t y = 0; y < Height; ++y) {
        for (std::uint32_t x = 0; x < Width; ++x) {
            const bool top = y < Height / 2;
            const auto texel = x < Half ? (top ? Red : Yellow) : x < 2 * Half ? (top ? Green : Blue) : White;
            std::memcpy(memory + AgcDriver::DisplayBufferOffset(buffer, x, y), &texel, sizeof(texel));
        }
    }
    AgcDriver::GuestMemory::BumpCollectEpoch();
    return buffer;
}

std::vector<std::uint32_t> Read(const AgcDriver::Graphics::Context& context, VkImage image, VkExtent2D extent, VkFormat format) {
    AgcDriver::Graphics::Buffer readback(context, std::size_t{extent.width} * extent.height * 4u, VK_BUFFER_USAGE_TRANSFER_DST_BIT);
    AgcDriver::Graphics::CommandBatch batch(context);
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    barrier.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
    context.Function<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(batch.Handle(), VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &barrier);
    VkBufferImageCopy region{};
    region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
    region.imageExtent = {extent.width, extent.height, 1};
    context.Function<PFN_vkCmdCopyImageToBuffer>("vkCmdCopyImageToBuffer")(batch.Handle(), image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback.Handle(), 1, &region);
    batch.SubmitAndWait();
    readback.Invalidate();
    std::vector<std::uint32_t> texels(std::size_t{extent.width} * extent.height);
    std::memcpy(texels.data(), readback.Bytes().data(), texels.size() * sizeof(std::uint32_t));
    if (format == VK_FORMAT_R8G8B8A8_UNORM || format == VK_FORMAT_R8G8B8A8_SRGB) {
        for (auto& texel : texels) texel = (texel & 0xff00ff00u) | (texel >> 16 & 0xffu) | (texel & 0xffu) << 16;
    }
    return texels;
}

void Expect(const std::vector<std::uint32_t>& texels, VkExtent2D extent, std::uint32_t left, std::uint32_t right, std::uint32_t top, std::uint32_t bottom, const std::string& what) {
    for (std::uint32_t y = 0; y < extent.height; ++y) {
        const auto middle = extent.height / 2;
        if (y + 2 > middle && y < middle + 2) continue;
        for (std::uint32_t x = left; x < right; ++x) {
            const auto texel = texels[std::size_t{y} * extent.width + x];
            const auto expected = y < middle ? top : bottom;
            if (texel == expected) continue;
            char message[160];
            std::snprintf(message, sizeof(message), ": texel %u,%u is %08x instead of %08x", x, y, texel, expected);
            throw std::runtime_error(what + message);
        }
    }
}

void InputTests() {
    Hmd::SetSession(true);
    float poses[21];
    AgcDriverHmdController controller{};
    Require(!AgcDriverHmdHeadPoses_nid_no_patch(poses) && !AgcDriverHmdController_nid_no_patch(0, &controller), "a new session has head or controller data");
    Require(Hmd::TakeHaptic(0) < 0.0f && !Hmd::TakeRecenter(), "a new session has a vibration or recenter request");
    Hmd::HeadPoses head{};
    head.eyes[1].position[0] = 0.25f;
    Hmd::SetHeadPoses(&head);
    controller.buttons = Hmd::ControllerMenu;
    Hmd::SetController(1, controller, false);
    Require(AgcDriverHmdHeadPoses_nid_no_patch(poses) && poses[14] == 0.25f, "the right eye's position is not at its place");
    AgcDriverHmdController read{};
    Require(!AgcDriverHmdController_nid_no_patch(0, &read) && !AgcDriverHmdController_nid_no_patch(2, &read), "a controller without data is reported");
    Require(AgcDriverHmdController_nid_no_patch(1, &read) && read.buttons == Hmd::ControllerMenu, "the right controller's buttons are lost");
    AgcDriverHmdHaptic_nid_no_patch(1, 0.5f);
    Require(Hmd::TakeHaptic(0) < 0.0f && Hmd::TakeHaptic(1) == 0.5f && Hmd::TakeHaptic(1) < 0.0f, "a vibration is not taken once by its controller");
    AgcDriverHmdRecenter_nid_no_patch();
    Require(Hmd::TakeRecenter() && !Hmd::TakeRecenter(), "a recenter request is not taken once");
    Hmd::SetHeadPoses(nullptr);
    Require(!AgcDriverHmdHeadPoses_nid_no_patch(poses), "a lost head pose is still reported");
    Hmd::SetHeadPoses(&head);
    const auto held = [&](float value) {
        controller.trigger = controller.squeeze = value;
        Hmd::SetController(1, controller, false);
        return AgcDriverHmdController_nid_no_patch(1, &read) ? read.buttons & (Hmd::ControllerGripHeld | Hmd::ControllerTriggerHeld) : 0u;
    };
    constexpr std::uint32_t both = Hmd::ControllerGripHeld | Hmd::ControllerTriggerHeld;
    Require(held(0.7f) == 0 && held(0.9f) == both && held(0.7f) == both && held(0.5f) == 0, "the grip or trigger does not press at 0.8 and release at 0.6");
    Require(held(0.9f) == both, "the grip or trigger is not pressed again");
    AgcDriverHmdHaptic_nid_no_patch(1, 0.5f);
    Hmd::ReleaseControllers();
    Require(!AgcDriverHmdController_nid_no_patch(1, &read) && Hmd::TakeHaptic(1) < 0.0f, "a controller stays held without input focus");
    Require(held(0.7f) == 0, "a released trigger stays held");
    AgcDriverHmdRecenter_nid_no_patch();
    AgcDriverHmdTrackHead_nid_no_patch(true);
    Require(!AgcDriverHmdController_nid_no_patch(1, &read), "a controller keeps its pose from before the headset is registered");
    Hmd::SetController(1, controller, false);
    Require(!AgcDriverHmdController_nid_no_patch(1, &read), "a late controller pose relative to the head is accepted");
    Hmd::SetController(1, controller, true);
    Require(AgcDriverHmdController_nid_no_patch(1, &read), "a controller pose is refused after the headset is registered");
    AgcDriverHmdTrackHead_nid_no_patch(false);
    Require(!AgcDriverHmdController_nid_no_patch(1, &read) && !Hmd::TakeRecenter(), "a recenter request or controller pose outlives the headset's registration");
    Hmd::SetController(1, controller, false);
    float direction[3];
    Require(!AgcDriverHmdGaze_nid_no_patch(direction), "a new session has a gaze direction");
    constexpr float forward[3] = {0.0f, 0.25f, -1.0f};
    Hmd::SetGaze(forward);
    Require(AgcDriverHmdGaze_nid_no_patch(direction) && direction[1] == 0.25f && direction[2] == -1.0f, "the gaze direction is lost");
    Hmd::SetGaze(nullptr);
    Require(!AgcDriverHmdGaze_nid_no_patch(direction), "a lost gaze is still reported");
    Hmd::SetGaze(forward);
    AgcDriverHmdHaptic_nid_no_patch(0, 0.5f);
    AgcDriverHmdRecenter_nid_no_patch();
    Hmd::SetSession(false);
    Require(!AgcDriverHmdHeadPoses_nid_no_patch(poses) && !AgcDriverHmdController_nid_no_patch(1, &read) && !AgcDriverHmdGaze_nid_no_patch(direction) && Hmd::TakeHaptic(0) < 0.0f && !Hmd::TakeRecenter(), "input outlives its session");
    AgcDriverHmdHaptic_nid_no_patch(0, 0.5f);
    AgcDriverHmdRecenter_nid_no_patch();
    Hmd::SetSession(true);
    Require(Hmd::TakeHaptic(0) < 0.0f && !Hmd::TakeRecenter(), "a request made without a session reaches the next one");
    Hmd::SetSession(false);
}

void CopyTests(AgcDriver::VulkanDevice& device, VkFormat format) {
    GuestBlock block;
    const auto buffer = Prepare(block.Data());
    const auto context = AgcDriver::VulkanDeviceTestAccess::ContextOf(device);
    const auto target = [&](VkExtent2D extent) {
        AgcDriver::Graphics::ColorTarget result{};
        result.format = format;
        result.extent = extent;
        result.bytes = std::size_t{extent.width} * extent.height * 4u;
        return result;
    };
    std::lock_guard gpu(AgcDriver::GuestMemory::GpuMutex());
    const AgcDriver::Graphics::RenderTarget left(context, target(Extents[0]), false);
    const AgcDriver::Graphics::RenderTarget right(context, target(Extents[1]), false);
    const std::array<VkImage, 2> eyes{left.Image(), right.Image()};

    Require(device.HmdBlit(buffer, eyes, Extents, format), "the eye buffer is not copied");
    Expect(Read(context, eyes[0], Extents[0], format), Extents[0], 0, Extents[0].width - 1, Red, Yellow, "left eye");
    Expect(Read(context, eyes[1], Extents[1], format), Extents[1], 1, Extents[1].width - 1, Green, Blue, "right eye");

    Hmd::SetMonoscopic(true);
    Require(device.HmdBlit(buffer, eyes, Extents, format), "the monoscopic eye buffer is not copied");
    Hmd::SetMonoscopic(false);
    const auto shown = static_cast<std::uint32_t>(Hmd::RegionOf(1, true, Width, Extents[1].width).targetWidth);
    Expect(Read(context, eyes[0], Extents[0], format), Extents[0], 0, Extents[0].width - 1, Red, Yellow, "left eye, monoscopic");
    const auto mirrored = Read(context, eyes[1], Extents[1], format);
    Expect(mirrored, Extents[1], 0, shown - 1, Red, Yellow, "right eye, monoscopic");
    Expect(mirrored, Extents[1], shown, Extents[1].width, Cleared, Cleared, "right eye outside the monoscopic picture");

    auto linear = buffer;
    linear.tilingMode = 1;
    Require(!device.HmdBlit(linear, eyes, Extents, format), "a linear eye buffer is copied as a tiled one");
    device.WaitIdle();
}

}

int main() {
    try {
        RegionTests();
        BufferTests();
        FrameTests();
        InputTests();
        const auto device = OpenVulkanTestDevice();
        if (!device) return VulkanTestSkipped;
        for (const auto format : {VK_FORMAT_B8G8R8A8_UNORM, VK_FORMAT_B8G8R8A8_SRGB, VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_SRGB}) CopyTests(*device, format);
        std::puts("headset output tests passed");
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
