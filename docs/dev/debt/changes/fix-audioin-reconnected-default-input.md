# libSceAudioIn

## add Functional

- [Reconnected default input](../../../core/libs/prx/libSceAudioIn/Export.cpp) (libSceAudioIn) - SDL lists a device that comes back as `Name (2)` while the removed entry is still in its list, but reports the default input as `Name`. A port opens the exact name when SDL lists it, or else the only numbered one. With several numbered ones it opens the host's default device without a name. With two live microphones of the same name, a listed name can be the other one. Closes when: SDL reports the default input by a device identifier.
