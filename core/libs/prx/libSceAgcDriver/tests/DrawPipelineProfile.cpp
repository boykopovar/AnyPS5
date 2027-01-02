#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawPipeline.hpp"
#include "prx/libSceAgcDriver/Execution/include/Driver/Draw/DrawCache.hpp"
#include "prx/libSceAgcDriver/Execution/include/PerformanceTimer.hpp"
#include "prx/libSceAgcDriver/Graphics/include/ShaderInputState.hpp"
#include "prx/libSceAgc/Shader/include/ShaderConstants.hpp"
#include "SceShaders.hpp"
#include "Recompiler.hpp"
#include <array>
#include <atomic>
#include <cstring>
#include <vector>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <optional>
#include <semaphore>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
#endif

namespace AgcDriver::DriverDetail {

struct DrawPipelineReportProbe {
    static std::chrono::steady_clock::time_point LastReport(const DrawPipeline& pipeline) {
        return pipeline.lastReport;
    }
    static void AgeLastReport(DrawPipeline& pipeline, std::chrono::steady_clock::duration age) {
        std::lock_guard lock(pipeline.mutex);
        pipeline.lastReport = std::chrono::steady_clock::now() - age;
    }
    static void ReportIfDue(DrawPipeline& pipeline, std::chrono::steady_clock::time_point now) {
        std::lock_guard lock(pipeline.mutex);
        pipeline.reportIfDue(now);
    }
};

}

