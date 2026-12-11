# libc

## add Functional

- [Narrow libc++ filebuf constructor](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc, NID `zU8FOWWbBK0`) Console execution remains unverified, and vtable destructor slots call `NotImplemented_nid_no_patch` until the filebuf destructor PR lands. Follows the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) layout to construct the `basic_streambuf<char>` base, zero-initialize the `basic_filebuf<char>` state, install its vtable, cache the classic `codecvt<char, char, mbstate_t>` facet, and allocate the default 4096-byte external buffer via `setbuf`.
