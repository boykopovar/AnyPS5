# libSceJsc

## remove | `_ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_` | `h3p-IDytuAk` |

## add Functional

- [WTF path by appending a component](../../../core/libs/prx/libSceJsc/src/WtfFileSystem.cpp) (libSceJsc) - The [610 code](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/posix/FileSystemPOSIX.cpp) inserts a missing slash. SDK zero and 6 onward follow [613](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/FileSystem.cpp). Absolute components replace the base, inputs end at NUL and malformed joined UTF-16 returns null. Input limits are INT32_MAX / 3 units except 616 narrow strings allow / 2. Joined UTF-8 is capped at INT32_MAX bytes. The legacy ABI retains two String references even on 616. Unreadable inputs fault. Closes when: console checks verify ABI, SDK boundaries and conversion failures.
