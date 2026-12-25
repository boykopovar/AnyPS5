# libSceJemspace

## add Functional

- [Extent cleanup](../../../core/libs/prx/libSceJemspace/Export.cpp) can retain an extent after an integer unmap refusal. A terminal destroy hook has no status or retry channel and logs a refused release. Guest kernel host-unmap exceptions can follow partial mapping changes, so they cannot be treated as a refusal that preserves the entire extent. An arena-destroy control refusal preserves the live arena and hook allocation along with the observed guest return of zero. If the guest discards the handle, the arena remains allocated. Custom extent discard is disabled until the guest mapping layer supports discarding physical pages without releasing the virtual range. Closes when: guest mapping supports reliable extent discard and terminal release.
