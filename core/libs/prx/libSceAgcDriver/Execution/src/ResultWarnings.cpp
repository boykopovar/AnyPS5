#include "prx/libSceAgcDriver/Execution/include/ResultWarnings.hpp"
#include "prx/libc/include/RunReport.hpp"
#include <array>
#include <atomic>
#include <chrono>

namespace AgcDriver {

namespace {

std::array<RunReportGraphicsWarning, static_cast<std::size_t>(ResultWarning::Count)> warnings{{
    {"image-results-dropped"},
    {"image-destroyed-with-results"},
    {"multisample-target-not-published"},
    {"write-back-failed"},
    {"labels-dropped"},
    {"snapshot-changed"},
    {"draw-skipped"},
    {"dispatch-skipped"},
    {"viewport-index-ignored"},
    {"layer-export-ignored"},
    {"mip-dcc-keys-ignored"},
    {"dcc-color-transform-ignored"},
}};

[[maybe_unused]] const bool installed = (LibcRunReportSetGraphicsWarnings_nid_no_patch(warnings.data(), static_cast<unsigned>(warnings.size())), true);

}

unsigned long long NoteResultWarning(ResultWarning warning) noexcept {
    auto& entry = warnings[static_cast<std::size_t>(warning)];
    long long unset = 0;
    if (entry.first.load(std::memory_order_relaxed) == unset) entry.first.compare_exchange_strong(unset, std::chrono::steady_clock::now().time_since_epoch().count(), std::memory_order_relaxed);
    return entry.count.fetch_add(1, std::memory_order_relaxed);
}

unsigned long long ResultWarningCount(ResultWarning warning) noexcept {
    return warnings[static_cast<std::size_t>(warning)].count.load(std::memory_order_relaxed);
}

}