namespace {

void Check(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

class StderrCapture {
public:
    StderrCapture() : path(std::filesystem::temp_directory_path() / ("aps5_pipeline_profile_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".txt")) {
        std::fflush(stderr);
#ifdef _WIN32
        saved = _dup(_fileno(stderr));
        Check(saved >= 0, "cannot save stderr");
        Check(_wfreopen(path.wstring().c_str(), L"wb", stderr) != nullptr, "cannot redirect stderr");
#else
        saved = dup(fileno(stderr));
        Check(saved >= 0, "cannot save stderr");
        Check(std::freopen(path.c_str(), "wb", stderr) != nullptr, "cannot redirect stderr");
#endif
    }

    ~StderrCapture() {
        std::fflush(stderr);
#ifdef _WIN32
        _dup2(saved, _fileno(stderr));
        _close(saved);
#else
        dup2(saved, fileno(stderr));
        close(saved);
#endif
        std::error_code error;
        std::filesystem::remove(path, error);
    }

    StderrCapture(const StderrCapture&) = delete;
    StderrCapture& operator=(const StderrCapture&) = delete;

    std::string ReadReport(std::size_t occurrence = 0) const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        do {
            std::ifstream file(path, std::ios::binary);
            const std::string text{std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>()};
            auto begin = text.find("[draw] pipelined ");
            for (std::size_t skipped = 0; skipped < occurrence && begin != std::string::npos; ++skipped) begin = text.find("[draw] pipelined ", begin + 1);
            if (begin != std::string::npos) {
                const auto end = text.find('\n', begin);
                if (end != std::string::npos) return text.substr(begin, end - begin);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        } while (std::chrono::steady_clock::now() < deadline);
        throw std::runtime_error("pipeline profile report was not written");
    }

private:
    std::filesystem::path path;
    int saved = -1;
};

std::size_t Count(std::string_view text, std::string_view value) {
    std::size_t count = 0;
    for (std::size_t offset = 0; (offset = text.find(value, offset)) != std::string_view::npos; offset += value.size()) ++count;
    return count;
}

void TestReport() {
    using AgcDriver::DriverDetail::DrawPipeline;
    auto& pipeline = DrawPipeline::Queue0();
    Check(DrawPipeline::Depth() >= 3, "test requires at least three pipeline slots");
    using AgcDriver::DriverDetail::DrawPipelineReportProbe;
    constexpr auto interval = std::chrono::seconds(10);
    const auto start = DrawPipelineReportProbe::LastReport(pipeline);
    const auto clockReads = DrawPipeline::CommitClockReads();
    StderrCapture capture;
    std::binary_semaphore release{0};
    bool released = false;
    std::exception_ptr failure;
    std::string report;
    try {
        pipeline.Enqueue([&] { release.acquire(); }, {}, 0, {}, {{0x1000, 0x1010}, {0x2000, 0x2010}}, true);
        Check(DrawPipeline::HeldReads(0x1000, 4), "queued read range was not held");
        for (unsigned i = 0; i < 3; ++i) pipeline.NoteDecodeDrain();
        for (unsigned i = 0; i < 2; ++i) pipeline.NoteDecodeDrainSkip();
        DrawPipelineReportProbe::ReportIfDue(pipeline, start + interval - std::chrono::milliseconds(1));
        Check(DrawPipelineReportProbe::LastReport(pipeline) == start, "a report was made before the interval had passed");
        DrawPipelineReportProbe::ReportIfDue(pipeline, start + interval);
        Check(DrawPipelineReportProbe::LastReport(pipeline) == start + interval, "no report was made when the interval had passed");
        report = capture.ReadReport();
        pipeline.Enqueue([] {}, {}, 0, {}, {}, true);
        pipeline.Enqueue([] {}, {}, 0, {}, {}, true);
        release.release();
        released = true;
        DrawPipelineReportProbe::ReportIfDue(pipeline, start + interval * 2 - std::chrono::milliseconds(1));
        Check(DrawPipelineReportProbe::LastReport(pipeline) == start + interval, "the second report was made before a full interval after the first");
        DrawPipelineReportProbe::ReportIfDue(pipeline, start + interval * 2);
    } catch (...) {
        failure = std::current_exception();
    }
    if (!released) release.release();
    pipeline.Stop();
    if (failure) std::rethrow_exception(failure);
    std::cout << report << '\n';
    Check(DrawPipeline::CommitClockReads() - clockReads == 6, "the three timed commits did not read the clock exactly twice each");
    Check(report.find(" 2 read ranges, 1 stores held, 3 decode drains") != std::string::npos, "pipeline read counters changed");
    Check(report.find(" 3 decode drains (2 skipped)") != std::string::npos, "pipeline decode-drain skip counter changed");
    Check(Count(report, " read ranges") == 1, "pipeline read-range counters were printed more than once");
    Check(Count(report, " stores held") == 1, "pipeline held-store counters were printed more than once");
    Check(Count(report, " decode drains") == 1, "pipeline decode-drain counters were printed more than once");
    Check(report.find("; drains:") != std::string::npos, "pipeline drain counters were lost");
    Check(report.find("packet drains by opcode:") != std::string::npos, "pipeline opcode counters were lost");
    const auto second = capture.ReadReport(1);
    std::cout << second << '\n';
    Check(second.find(" 0 read ranges, 0 stores held, 0 decode drains") != std::string::npos, "a later report repeated the read ranges of an earlier one");
}

void TestEnqueueReports() {
    using AgcDriver::DriverDetail::DrawPipeline;
    using AgcDriver::DriverDetail::DrawPipelineReportProbe;
    auto& pipeline = DrawPipeline::Queue0();
    StderrCapture capture;
    DrawPipelineReportProbe::AgeLastReport(pipeline, std::chrono::seconds(11));
    pipeline.Enqueue([] {}, {}, 0, {}, {}, true);
    pipeline.Stop();
    const auto report = capture.ReadReport();
    std::cout << report << '\n';
}

void TestUntimedCommits() {
    using AgcDriver::DriverDetail::DrawPipeline;
    auto& pipeline = DrawPipeline::Queue0();
    Check(DrawPipeline::Depth() >= 2, "test requires at least two pipeline slots");
    unsigned ran = 0;
    for (unsigned i = 0; i < 3; ++i) pipeline.Enqueue([&] { ++ran; }, {}, 0, {}, {}, true);
    pipeline.Stop();
    Check(ran == 3, "the queued commits did not run");
    Check(DrawPipeline::CommitClockReads() == 0, "the committer read the clock with draw profiling and pipeline statistics off");
}

void TestCommitterTimingContext() {
    using AgcDriver::DriverDetail::DrawPipeline;
    auto* const expectedFrame = DrawPipeline::BackgroundTiming();
    Check(expectedFrame != nullptr, "committer timing test requires APS5_ENABLE_TIMING_LOG");
    auto& pipeline = DrawPipeline::Queue0();
    const auto caller = std::this_thread::get_id();
    std::thread::id ranOn;
    AgcDriver::FrameTiming* context = nullptr;
    pipeline.Enqueue([&] {
        ranOn = std::this_thread::get_id();
        context = DrawPipeline::ThreadTiming();
        const AgcDriver::PerformanceContext recorded(context);
        AgcDriver::PerformanceTimer timing("Test.Committer");
        timing.Mark("stage");
    }, {}, 0, {}, {}, true);
    pipeline.Stop();
    Check(ranOn != std::thread::id{} && ranOn != caller, "the commit did not run on the draw committer");
    Check(context == expectedFrame, "the draw committer did not record into the background frame timing");
    Check(context->Get("Test.Committer", "total")->count == 1u, "the pipelined commit timer did not record its total");
    Check(context->Get("Test.Committer", "stage")->count == 1u, "the pipelined commit timer did not record its stage");
}

void TestDecodeDrainSkip() {
    using namespace AgcDriver::DriverDetail;
    using namespace std::chrono_literals;
    auto& finisher = DrawFinisher::Get();
    auto& queue = DrawPipeline::Queue0();
    finisher.Drain();
    queue.Drain(DrawPipeline::DrainReason::Submission);
    struct Restore {
        bool active;
        ~Restore() { AgcDriver::DriverDetail::DrawPipeline::Active() = active; }
    } restore{DrawPipeline::Active()};
    DrawPipeline::Active() = true;
    constexpr std::size_t userDataOffset = 288;
    constexpr std::size_t directOffset = 352;
    constexpr std::size_t semanticOffset = 384;
    static std::vector<std::byte> header(semanticOffset + sizeof(ShaderSemantic));
    static std::array<std::uint32_t, 4> bufferTable{0x1000u, 0x20000u, 64u, 0x3000u};
    static std::array<std::uint32_t, 1> attribTable{(0x2cu << 5u)};
    std::array<std::uint16_t, ShaderRegs::AGC_DIRECT_RESOURCE_TYPE_COUNT> direct{};
    direct.fill(ShaderRegs::AGC_ILLEGAL_DIRECT_OFFSET);
    direct[static_cast<std::size_t>(ShaderRegs::AgcDirectResourceType::PtrVertexBufferTable)] = 4;
    direct[static_cast<std::size_t>(ShaderRegs::AgcDirectResourceType::PtrVertexAttribDescTable)] = 6;
    std::memcpy(header.data() + directOffset, direct.data(), sizeof(direct));
    ShaderSemantic semantic{};
    semantic.size_in_elements = 1;
    std::memcpy(header.data() + semanticOffset, &semantic, sizeof(semantic));
    ShaderUserData userDataHeader{};
    userDataHeader.direct_resource_offset = reinterpret_cast<std::uint16_t*>(header.data() + directOffset);
    userDataHeader.direct_resource_count = ShaderRegs::AGC_DIRECT_RESOURCE_TYPE_COUNT;
    std::memcpy(header.data() + userDataOffset, &userDataHeader, sizeof(userDataHeader));
    Shader shader{};
    shader.user_data = reinterpret_cast<ShaderUserData*>(header.data() + userDataOffset);
    shader.input_semantics = reinterpret_cast<ShaderSemantic*>(header.data() + semanticOffset);
    shader.num_input_semantics = 1;
    std::memcpy(header.data(), &shader, sizeof(shader));
    const auto headerAddress = static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(header.data()));
    const auto low = [](const void* pointer) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer)); };
    const auto high = [](const void* pointer) { return static_cast<std::uint32_t>(reinterpret_cast<std::uintptr_t>(pointer) >> 32u); };
    const std::array<std::uint32_t, 8> tableRegisters{0x31016facu, 0x7efff390u, 0x100002u, 0x49u, low(bufferTable.data()), high(bufferTable.data()), low(attribTable.data()), high(attribTable.data())};
    const std::array<std::uint32_t, 4> plainRegisters{1, 2, 3, 4};
    const auto waitFor = [](const std::atomic<bool>& gate) {
        const auto until = std::chrono::steady_clock::now() + 5s;
        while (!gate.load() && std::chrono::steady_clock::now() < until) std::this_thread::sleep_for(1ms);
    };
    struct Outcome {
        bool drained = false;
        ShaderRecompiler::ShaderVertexStageInfo info{};
        std::size_t reads = 0;
    };
    const auto decodeBehindJobs = [&](std::span<const std::byte> bytes, std::uint64_t address, std::span<const std::uint32_t> userData) {
        std::atomic<bool> gate{false};
        std::atomic<bool> jobDone{false};
        DrawFinisher::Pending held;
        held.unknown = true;
        finisher.Enqueue([&] {
            waitFor(gate);
            jobDone = true;
        }, held);
        std::thread releaser([&] {
            std::this_thread::sleep_for(150ms);
            gate = true;
        });
        std::vector<AgcDriver::Graphics::DecodeRead> reads;
        Outcome outcome;
        outcome.info = DecodeOrderedVertexStageInfo(bytes, address, userData, reads, 0);
        outcome.drained = jobDone.load();
        outcome.reads = reads.size();
        releaser.join();
        finisher.Drain();
        queue.Drain(DrawPipeline::DrainReason::Submission);
        return outcome;
    };
    const auto skipsBefore = DrawPipeline::Queue0().DecodeDrainSkips();
    const auto kept = decodeBehindJobs({}, 0, plainRegisters);
    Check(DrawPipeline::Queue0().DecodeDrainSkips() == skipsBefore + 1, "decode drain skip: the skipped drain was not counted");
    Check(kept.reads == 0u && !kept.drained, "decode drain skip: a decode that read no guest memory still drained behind a job with unknown writes");
    const auto read = decodeBehindJobs(header, headerAddress, tableRegisters);
    Check(DrawPipeline::Queue0().DecodeDrainSkips() == skipsBefore + 1, "decode drain skip: a decode that read vertex tables was counted as skipped");
    Check(read.reads != 0u && read.drained, "decode drain skip: a decode that read vertex tables did not drain behind a job with unknown writes");
    Check(read.info.fetchEmbedded && read.info.resourcesNum == 1 && read.info.resources[0].fields[0] == 0x1000u, "decode drain skip: the decode of the vertex tables after the drain lost its buffer");
}

}

