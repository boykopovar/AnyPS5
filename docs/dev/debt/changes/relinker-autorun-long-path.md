# relinker

## add Functional

- Converted Windows executables declare `longPathAware` in their manifest ([resource builder](../../../core/relinker/elfpatcher/src/windows/WindowsIconResourceBuilder.cpp)), so the [entry stub](../../../core/relinker/elfpatcher/src/windows/WindowsEntryStubBuilder.cpp) `SetCurrentDirectoryW` call accepts a parent directory past `MAX_PATH` instead of failing with error 206 ([test](../../../core/relinker/relinker/tests/test_long_paths.py)). On a host where `LongPathsEnabled` is not 1 the stub still fails with error 206 there, and that test skips. `CreateProcessW` refuses a current directory longer than 258 characters, so guest child launches and [Autorun](../../../core/relinker/cli/src/Autorun.cpp) pass its 8.3 name ([launch directory](../../../core/libs/prx/libc/include/HostExecutable.hpp)); on a volume without a short enough alias that launch throws.
