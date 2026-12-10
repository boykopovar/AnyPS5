# libSceAgcDriver

## add Functional

- [Skipped lookups for compare-proved table entries](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - a reused image table keeps the texture of an entry its parallel compare found unchanged without repeating the lookup's other checks (`APS5_NO_TABLE_COMPARE_SKIP=1` looks every such entry up): it relies on the table state, the multisample claim serial and the released depth surface count being unchanged since the table was built, on no stale depth plane, recorded write or pending GPU result over the surface, and on a plain snapshot (no DCC, no storage source, no partial residency). A CPU write after an entry's compare is seen by the next build.