void TestPendingWriteBlocks() {
    using namespace AgcDriver::DriverDetail;
    using Range = DrawFinisher::Range;
    auto& finisher = DrawFinisher::Get();
    finisher.Drain();
    const bool off = std::getenv("APS5_NO_PENDING_WRITE_BLOCKS") != nullptr;
    const bool verify = std::getenv("APS5_VERIFY_PENDING_WRITE_BLOCKS") != nullptr;
    Check(DrawFinisher::PendingWriteBlocks() == !off && DrawFinisher::VerifyPendingWriteBlocks() == verify, "pending write blocks: the switches do not follow their environment variables");
    constexpr std::uint64_t Base = 0x200000000ull;
    const Range written{Base, Base + 0x1000};
    const Range sameBlock{Base + 0x2000, Base + 0x3000};
    const Range otherBlock{Base + 0x400000, Base + 0x401000};
    const Range farBlock{Base + 0x800000, Base + 0x801000};
    const Range wide{Base + 0x10000000, Base + 0x30000000};
    std::atomic<int> step{0};
    const auto waitFor = [&step](int value) {
        const auto until = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (step.load(std::memory_order_acquire) < value) {
            if (std::chrono::steady_clock::now() > until) {
                std::cerr << "pending write blocks: a step did not come within 5 s\n";
                std::_Exit(1);
            }
            std::this_thread::yield();
        }
    };
    const auto overlaps = [&](Range range) {
        const std::array<Range, 1> ranges{range};
        return finisher.PendingOverlapsAny(ranges);
    };
    const auto writer = [](std::optional<Range> range) {
        DrawFinisher::Pending held;
        held.unknown = !range.has_value();
        if (range) held.writes.push_back(*range);
        return held;
    };
    const auto answered = [] { return DrawFinisher::PendingBlockTotals().answered; };
    {
        step.store(0);
        finisher.Enqueue([&] { waitFor(1); }, writer(written));
        Check(overlaps(written), "pending write blocks: an overlap with a pending writer was not found");
        Check(!overlaps(sameBlock), "pending write blocks: a range beside the written bytes overlapped");
        const auto before = answered();
        Check(!overlaps(otherBlock), "pending write blocks: a range in another block overlapped");
        Check(off ? answered() == before : answered() == before + 1u, "pending write blocks: a range in an uncounted block was not answered by the blocks, or was with the blocks off");
        step.store(1);
        finisher.Drain();
    }
    {
        step.store(0);
        finisher.Enqueue([&] { waitFor(1); }, writer(std::nullopt));
        Check(overlaps(farBlock), "pending write blocks: a pending job with unknown writes did not overlap every range");
        step.store(1);
        finisher.Drain();
    }
    {
        step.store(0);
        finisher.Enqueue([] {}, writer(written));
        finisher.Drain();
        finisher.Enqueue([&] { waitFor(1); }, writer(farBlock));
        const auto before = answered();
        Check(!overlaps(written), "pending write blocks: a finished job still overlapped");
        Check(off || answered() == before + 1u, "pending write blocks: the block of a finished job stayed counted");
        Check(overlaps(farBlock), "pending write blocks: the second pending writer was not found");
        step.store(1);
        finisher.Drain();
    }
    {
        step.store(0);
        finisher.Enqueue([&] { waitFor(1); }, writer(wide));
        const auto before = answered();
        Check(overlaps(Range{wide.first + 0x8000000, wide.first + 0x8001000}), "pending write blocks: a range inside a wide pending write did not overlap");
        Check(!overlaps(otherBlock), "pending write blocks: a range outside a wide pending write overlapped");
        Check(answered() == before, "pending write blocks: a wide pending write was answered by the blocks");
        step.store(1);
        finisher.Drain();
    }
    Check(!verify || DrawFinisher::PendingBlockTotals().verified != 0u, "pending write blocks: the verify mode checked no answer");
}

