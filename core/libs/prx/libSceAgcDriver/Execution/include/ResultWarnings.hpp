#ifndef CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_RESULTWARNINGS_HPP
#define CORE_LIBS_PRX_LIBSCEAGCDRIVER_EXECUTION_INCLUDE_RESULTWARNINGS_HPP

#include <cstddef>

namespace AgcDriver {

enum class ResultWarning : std::size_t {
    ImageResultsDropped,
    ImageDestroyedWithResults,
    MultisampleTargetNotPublished,
    WriteBackFailed,
    LabelsDropped,
    SnapshotChanged,
    DrawSkipped,
    DispatchSkipped,
    ViewportIndexIgnored,
    LayerExportIgnored,
    MipDccKeysIgnored,
    DccColorTransformIgnored,
    Count
};

unsigned long long NoteResultWarning(ResultWarning warning) noexcept;
unsigned long long ResultWarningCount(ResultWarning warning) noexcept;

}

#endif
