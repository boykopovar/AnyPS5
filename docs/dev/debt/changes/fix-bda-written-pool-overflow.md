# libSceAgcDriver

## add Functional

- [Shared written-page bits](../../../core/libs/prx/libSceAgcDriver/Graphics/src/BdaResources.cpp) (libSceAgcDriver) - the written-page pool packs each writable range of a BDA table at bit granularity into 262144 bits, coarsening granules up to 2^47 bytes when needed. A table with more writable ranges than the pool holds at the coarsest granule gives runs of neighbouring ranges one shared granule each (`AssignWrittenBlocks` in `BdaAbi.hpp`), so a store into one range grants the granule of every range in its run, and the page map alone decides which of their pages are marked written. A page-map alias 512 MiB away from a stored page in another range of the run is then marked written too, as in any coarse granule, and an image table in such a range refuses the dispatch as if the dispatch wrote it. The largest writable range count seen in a title is not measured. Closes when: a title's table count is measured. Labels: title
