#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "../AllocationFailure.hpp"
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <new>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace {

using AgcDriver::DriverDetail::DrawPipeline;

int failures = 0;

void Expect(bool condition, const char* message) {
    if (condition) return;
    std::fprintf(stderr, "FAIL: %s\n", message);
    ++failures;
}

void ReturningAPooledSlotAllocatesNothing() {
    auto& pipeline = DrawPipeline::Queue0();
    bool ran = false;
    pipeline.EnqueuePooled(DrawPipeline::CommitKind::Other, [&ran] { ran = true; }, {});
    pipeline.Drain(DrawPipeline::DrainReason::Flush);
    AgcDriver::Tests::SetAllocationFailureCountdown(0);
    pipeline.ReleaseRetired();
    AgcDriver::Tests::SetAllocationFailureCountdown(-1);
    Expect(ran, "the pooled commit did not run");
}

#ifndef _WIN32
std::uint32_t reclaimedTarget = 0;
std::uint32_t enqueuedTarget = 0;

bool SweepEnqueueFailures(const char* phase, bool reclaim) {
    auto& pipeline = DrawPipeline::Queue0();
    const auto reclaimed = reinterpret_cast<std::uint64_t>(&reclaimedTarget);
    const auto address = reinterpret_cast<std::uint64_t>(&enqueuedTarget);
    int injected = 0;
    bool completed = false;
    for (int countdown = 0; countdown < 64 && !completed; ++countdown) {
        if (reclaim) {
            pipeline.Enqueue([] {}, {{reclaimed, reclaimed + sizeof(reclaimedTarget)}});
            pipeline.Drain(DrawPipeline::DrainReason::Flush);
        }
        std::atomic<bool> ran{false};
        bool failed = false;
        std::thread producer([&] {
            DrawPipeline::Commit commit = [&ran] { ran.store(true); };
            std::vector<DrawPipeline::Range> writes{{address, address + sizeof(enqueuedTarget)}};
            AgcDriver::Tests::SetAllocationFailureCountdown(countdown);
            try {
                pipeline.Enqueue(std::move(commit), std::move(writes));
                completed = true;
            } catch (const std::bad_alloc&) {
                failed = true;
            }
            AgcDriver::Tests::SetAllocationFailureCountdown(-1);
        });
        producer.join();
        if (failed) {
            ++injected;
            if (pipeline.Outstanding() != 0) {
                std::fprintf(stderr, "FAIL: %s: an enqueue that failed at allocation %d left its commit queued\n", phase, countdown);
                ++failures;
                return false;
            }
        }
        pipeline.Drain(DrawPipeline::DrainReason::Flush);
        if (failed && ran.load()) {
            std::fprintf(stderr, "FAIL: %s: an enqueue that failed at allocation %d had already queued its commit, which ran\n", phase, countdown);
            ++failures;
        }
        if (failed && pipeline.Overlaps(address, sizeof(enqueuedTarget))) {
            std::fprintf(stderr, "FAIL: %s: an enqueue that failed at allocation %d left its write pending\n", phase, countdown);
            ++failures;
            return false;
        }
        if (completed) Expect(ran.load(), "an enqueue that completed did not run its commit");
    }
    Expect(injected != 0, "no allocation failure reached the enqueue, so the sweep tested nothing");
    Expect(completed, "no enqueue completed within 64 allocations");
    return true;
}
#endif

void AFailedEnqueueLeavesNothingQueued() {
#ifdef _WIN32
    std::puts("enqueue allocation sweep: skipped, the driver allocates through its own operator new in a DLL that this test cannot interpose");
    std::exit(77);
#else
    if (SweepEnqueueFailures("first enqueue", false)) SweepEnqueueFailures("enqueue reclaiming a retired item", true);
#endif
}

}

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "--enqueue") AFailedEnqueueLeavesNothingQueued();
    else ReturningAPooledSlotAllocatesNothing();
    DrawPipeline::Queue0().Stop();
    if (failures != 0) return EXIT_FAILURE;
    std::puts("draw pipeline allocation failure tests passed");
    return EXIT_SUCCESS;
}
