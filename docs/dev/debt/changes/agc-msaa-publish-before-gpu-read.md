# libSceAgcDriver

## add Functional

- [Multisampled color publication before a GPU read](../../../core/libs/prx/libSceAgcDriver/Graphics/src/MultisampleTarget.cpp) (libSceAgcDriver) - a texture, cached image or shader buffer read over a multisampled color target whose samples are only on the host first writes the samples into guest memory in the 64 KiB-tiled sample layout a CPU read publishes, and retires the target. Targets with DCC, CMASK or compressed FMASK, or whose guest bytes changed since the target was built, are not published and the read throws, as does a read from a recorder completion or under the target list lock.
