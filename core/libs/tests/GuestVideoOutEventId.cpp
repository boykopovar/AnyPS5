#include "prx/libSceVideoOut/include/Event.hpp"
#include "prx/libkernel/Equeue/Equeue.hpp"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cerrno>
#include <exception>
#include <functional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {

constexpr int InvalidAddress = static_cast<int>(0x80290002u);
constexpr int InvalidEvent = static_cast<int>(0x8029000Du);
constexpr int FlipEvent = 0;
constexpr std::uintptr_t FlipIdent = 0x0006010000000000;
constexpr std::int16_t GraphicsCoreFilter = -14;
constexpr std::int64_t Unwritten = 0x5a5a;

bool Returns(const std::string& what, const std::function<int()>& call, int expected) {
    try {
        const int result = call();
        if (result == expected) return true;
        std::fprintf(stderr, "%s returned 0x%08x, expected 0x%08x\n", what.c_str(), static_cast<unsigned>(result), static_cast<unsigned>(expected));
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s threw: %s\n", what.c_str(), error.what());
    }
    return false;
}

bool CheckEventOfAnotherFilter(const std::string& what, const KernelEvent& event) {
    std::int64_t data = Unwritten;
    bool passed = Returns("sceVideoOutGetEventId of " + what, [&] { return sceVideoOutGetEventId(&event); }, InvalidEvent);
    passed = Returns("sceVideoOutGetEventData of " + what, [&] { return sceVideoOutGetEventData(&event, &data); }, InvalidEvent) && passed;
    const int count = static_cast<int>((static_cast<std::uint64_t>(event.data) >> 12) & 0xf);
    passed = Returns("sceVideoOutGetEventCount of " + what, [&] { return sceVideoOutGetEventCount(&event); }, count) && passed;
    if (data == Unwritten) return passed;
    std::fprintf(stderr, "sceVideoOutGetEventData of %s wrote 0x%llx\n", what.c_str(), static_cast<unsigned long long>(data));
    return false;
}

}

