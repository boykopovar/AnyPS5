# libc

## add Functional

- [WindowsMappings::UnmapAlias](../../../core/libs/prx/libc/include/WindowsMappings.hpp) (libc) - when Windows refuses to unmap a shared guest alias or a run of one, the call reports the alias and the error on stderr and returns, so a release never throws; the alias's address space stays reserved for the rest of the process. Every caller is a release (a retired host import's holder, a failed import construction, `destroyImport`, `ClearHostImports`, a device change), so nothing can retry the unmap. How often Windows refuses, and how much address space that leaves reserved, is not measured on a title. Closes when: a refused unmap is counted and retried at a later release point, or measured never to happen.
