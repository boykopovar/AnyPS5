# relinker

## add Functional

- Converted Windows executables declare `longPathAware` in their manifest ([resource builder](../../../core/relinker/elfpatcher/src/windows/WindowsIconResourceBuilder.cpp)), so the [entry stub](../../../core/relinker/elfpatcher/src/windows/WindowsEntryStubBuilder.cpp) `SetCurrentDirectoryW` call accepts a parent directory past `MAX_PATH` instead of failing with error 206, provided the host sets `LongPathsEnabled`. A child process a title launches inherits that directory through the null current-directory argument of the `CreateProcessW` calls ([spawn](../../../core/libs/prx/libSceLibcInternal/Spawn.cpp), [system service](../../../core/libs/prx/libSceSystemService/Export.cpp)); launching from such a directory is unhandled and untested. The 206 failure was reproduced with a synthetic executable under an extended-length directory on Windows 11 before the manifest declared it; a run from such a directory with the flag has not been performed.
