# libSceAgcDriver

## add Opt-in draw paths

- [Bindless heap gaps](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureService.cpp) (`APS5_BINDLESS_IMAGES=1`) - with `APS5_BINDLESS_LAZY=1` a table is never decoded and a key it hits through an entry another table installed is never reported, so the service cannot tell which per-use DCC and depth-copy entries a lazy draw reads, and refreshes them only at present. Every present waits for the GPU, because each present's publish assigns a new miss ring. A device whose update-after-bind limits leave a heap array no room beside the largest per-draw arrays a stage can keep ignores the flag. Closes when: lazy draws report the keys they read and a present waits only when its frame can miss, and such a device gets a heap sized to what its draws actually bind.
