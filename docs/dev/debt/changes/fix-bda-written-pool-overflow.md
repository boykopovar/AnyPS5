# libSceAgcDriver

## add Functional

- [Shared written-page bits](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BdaResources.cpp) (libSceAgcDriver) - in a BDA table with more writable ranges than the 262144-bit written-page pool holds at 2^47-byte granules, a store can mark pages written that no dispatch wrote, and an image table in an unwritten range can refuse the dispatch as if the dispatch wrote it. Such a table gives runs of neighbouring ranges one shared granule each (`AssignWrittenBlocks` in `BdaAbi.hpp`), and the page map, which aliases every 512 MiB, decides which pages of the run are marked. The largest writable range count seen in a title is not measured. Closes when: a title's table count is measured. Labels: title
