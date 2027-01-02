# libSceAgcDriver

## add Functional

- [Parallel image table compare](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - an image table of 256 entries or more compares the guest memory of its sampled textures that the write watch does not cover on the compare helper threads together before its lookups, and each lookup uses its entry's result (`APS5_NO_PARALLEL_TABLE_COMPARE=1` compares one entry at a time inside its lookup). A write the CPU makes to such a surface after its compare and before its lookup in the same build is seen by the next build instead, which can take as long as the build (about a second for a table of 30,000 entries); entries with pending GPU results over them, storage image views and entries inside the write watch are not compared ahead.
