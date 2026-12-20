# libSceAgcDriver

## add Functional

- [Digest equality for watched sampled snapshots](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - small sampled snapshots over watched memory can retain page digests to recheck content after a write stamp. Different bytes that produce the same digest can compare equal. Closes when: sampled snapshot equality uses a representation that can confirm byte-for-byte equality
