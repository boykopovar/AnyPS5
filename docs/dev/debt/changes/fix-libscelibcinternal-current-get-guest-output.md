# libSceLibcInternal

## add Unknown function info

- [Unversioned std::filesystem::_Current_get](../../../core/libs/prx/libSceLibcInternal/Filesystem.cpp) (libSceLibcInternal) returns false when its output cannot be copied to guest memory. Console behavior for an inaccessible output is unmeasured.
