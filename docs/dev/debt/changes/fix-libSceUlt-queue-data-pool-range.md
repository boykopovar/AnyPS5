# libSceUlt

## add Functional

- [sceUltQueueDataResourcePoolCreate](../../../core/libs/prx/libSceUlt/Export.cpp) (libSceUlt) - returns `ULT_ERROR_RANGE` when the pool's data and slot vectors cannot hold `numData * dataSize` bytes or `numData` slots, instead of letting `std::length_error` end the host; that code reuses the export's own size guard and is unmeasured on a console for a representable request. A request within host `max_size()` but larger than host memory still allocates through overcommit or dies to the host OOM killer, because no console pool-byte limit is measured.
