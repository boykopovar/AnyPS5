# libSceAgcDriver

## add Functional

- [Digest equality for storage upload baselines](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver) - storage image upload baselines up to 1 MiB retain one digest per page of each tracked unit. Different bytes that produce the same digest can compare equal. Closes when: baseline equality uses a representation that can confirm byte-for-byte equality