struct DataVariant {
    std::uint32_t pushOffset = 0;
    bool specializedSelectors = false;
    bool retryDue = false;
};

std::vector<const DataVariant*> AdmittedDataCandidates(const std::vector<DataVariant>& variants, bool specializedScope) {
    std::vector<std::pair<const DataVariant*, int>> candidates;
    for (const auto& variant : variants) {
        if (!AgcDriver::DriverDetail::AdmitsDataCandidate(candidates, variant, false, [&](const DataVariant& kept) { return (!specializedScope || kept.specializedSelectors) && !kept.retryDue; })) continue;
        candidates.emplace_back(&variant, 0);
    }
    std::vector<const DataVariant*> admitted;
    for (const auto& candidate : candidates) admitted.push_back(candidate.first);
    return admitted;
}

void TestDataCandidateEligibility() {
    struct Case {
        const char* what;
        DataVariant first;
        bool specializedScope;
        bool secondAdmitted;
    };
    const std::array<Case, 6> cases{{
        {"a first candidate with runtime selectors in a specialized scope", {16u, false, false}, true, true},
        {"a first candidate whose input token is due a retry", {16u, true, true}, false, true},
        {"a first candidate due a retry outside a specialized scope, with runtime selectors", {16u, false, true}, false, true},
        {"a first candidate with runtime selectors and due a retry in a specialized scope", {16u, false, true}, true, true},
        {"an eligible first candidate in a specialized scope", {16u, true, false}, true, false},
        {"an eligible first candidate outside a specialized scope", {16u, false, false}, false, false},
    }};
    for (const auto& item : cases) {
        const std::vector<DataVariant> variants{item.first, {16u, true, false}};
        const auto admitted = AdmittedDataCandidates(variants, item.specializedScope);
        std::cout << "data candidates, " << item.what << ": " << admitted.size() << " admitted, " << (admitted.size() == 1 && admitted.front() == &variants[1] ? "the second" : "the first") << '\n';
        Check(admitted.size() == 1, "two candidates at one push offset did not collapse to one");
        Check((admitted.front() == &variants[1]) == item.secondAdmitted, item.secondAdmitted ? "an ineligible first candidate at a push offset hid an eligible second one, so the draw rematerializes" : "an eligible first candidate at a push offset was passed over");
    }
    const std::vector<DataVariant> none{{16u, false, false}, {16u, true, true}};
    Check(AdmittedDataCandidates(none, true).empty(), "a candidate was admitted although none at its push offset is eligible");
    const std::vector<DataVariant> offsets{{16u, false, false}, {32u, true, false}, {16u, true, false}};
    const auto split = AdmittedDataCandidates(offsets, true);
    Check(split.size() == 2 && split[0] == &offsets[1] && split[1] == &offsets[2], "eligible candidates at two push offsets were not each kept once");
    std::vector<std::pair<const DataVariant*, int>> empty;
    const DataVariant moved{16u, true, false};
    Check(!AgcDriver::DriverDetail::AdmitsDataCandidate(empty, moved, true, [](const DataVariant&) { return true; }), "a first stage candidate off push offset 0 was admitted");
}

int main(int argc, char** argv) {
    try {
        if (argc == 2 && std::string_view(argv[1]) == "--data-candidates") {
            TestDataCandidateEligibility();
            std::cout << "Draw data candidate eligibility passed\n";
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--pending-write-blocks") == 0) {
            TestPendingWriteBlocks();
            std::cout << "Pending write blocks passed\n";
            return 0;
        }
        if (argc == 2 && std::strcmp(argv[1], "--untimed") == 0) {
            TestUntimedCommits();
            std::cout << "Draw pipeline untimed commits passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "committer-timing") {
            TestCommitterTimingContext();
            std::cout << "Draw committer timing context passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "enqueue-report") {
            TestEnqueueReports();
            std::cout << "Draw pipeline enqueue report passed\n";
            return 0;
        }
        if (argc == 2 && std::string_view(argv[1]) == "decode-drain-skip") {
            TestDecodeDrainSkip();
            std::cout << "Decode drain skip passed\n";
            return 0;
        }
        TestReport();
        std::cout << "Draw pipeline profile passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
