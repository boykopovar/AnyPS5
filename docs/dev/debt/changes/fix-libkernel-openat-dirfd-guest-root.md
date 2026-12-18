# libkernel

## add Unknown function info

- [Directory-descriptor path resolution](../../../core/libs/prx/libkernel/File/src/Open.cpp) (libkernel) - `openat` and `fstatat` resolve a relative guest path against the descriptor's guest path through `Resolve`, so `..` stops at the guest root as it does for every other path export, and a path with more `..` than the descriptor's depth lands at the root instead of in a host parent. The descriptor's guest path is rebuilt from its host path with the longest matching path alias, else the guest root; a descriptor whose host path matches neither keeps the lexical host join. The console is not measured for this case: the clamp follows this repository's `Resolve` and FreeBSD 11.4's root-vnode lookup of `..`, and the joined guest path is limited to 1024 bytes, so a long argument through a deep descriptor returns `ENAMETOOLONG` where the host join did not.
