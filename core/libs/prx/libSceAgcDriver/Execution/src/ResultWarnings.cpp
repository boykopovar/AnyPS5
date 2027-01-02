#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libc/include/RunReport.hpp"
#include <array>
#include <atomic>
#include <chrono>

namespace AgcDriver {

namespace {

constexpr std::array<const char*, static_cast<std::size_t>(ResultWarning::Count)> Ids{
    "image-results-dropped",
    "image-destroyed-with-results",
    "shadow-results-lost",
    "multisample-target-not-published",
    "write-back-failed",
    "labels-dropped",
    "occlusion-samples-lost",
    "snapshot-changed",
    "draw-skipped",
    "dispatch-skipped",
    "draw-not-compiled",
    "dispatch-not-compiled",
    "viewport-index-ignored",
    "layer-export-ignored",
    "mip-dcc-keys-ignored",
};
static_assert(Ids.size() <= RunReport::MaxListedWarnings);

RunReportGraphicsWarning& entryOf(ResultWarning warning) noexcept {
    static auto* const entries = LibcRunReportGraphicsWarnings_nid_no_patch(Ids.data(), static_cast<unsigned>(Ids.size()));
    return entries[static_cast<std::size_t>(warning)];
}

[[maybe_unused]] const auto& registered = entryOf(ResultWarning{});

}

unsigned long long NoteResultWarning(ResultWarning warning) noexcept {
    auto& entry = entryOf(warning);
    long long unset = 0;
    if (entry.first.load(std::memory_order_acquire) == unset) entry.first.compare_exchange_strong(unset, std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_acq_rel, std::memory_order_acquire);
    return entry.count.fetch_add(1, std::memory_order_release);
}

unsigned long long ResultWarningCount(ResultWarning warning) noexcept {
    return entryOf(warning).count.load(std::memory_order_acquire);
}

}
