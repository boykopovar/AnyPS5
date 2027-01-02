# libSceNet

## change [sceNetResolverGetError]

- [sceNetResolverGetError](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - a null output returns `EINVAL`, and an unknown resolver `EBADF` with the output untouched, as a PS5 (firmware 11.60, payload process, two runs) answered with 0x80410116 and 0x80410109. A status pointer to the unmapped address 0x10 raised signal 11 there; AnyPS5 calls `GuestFault_nid_no_patch` when the status output is unwritable (leaving a page-straddling prefix untouched). Other unwritable addresses and a title process were not measured.

## change [sceNetResolverCreate]

- [sceNetResolverCreate](../../../core/libs/prx/libSceNet/Export.cpp) (libSceNet) - non-zero `flags` fail with `EINVAL`, as [prosper's reading of the libSceNet module](https://github.com/mattias800/prosper/blob/6c09a34a092a00898fcead5f855200ca7c368cd2/prosper/src/hle/net/hle_net.cpp#L564-L578) gives; the direct calls in the titles checked pass 0. The pool is ignored, while a PS5 (firmware 11.60, payload process) refused pool 0 with 0x80410109 (one run). With a pool from `sceNetPoolCreate` its first resolver got id 7 (two runs). Here ids are the lowest free number from 1024 to 0x3fff, between libkernel's socket numbers and the epoll ids (from 0x4000), so a resolver and a socket in one epoll never share an id; how the console picks ids and keeps them apart from sockets, non-zero flags and a title process were not measured. Creating a resolver with all 15,360 ids live throws.
