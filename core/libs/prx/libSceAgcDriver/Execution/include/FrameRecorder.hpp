#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FRAMERECORDER_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_FRAMERECORDER_HPP

#include "prx/libSceAgcDriver/Execution/include/DisplayBuffer.hpp"
#include "prx/libSceAgcDriver/Execution/include/FrameCapture.hpp"
#include "prx/libSceAgcDriver/Execution/include/GuestMemory.hpp"
#include "prx/libSceAgcDriver/Execution/include/VideoOutput.hpp"
#include "SceShaders.hpp"
#include "SceTypes.hpp"
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace AgcDriver {

class FrameRecorder {
public:
    static constexpr std::uint64_t DefaultFrames = 10;
    static constexpr std::uint64_t DefaultStallMilliseconds = 60000;
    static constexpr std::uint64_t MaximumStallMilliseconds = 86400000;
    static constexpr std::size_t ReservationHistory = 256;
    static constexpr std::size_t SnapshotPieceBytes = 64u * 1024u * 1024u;
    static constexpr std::uint64_t MinimumFreeBytes = std::uint64_t{4} << 30;
    static constexpr std::size_t HostPageBytes = 4096;

    static FrameRecorder* Active();
    static void ReportCaptureFailure(std::exception_ptr error) noexcept;

    void RegisterShader(const Shader* shader);
    void ResolveShaderAbi(const Shader* shader, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive);
    void ResolveGraphicsStagesAbi(std::span<const Shader* const> stages, std::span<const ShaderRegister> context, std::span<const ShaderRegister> primitive);
    void ResolveGraphicsAbi(const Shader* vertex, const Shader* pixel, std::uint32_t primitiveType);
    void RegisterVideoOutput(std::uint32_t handle);
    void UnregisterVideoOutput(std::uint32_t handle);
    void Submit(const Packet& packet, std::uint32_t queue, const std::function<void()>& accept);
    void Flip(const FlipInfo& info, const std::function<void()>& accept);
    void ReserveEopFlip(const FlipInfo& info, std::uint32_t token);
    void Suspend(const std::function<void()>& accept);
    void PresentBuffer(const DisplayBuffer& buffer);
    void FrameBoundary();
    static void NoteGpuStore(std::uint64_t address, std::span<const std::byte> bytes) {
        if (notingGpuStores.load(std::memory_order_relaxed)) Active()->noteGpuStore(address, bytes);
    }
    static void NoteGpuFill(std::uint64_t address, std::uint64_t bytes, const std::array<std::uint32_t, 4>& pattern) {
        if (notingGpuStores.load(std::memory_order_relaxed)) Active()->noteGpuFill(address, bytes, pattern);
    }
    static void StoreGpuBytes(std::uint64_t address, std::span<const std::byte> bytes, std::size_t alignment = 1) {
        GuestMemory::Write(address, bytes, alignment, [&] { NoteGpuStore(address, bytes); });
    }
    static void StoreGpuLabels(std::uint64_t address, std::span<const std::byte> bytes, std::size_t width) {
        GuestMemory::WriteLabels(address, bytes, width, [&] { NoteGpuStore(address, bytes); });
    }
    void RewindTailFlips(std::uint64_t flips);
    void RewindReleased(std::uint32_t queue);
    void SetSettlementWaitObserverForTest(std::function<void()> observer);
    static void MergeOverlappingBlocks(std::vector<std::pair<std::uint64_t, std::uint64_t>>& blocks);
    struct CapturedSpans {
        std::map<std::uint64_t, std::uint64_t> spans;
        void Add(std::uint64_t begin, std::uint64_t end);
        template <typename Visit> void Covering(std::uint64_t begin, std::uint64_t end, const Visit& visit) const {
            auto span = spans.upper_bound(begin);
            if (span != spans.begin()) --span;
            for (; span != spans.end() && span->first < end; ++span) {
                const auto first = std::max(begin, span->first);
                const auto stop = std::min(end, span->second);
                if (first < stop) visit(first, stop);
            }
        }
    };
    struct GpuStores {
        struct FillRun {
            std::uint64_t origin = 0;
            std::uint64_t end = 0;
            std::array<std::uint32_t, 4> pattern{};
            std::uint32_t At(std::uint64_t word) const;
        };
        struct StoredWord {
            std::uint32_t value = 0;
            std::uint8_t known = 0;
        };
        static constexpr std::size_t WordLimit = 64u * 1024u;
        std::map<std::uint64_t, StoredWord> words;
        std::map<std::uint64_t, FillRun> fills;
        void Store(std::uint64_t address, std::span<const std::byte> bytes);
        void Fill(std::uint64_t address, std::uint64_t bytes, const std::array<std::uint32_t, 4>& pattern);
        void Forget(std::uint64_t begin, std::uint64_t end);
        std::uint64_t KeepTitleWords(std::uint64_t address, std::span<const std::byte> bytes, std::vector<std::pair<std::size_t, std::size_t>>& runs, bool zero);
    };
    static void SetStartIdleWaitForTest(std::function<bool()> wait);
    static void SetBeforeSnapshotForTest(std::function<void()> observer);
    static void SetBeforeSnapshotValidationForTest(std::function<void()> action);
    static void SetSnapshotReadForTest(std::function<void(std::uint64_t, std::span<std::byte>)> action);
    static void SetAdmissionWaitForTest(std::function<void()> wait);
    static void SetStartDiscardForTest(std::function<void()> action);
    static void SetAliasReadableForTest(std::function<bool(std::uint64_t, std::uint64_t)> readable);
    static bool NotingGpuStoresForTest();
    static bool WaitWhileProgressing(const std::function<bool(std::chrono::milliseconds)>& wait, const std::function<std::pair<std::uint64_t, std::uint64_t>()>& progress, std::chrono::milliseconds stall);
    std::chrono::milliseconds Stall() const { return stall; }

private:
    enum class State { Waiting, Recording, Done };
    enum class StartRefusal { None, Accepting, NotIdle, TitleWait, NotSettled, NotResumable, ChangedDuringSnapshot, SnapshotCommands, SnapshotWait };

    struct Range {
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
        FrameRangeKind kind = FrameRangeKind::Watched;
        std::uint32_t protection = 0;
        std::uint32_t access = 0;
        bool readable = false;
        bool trapped = false;
        std::uint64_t since = 0;
        std::streamoff recordOffset = -1;
        struct DirectAlias {
            std::uint64_t offset;
            std::uint64_t bytes;
            bool watched;
        };
        std::optional<DirectAlias> directAlias;
    };

    FrameRecorder(std::filesystem::path directory, std::filesystem::path trigger, std::uint64_t atBoundary, std::uint64_t frames);

    struct Span {
        std::uint64_t address = 0;
        std::uint64_t bytes = 0;
        std::uint64_t since = 0;
    };

    FrameCall make(FrameCallKind kind);
    void record(FrameCall call, bool prologueCall, std::span<const Shader* const> shaders = {}, const std::function<void()>& accept = {});
    void recordLocked(FrameCall call, bool prologueCall, std::span<const Shader* const> shaders, const std::function<void()>& accept = {});
    template <typename Body> void guarded(Body&& body);
    void stopAfterFailure(std::exception_ptr error) noexcept;
    static void finishAfterFailure(std::exception_ptr error) noexcept;
    void emitDelta(std::optional<std::uint32_t> releasing = std::nullopt, std::span<const Shader* const> shaders = {});
    bool settle(std::optional<std::uint32_t> releasing);
    using AliasFragments = std::vector<std::pair<std::size_t, std::size_t>>;
    std::map<std::size_t, AliasFragments> identifyDirectAliases();
    void writeRange(Range& range);
    static void collectShaderPages(std::span<const Shader* const> shaders, std::set<std::uint64_t>& blocks, std::set<std::uint64_t>& hostPages, const std::function<bool(const void*, void*, std::size_t)>& read);
    void writeDelta(std::span<Span> spans, std::span<const std::pair<std::uint64_t, std::uint64_t>> hostSpans, std::span<const std::size_t> added = {}, std::optional<std::uint32_t> releasing = std::nullopt);
    void refuseStart(StartRefusal kind, const std::string& reason);
    std::pair<std::uint64_t, std::uint64_t> progress() const;
    std::unique_lock<std::mutex> lockAdmissions();
    bool frameBoundaryLocked(std::unique_lock<std::mutex>& lock, bool mayStart = true);
    bool triggered();
    void start(std::unique_lock<std::mutex>& lock);
    void finish();
    void recordHostDepthPlanes();
    void snapshot(Range& range, const std::function<void(std::uint64_t, std::span<const std::byte>)>& inspect);
    void snapshotAliases(const AliasFragments& mappings, const std::function<void(std::uint64_t, std::span<const std::byte>)>& inspect);
    static bool aliasReadable(const Range& range);
    void seedComparedBytes(std::uint64_t address, std::span<const std::byte> bytes);
    void updateCapturedBytes(std::uint64_t address, std::span<const std::byte> bytes);
    static void settleTrapped(Range& range);
    void readGuest(std::uint64_t address, std::span<std::byte> bytes);
    void noteGpuStore(std::uint64_t address, std::span<const std::byte> bytes);
    void noteGpuFill(std::uint64_t address, std::uint64_t bytes, const std::array<std::uint32_t, 4>& pattern);
    void endGpuStores();
    void keepTitleWords(std::uint64_t address, std::span<const std::byte> bytes, std::vector<std::pair<std::size_t, std::size_t>>& runs, bool zero, std::span<const std::pair<std::uint64_t, std::uint32_t>> controls = {});
    void writeReferenceFrames();
    bool abandonIfDiskLow();
    void stop(const char* reason);
    std::string header() const;
    std::vector<Range> committedRanges();
    std::vector<std::size_t> newRanges();
    std::uint64_t blockSince(std::uint64_t block) const;
    static bool collectsDeltas(const Range& range);
    static void seedUnwatchedPages(std::uint64_t address, std::span<const std::byte> bytes);

    std::filesystem::path directory;
    std::filesystem::path trigger;
    std::uint64_t atBoundary = 0;
    std::uint64_t frames = DefaultFrames;
    bool beforeFirstSubmit = false;
    std::chrono::milliseconds busyStart{0};
    std::mutex mutex;
    std::condition_variable admissionsChanged;
    bool holdingAdmissions = false;
    State state = State::Waiting;
    std::unique_ptr<FrameCaptureWriter> writer;
    std::vector<FrameCall> prologue;
    std::set<std::uint64_t> prologueHostPages;
    std::deque<FrameCall> reservations;
    std::vector<Range> ranges;
    std::map<std::uint64_t, std::uint64_t> shaderMarks;
    std::map<std::uint64_t, std::uint64_t> hostPageHashes;
    inline static std::atomic<bool> notingGpuStores{false};
    std::mutex gpuStoresMutex;
    FrameAliasViews aliasViews;
    GpuStores gpuStores;
    std::uint64_t gpuStoreBytes = 0;
    std::map<std::uint64_t, std::vector<std::byte>> comparedEdges;
    std::mutex displayMutex;
    std::map<std::uint64_t, DisplayBuffer> displayBuffers;
    std::uint64_t ordinal = 0;
    std::uint64_t boundaries = 0;
    std::uint64_t rewindTailFlips = 0;
    std::uint64_t startBoundary = 0;
    std::uint64_t recordedFrames = 0;
    std::uint64_t startGeneration = 0;
    std::uint64_t deltaGroups = 0;
    std::uint64_t deltaBytes = 0;
    std::uint64_t snapshotBytes = 0;
    std::uint64_t recordedCalls = 0;
    std::uint64_t startAttempts = 0;
    std::chrono::milliseconds stall{DefaultStallMilliseconds};
    StartRefusal reportedRefusal = StartRefusal::None;
    std::vector<std::uint64_t> finishedBeforeStart;
    std::uint64_t inFlightAtStart = 0;
    std::uint64_t unrecordedAccepts = 0;
    std::function<void()> settlementWaitObserver;
    inline static std::function<bool()> startIdleWaitForTest;
    inline static std::function<void()> beforeSnapshotForTest;
    inline static std::function<void()> beforeSnapshotValidationForTest;
    inline static std::function<void(std::uint64_t, std::span<std::byte>)> snapshotReadForTest;
    inline static std::function<void()> admissionWaitForTest;
    inline static std::function<void()> startDiscardForTest;
    inline static std::function<bool(std::uint64_t, std::uint64_t)> aliasReadableForTest;
    std::uint64_t unreadableBytes = 0;
    std::uint64_t hostOnlySampleBytes = 0;
    std::uint64_t unwatchedChangedBytes = 0;
    double unwatchedCompareSeconds = 0;
    std::uint64_t depthPlanes = 0;
    std::uint64_t depthPlaneBytes = 0;
    std::uint64_t depthPlaneGroup = 0;
    std::uint64_t depthPlanesLeft = 0;
    std::uint64_t allocationsGeneration = 0;
    std::uint64_t lateRanges = 0;
    std::atomic<std::uint64_t> releasesLeftToNextCall{0};
    std::vector<std::string> warnings;
    std::vector<std::uint64_t> guestClock;
    std::chrono::steady_clock::time_point origin;
    std::chrono::steady_clock::time_point startedAt;
};

}

#endif
