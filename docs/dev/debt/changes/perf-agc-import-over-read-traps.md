# libSceAgcDriver

## add Functional

- [Host imports refused over label read traps](../../../core/libs/prx/libSceAgcDriver/Graphics/src/GuestBufferMemory.cpp) (libSceAgcDriver, Linux and Windows): an import of a run that holds a [label read trap](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) is not made, and that use of the run is copied. The next label stores the pending images inside the run instead of trapping them, so the run is copied at least until the label after its first refusal. The last 16 refused runs are remembered for 8 flips each, or until the run is imported or guest memory is mapped or unmapped after the refusal; a run asked for less often, or pushed out by others, can be refused again. The two limits are chosen, not measured.