int main() {
    KernelEvent user{};
    user.filter = EVFILT_USER;
    KernelEvent graphics{};
    graphics.filter = GraphicsCoreFilter;
    graphics.data = 0x5001;
    KernelEvent unknown{};
    unknown.ident = 0x0078010000000000;
    unknown.filter = EVFILT_VIDEO_OUT;
    KernelEvent wide{};
    wide.ident = 0;
    wide.filter = EVFILT_VIDEO_OUT;
    KernelEvent flip{};
    flip.ident = FlipIdent;
    flip.filter = EVFILT_VIDEO_OUT;
    flip.data = 0x12343000;

    bool passed = CheckEventOfAnotherFilter("a user event", user);
    passed = CheckEventOfAnotherFilter("a graphics core event", graphics) && passed;
    passed = Returns("sceVideoOutGetEventId of a VideoOut event with an unknown id", [&] { return sceVideoOutGetEventId(&unknown); }, InvalidEvent) && passed;
    passed = Returns("sceVideoOutGetEventId of a VideoOut event with ident 0", [&] { return sceVideoOutGetEventId(&wide); }, InvalidEvent) && passed;

    std::int64_t data = Unwritten;
    passed = Returns("sceVideoOutGetEventId of a flip event", [&] { return sceVideoOutGetEventId(&flip); }, FlipEvent) && passed;
    passed = Returns("sceVideoOutGetEventCount of a flip event", [&] { return sceVideoOutGetEventCount(&flip); }, 3) && passed;
    passed = Returns("sceVideoOutGetEventData of a flip event", [&] { return sceVideoOutGetEventData(&flip, &data); }, 0) && passed;
    if (data != 0x1234) {
        std::fprintf(stderr, "sceVideoOutGetEventData of a flip event wrote 0x%llx, expected 0x1234\n", static_cast<unsigned long long>(data));
        passed = false;
    }

    KernelEvent signedFlip{};
    signedFlip.ident = FlipIdent;
    signedFlip.filter = EVFILT_VIDEO_OUT;
    signedFlip.data = static_cast<std::int64_t>(0x800000001234f000ULL);
    data = Unwritten;
    passed = Returns("sceVideoOutGetEventCount of signed flip event", [&] { return sceVideoOutGetEventCount(&signedFlip); }, 15) && passed;
    passed = Returns("sceVideoOutGetEventData of signed flip event", [&] { return sceVideoOutGetEventData(&signedFlip, &data); }, 0) && passed;
    if (data != static_cast<std::int64_t>(0xffff800000001234ULL)) {
        std::fprintf(stderr, "sceVideoOutGetEventData sign extension failed: 0x%llx\n", static_cast<unsigned long long>(data));
        passed = false;
    }

    constexpr std::array<std::pair<std::uintptr_t, int>, 17> kernelEvents{{{0x65, 0}, {0x07, 1}, {0x63, 1}, {0x64, 1}, {0x70, 1}, {0x59, 2}, {0x76, 2}, {0x51, 8}, {0x66, 8}, {0x73, 8}, {0x0a, 10}, {0x67, 10}, {0x58, 12}, {0x60, 14}, {0x62, 15}, {0x77, 15}, {0x53, 16}}};
    for (const auto& [kernelEvent, validId] : kernelEvents) {
        KernelEvent ev{};
        ev.ident = kernelEvent << 48u | std::uintptr_t{1} << 40u;
        ev.filter = EVFILT_VIDEO_OUT;
        ev.data = static_cast<std::int64_t>(0x800000001234a000ULL);
        passed = Returns("sceVideoOutGetEventId of valid id " + std::to_string(validId), [&] { return sceVideoOutGetEventId(&ev); }, validId) && passed;
        passed = Returns("sceVideoOutGetEventCount of valid id " + std::to_string(validId), [&] { return sceVideoOutGetEventCount(&ev); }, 10) && passed;
        data = Unwritten;
        passed = Returns("sceVideoOutGetEventData of valid id " + std::to_string(validId), [&] { return sceVideoOutGetEventData(&ev, &data); }, 0) && passed;
        if (data != static_cast<std::int64_t>(0x0000800000001234ULL)) {
            std::fprintf(stderr, "sceVideoOutGetEventData unsigned mode failed for %d: 0x%llx\n", validId, static_cast<unsigned long long>(data));
            passed = false;
        }
    }

    data = Unwritten;
    passed = Returns("sceVideoOutGetEventId of a null event", [] { return sceVideoOutGetEventId(nullptr); }, InvalidAddress) && passed;
    errno = 71;
    passed = Returns("sceVideoOutGetEventId with an unreadable event pointer", [&] { return sceVideoOutGetEventId(reinterpret_cast<const KernelEvent*>(0x10)); }, InvalidAddress) && passed;
    passed = (errno == 71) && passed;
    passed = Returns("sceVideoOutGetEventData of a null event", [&] { return sceVideoOutGetEventData(nullptr, &data); }, InvalidAddress) && passed;
    passed = Returns("sceVideoOutGetEventData with a null data pointer", [&] { return sceVideoOutGetEventData(&flip, nullptr); }, InvalidAddress) && passed;
    errno = 71;
    passed = Returns("sceVideoOutGetEventData with an unreadable event pointer", [&] { return sceVideoOutGetEventData(reinterpret_cast<const KernelEvent*>(0x10), &data); }, InvalidAddress) && passed;
    passed = (errno == 71) && passed;
    errno = 71;
    passed = Returns("sceVideoOutGetEventData with an unwritable data pointer", [&] { return sceVideoOutGetEventData(&flip, reinterpret_cast<int64_t*>(0x10)); }, InvalidAddress) && passed;
    passed = (errno == 71) && passed;
    if (data != Unwritten) {
        std::fprintf(stderr, "sceVideoOutGetEventData of a null event wrote 0x%llx\n", static_cast<unsigned long long>(data));
        passed = false;
    }
    passed = Returns("sceVideoOutGetEventCount of a null event", [] { return sceVideoOutGetEventCount(nullptr); }, InvalidAddress) && passed;
    if (!passed) return 1;
    std::printf("guest VideoOut event getter tests passed\n");
    return 0;
}
