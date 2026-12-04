# libSceAgcDriver

## add Functional

- [Partly committed image table snapshots](../../../core/libs/prx/libSceAgcDriver/Graphics/src/ShaderResources.cpp) (libSceAgcDriver) - Windows can retain eligible snapshots when their committed ranges, mapping generation, import generation and write proofs still match. Storage views, imported ranges and non-Windows partial snapshots continue to use ordinary lookup. Closes when: those cases can prove the same mapping and data lifetime.
