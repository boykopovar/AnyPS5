# libc

## add Functional

- [Narrow libc++ filebuf destructor](../../../core/libs/prx/libc/src/LibcxxFilebuf.cpp) (libc, NID `oQj-7rJd0JA`) follows the [PS5 Payload SDK v0.42](https://github.com/ps5-payload-dev/sdk/releases/tag/v0.42) teardown sequence: installs the `basic_filebuf<char>` vtable, flushes and closes an open `FILE*` through concrete `basic_filebuf<char>::sync` and `fclose` while swallowing teardown exceptions, releases owned external and internal buffers, and destroys the `basic_streambuf<char>` base. Also populates the complete and deleting destructor slots in the `basic_filebuf<char>` vtable. Console execution remains unverified.
