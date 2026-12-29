# libSceNpTus

## change [sceNpTusSetThreadParam]

- [sceNpTusSetThreadParam](../../../core/libs/prx/libSceNpTus/Export.cpp) (libSceNpTus) - takes `(int priority, uint64_t affinity)`, from @BunnyFl's firmware 13.42 [reading](https://github.com/boykopovar/AnyPS5/issues/21163#issuecomment-6907275052) (run under an emulator, not on a console). There it stops the library's worker thread and creates a new one with both values passed unchecked to `sceNpCreateThread`, returning that call's error. The initialised-flag check 13.42 makes first (`0x80550702`) is modelled. Host library load sets the flag; host helpers clear and set it again, without 13.42's worker thread or the rest of start and stop. After the check it still returns 0 for any values, since no worker exists. Other TUS calls still skip the flag.
