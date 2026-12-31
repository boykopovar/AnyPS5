# libSceAgcDriver

## add Functional

- [Label waits behind a DMA_DATA fill](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - a WAIT_REG_MEM does not pass on a label in memory that a pending fill of its own queue replaces. It still passes when the driver turned the fill into an image clear, when another queue filled a part of the same range afterwards, or when any later GPU write of unknown value touched a part of it, also beside the label. Checked by `agc_driver` and `agc_driver_recorder`. Closes when: image clears are noted as stores of their queue, and a later fill or write ends the hold only for the bytes it covers and keeps the fill below it.
