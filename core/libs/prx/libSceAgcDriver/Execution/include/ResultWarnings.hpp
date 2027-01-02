#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_RESULTWARNINGS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_RESULTWARNINGS_HPP

#include <cstddef>

namespace AgcDriver {

enum class ResultWarning : std::size_t {
    ImageResultsDropped,
    ImageDestroyedWithResults,
    ShadowResultsLost,
    MultisampleTargetNotPublished,
    WriteBackFailed,
    LabelsDropped,
    OcclusionSamplesLost,
    SnapshotChanged,
    DrawSkipped,
    DispatchSkipped,
    DrawNotCompiled,
    DispatchNotCompiled,
    ViewportIndexIgnored,
    LayerExportIgnored,
    MipDccKeysIgnored,
    Count
};

unsigned long long NoteResultWarning(ResultWarning warning) noexcept;
unsigned long long ResultWarningCount(ResultWarning warning) noexcept;

}

#endif
