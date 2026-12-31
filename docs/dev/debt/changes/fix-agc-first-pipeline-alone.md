# libSceAgcDriver

## add Functional

- [First pipeline alone on NVIDIA](../../../core/libs/prx/libSceAgcDriver/Execution/src/FirstPipeline.cpp) (libSceAgcDriver) - NVIDIA's proprietary driver (seen with 620.85.02 on Linux) runs a one-time set-up per device in the first pipeline build that its disk cache does not answer, and two threads can enter it at once and crash. Every device therefore builds one small compute pipeline alone before anything else, with a constant taken from the clock so that the disk cache never answers it: 7 to 8 ms and about 6 KB in NVIDIA's disk cache per device. `APS5_NO_FIRST_PIPELINE_ALONE` leaves it out. Closes when: a fixed driver is out and the set-up is safe with several threads.
