# libSceAgcDriver

## add Functional

- [Frame capture of GPU-visible host ranges](../../../core/libs/prx/libSceAgcDriver/Execution/src/FrameRecorder.cpp) (libSceAgcDriver) - readable GPU-visible host allocations hash unwatched full 4 KiB pages before each delta; partial pages compare only registered bytes. Seeded full pages receive one comparison before watch-covered entries are dropped, so unreported writes can initially require GPU settlement. Afterwards watched full pages use reported stores; replay reproduces their GPU writes. Partial-page comparison retains up to two pages of bytes per snapshot piece. `Section` ranges get no deltas. Allocations freed and registered again at captured addresses are not copied again; only later stores reach the capture. Closes when: section ranges are compared and re-registered allocations are copied as new ranges.
