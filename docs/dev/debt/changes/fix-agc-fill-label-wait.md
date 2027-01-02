# libSceAgcDriver

## add Functional

- [Label waits behind a DMA_DATA fill](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Recorder.cpp) (libSceAgcDriver) - a WAIT_REG_MEM does not pass on a label in memory that a pending fill of its own queue replaces. It still passes when the driver turned the fill into an image clear, and for bytes that another queue filled again afterwards. Checked by `agc_driver` and `agc_driver_recorder`. Closes when: image clears are noted as stores of their queue, and a fill stays noted below a later fill of another queue.
