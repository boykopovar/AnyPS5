# libSceFios2

## add Functional

- Overlay path operations: [resolution](../../../core/libs/prx/libSceFios2/src/Control.cpp) (libSceFios2) - file and directory opens, whole-file reads and writes, truncate, delete, rename, directory create and delete, and the exists, size and stat queries resolve their path through the overlays as `sceFiosOverlayResolveSync` does, with flag 1 for an operation that writes (an open with write, create, truncate or append, a write, truncate, delete, rename or directory create or delete) and flag 0 otherwise; a rename resolves both paths. A trailing slash or `.` of the path is kept on the resolved path, so naming a file as a directory still fails as it does without an overlay. A directory listed through a translucent overlay shows the first directory that resolution picks; the console's merging of the overlaid directories in `sceFiosDHOpen` has not been measured. Handles and directory entries keep the guest path.
