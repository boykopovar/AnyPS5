# libSceAgcDriver

## add Functional

- [Unsynchronised look before the empty indirect draw check](../../../core/libs/prx/libSceAgcDriver/Execution/src/Driver/Draw/Draw.cpp) (libSceAgcDriver) - unless a classified program reads its records there anyway, the first 1024 records of an indirect draw are read without waiting for pending writes, and the check that skips an empty draw before its stages and resources only runs when none of them seems to draw. A draw whose records a queued label or lease write is about to empty is therefore built and then dropped. The draw itself still reads its records in order with those writes.
