# libSceAgcDriver

## change [Tiled images read after a label]

- [Tiled images read after a label](../../../core/libs/prx/libSceAgcDriver/Graphics/src/Texture.cpp) (libSceAgcDriver): a larger tiled image, a write after its one store with no gap, and an image rewritten every 8 flips or fewer can leave stale bytes behind the label. Before a label, a tiled image over 64 KiB is stored only if it is at most 1 MiB and its first write or a write more than 8 flips after the one before armed it, and that takes one store until the next such write. On Windows it gets a read trap instead when label traps can be set on it as on a linear image; later writes are stored by the first access while the trap holds. An armed image overlapping a trapped one is neither stored nor trapped, so its bytes outside the trapped one stay stale. Writes are compared by flip serial. The 1 MiB and 8 flip limits are a heuristic from PPSA06866, not measured console behaviour.
