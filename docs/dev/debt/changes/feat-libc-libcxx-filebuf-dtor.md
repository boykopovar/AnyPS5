# libc

## add Functional

- [Narrow libc++ filebuf destructor](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc, NID `oQj-7rJd0JA`): console execution remains unverified; if concrete `basic_filebuf<char>::sync` fails with pending output or throws, the destructor discards the failure and closes/releases buffers, and if close throws after clearing `file`, the native descriptor can remain open. Follows the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) teardown sequence, installing the vtable, flushing and closing `FILE*`, freeing owned buffers, destroying `basic_streambuf<char>`, and populating the complete/deleting vtable slots.
