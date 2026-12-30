# libSceSaveData.native

## add Functional

- [Read-only save file access](../../../core/libs/prx/libSceSaveData.native/Export.cpp) - Exact PS5 access flags and error precedence are unmeasured. An existing save opened with RDONLY without RDWR or creation rejects file mutations with EROFS until Prepare replaces the alias with a writable working copy. The check compares resolved paths to active mount roots and records read-only kernel opens. It does not revoke existing writers or change host permissions. CREATE and CREATE2 retain their existing behaviour, including the [prepared save sequence](https://github.com/boykopovar/AnyPS5/pull/8630#issuecomment-6423409122).
