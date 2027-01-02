# libc

## change [app0.zar]

- [app0.zar](../../../core/libs/prx/libc/src/AppArchive.cpp) (libc) - host [ZArchive](https://github.com/Exzap/ZArchive) packaging. Archive-only paths throw in ordinary path/module resolution and other calls without archive support. Libc `opendir` throws for merged directories, including `app0/`. `fdopen` puts the temporary copy that `fopen` uses on the archived descriptor at its current position; a duplicate made before the call then keeps its own position, a `flock` lock held through the descriptor is dropped and `flock` on it throws, as on a stream from `fopen`. Damaged blocks throw on reads instead of returning `EIO`. On Windows reads across writable and protected private pages return partial progress where loose-file reads return `EINVAL`. Reads check each destination page because HostWrite only opens watched pages. Each [mapping](../../../core/libs/prx/libc/src/AppArchiveBacking.cpp) copies its page-rounded window, clipped at EOF, under the attachment lock, serializing reads, seeks and maps on duplicates. Linux requires sealed `memfd` storage and `/proc/self/fd`; Windows and macOS require temporary disk space.

# libkernel

## change [app0.zar files and directories]

- [app0.zar files and directories](../../../core/libs/prx/libkernel/File/src/ArchivedFile.cpp) (libkernel) - ordering and seek cookies are host packaging behavior, unmeasured on console. Directory snapshots refresh on rewind and disk entries shadow archive names under the archive component comparison. Virtual directory descriptors reject data I/O, mapping, `fcntl` locks and metadata mutation before touching their null-device backing. Archived files are read-only and duplicate descriptors share their cursor. `lstat` uses `sceKernelStat`'s synthetic metadata for archive-only entries and uses the host link metadata for disk symlinks. File mappings inherit Windows private snapshots and whole-page EOF rejection, Linux EOF faults, and macOS loose-file write-upgrade behavior. Backing resource failures preserve guest resource errors without installing a mapping, and damaged entries return `EIO` at `mmap`. The tests use synthetic archives and loose files.
