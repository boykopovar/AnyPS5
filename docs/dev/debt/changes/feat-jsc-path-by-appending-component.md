# libSceJsc

## remove | `_ZN3WTF14FileSystemImpl24pathByAppendingComponentERKNS_6StringES3_` | `h3p-IDytuAk` |

## add Functional

- [WTF path by appending a component](../../../core/libs/prx/libSceJsc/src/WtfFileSystem.cpp) (libSceJsc) - [610](https://github.com/WebKit/WebKit/blob/43f3e97af583e463b214bdee5b6277e568522d2e/Source/WTF/wtf/posix/FileSystemPOSIX.cpp#L316-L321) adds a missing slash. SDK zero and 6+ use [613 joining](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/FileSystem.cpp#L815-L818). Each input replaces lone surrogates with U+FFFD except a [terminal lead](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WTF/wtf/text/StringImpl.cpp#L1703-L1716), which yields null if retained after NUL truncation and absolute replacement. Input cap INT32_MAX/3 units (616 narrow /2), joined cap INT32_MAX UTF-8 bytes. Unreadable inputs fault. Closes when: console tests confirm the two-String-reference ABI on 616, SDK cutoff and errors.
