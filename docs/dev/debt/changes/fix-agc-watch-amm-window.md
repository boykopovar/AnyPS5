# libSceAgcDriver

## add Functional

- [Write tracker memory for the AMM window](../../../core/libs/prx/libSceAgcDriver/Execution/src/GuestMemory.cpp) (libSceAgcDriver) - on Windows the write tracker commits a fixed 17 MiB for the 512 GiB AMM window in every title, including one without AMM, on top of about 33 MiB for the user arena: 2 bytes of page mask per 64 KiB block (16 MiB) and one summary bit per block (1 MiB). Block stamps are allocated only for the 4 GiB parts a title uses, and mapping private AMM memory adds page stamps per 64 KiB block that unmapping does not free, as in the user arena. Closes when: the page masks of the window are allocated on its first use
