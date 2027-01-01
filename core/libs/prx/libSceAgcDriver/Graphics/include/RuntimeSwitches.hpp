#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RUNTIMESWITCHES_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_GRAPHICS_INCLUDE_RUNTIMESWITCHES_HPP

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace AgcDriver::Graphics {

enum class RuntimeSwitch : std::size_t {
    NoBarrierBatch,
    NoEpochProofs,
    NoGuardSpans,
    ArmResident,
    NoOwnedDrawInputs,
    NoPassAttachmentMemo,
    NoImportSegmentMemo,
    ProvenOverwrite,
    NoSizeOnlySurfaceBytes,
    NoSpaceReuseRecords,
    PipelineDispatchMisses,
    NoMemoPendingCollect,
    NoSharedCollectWalks,
    NoExtendedFastProofs,
    TableSnapshot,
    NoAliasViews,
    NoTargetMemo,
    NoTargetMemoOverlapCache,
    NoOwnedDrawSnapshots,
    ArmBlocks,
    NoStagePoolReuse,
    IndexInPlaceBehindWriter,
    WideLibraryKeys,
    NoDispatchRelocation,
    NoMovedRecipes,
    NoFinisherPrepare,
    NoFinisherBatchWake,
    NoWideTableCopyHle,
    NoSampledLookupMemo,
    NoDccMipFastClear,
    NoTableEntryMemo,
    NoCaptureKnownLabels,
    PassStaging,
    NoPendingWriteBlocks,
    VerifyPendingWriteBlocks,
    NoSnapshotDigest,
    AsyncSubmit,
    NoDigestAliasMemo,
    NoResidentRanges,
    NoHashedRecordIndices,
    WindowSelects,
    BindlessKeepRecent,
    SplitWaveGroups,
    NoShadowOverlayCache,
    KeepInputMirrors,
    NoHtileHiZAfterState,
    NoParallelTableCompare,
    NoTableCompareSkip,
    NoJoinRetiresDirectImports,
    NoDepthUnitRead,
    NoBindlessDccKeep,
    NoGpuSingleKeys,
    NoDepthPlaneDraw,
    NoDirectPlaneSlices,
    Count,
};

namespace RuntimeSwitches {

const char* Name(RuntimeSwitch id);
bool Set(RuntimeSwitch id);
void Assign(RuntimeSwitch id, bool set);
std::optional<RuntimeSwitch> Find(std::string_view name);
void AssignFromProfile(RuntimeSwitch id);
bool SetByProfile(RuntimeSwitch id);

}

class AbSchedule {
public:
    struct Arm {
        std::string name;
        std::vector<RuntimeSwitch> switches;
    };

    struct Config {
        double phaseSeconds = 0;
        std::uint64_t phasePresents = 0;
        double settleSeconds = 2;
        std::uint64_t startPresent = 0;
        std::optional<double> startSeconds;
        std::vector<RuntimeSwitch> switches;
        std::vector<Arm> arms;
        bool rotate = false;
    };

    enum class Event { None, Begin, Settled };

    struct Step {
        Event event = Event::None;
        std::uint64_t phase = 0;
        std::size_t arm = 0;
    };

    static Config Parse(std::string_view ab, std::string_view start, std::string_view settle, bool rotate = false);

    explicit AbSchedule(Config config);

    Step AtPresent(std::uint64_t present, double seconds);

    const Config& Settings() const { return config; }

    std::size_t ArmOfPhase(std::uint64_t index) const;

private:
    Config config;
    bool started = false;
    bool settled = false;
    std::uint64_t phase = 0;
    std::uint64_t phaseFirst = 0;
    double phaseStart = 0;
    std::optional<double> firstSeconds;
};

bool AbConfigured();
std::vector<std::string> AbAtPresent(std::uint64_t present, double seconds);

}

#endif
