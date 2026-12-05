# relinker

## add Functional

- Converted Windows executables declare `longPathAware` in their manifest ([resource builder](../../../core/relinker/elfpatcher/src/windows/WindowsIconResourceBuilder.cpp)), so the [entry stub](../../../core/relinker/elfpatcher/src/windows/WindowsEntryStubBuilder.cpp) `SetCurrentDirectoryW` call accepts a parent directory past `MAX_PATH` instead of failing with error 206 ([test](../../../core/relinker/relinker/tests/test_long_paths.py)). On a host where `LongPathsEnabled` is not 1 the stub still fails with error 206 there, and that test skips. A child process a title launches inherits that directory through the null current-directory argument of the `CreateProcessW` calls ([spawn](../../../core/libs/prx/libSceLibcInternal/Spawn.cpp), [system service](../../../core/libs/prx/libSceSystemService/Export.cpp)); launching from such a directory is unhandled and untested.
