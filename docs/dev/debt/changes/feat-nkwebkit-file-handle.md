# libSceNKWebKit

## add Functional

- [FileHandle](../../../core/libs/prx/libSceNKWebKit/src/FileHandle.cpp) (libSceNKWebKit) - not compared with a console module. Follows 613.1.17 [FileHandle.cpp](https://github.com/WebKit/WebKit/blob/b71d8cc46d0dada06db3311cf4c56933fd561138/Source/WebCore/platform/FileHandle.cpp), which reads the same in 616.1.27; for titles below 6.00 a move assignment leaves the lock of the target alone, as 610.2 does. The lock mode is stored but no lock is taken, as `PlatformUse.h` leaves `USE(FILE_LOCK)` off for PlayStation. As in WebKit, `close()` on a handle opened with a lock keeps the old number, so its destructor can close another file that got the number since. A call checks its objects and arguments once; what they point to is read directly (8 bytes: 600 ns checked, 0.5 ns direct on a Ryzen 5 5600X). Closes when: compared with a console module.

## remove `_ZN7WebCore10FileHandle4openERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE`

## remove `_ZN7WebCore10FileHandle4openEv`

## remove `_ZN7WebCore10FileHandle4readEPvi`

## remove `_ZN7WebCore10FileHandle5closeEv`

## remove `_ZN7WebCore10FileHandle5writeEPKvi`

## remove `_ZN7WebCore10FileHandle6printfEPKcz`

## remove `_ZN7WebCore10FileHandleC1EOS0_`

## remove `_ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE`

## remove `_ZN7WebCore10FileHandleC1ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE`

## remove `_ZN7WebCore10FileHandleC1Ev`

## remove `_ZN7WebCore10FileHandleC2EOS0_`

## remove `_ZN7WebCore10FileHandleC2ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeE`

## remove `_ZN7WebCore10FileHandleC2ERKN3WTF6StringENS1_14FileSystemImpl12FileOpenModeENS1_9OptionSetINS5_12FileLockModeEEE`

## remove `_ZN7WebCore10FileHandleC2Ev`

## remove `_ZN7WebCore10FileHandleD1Ev`

## remove `_ZN7WebCore10FileHandleD2Ev`

## remove `_ZN7WebCore10FileHandleaSEOS0_`

## remove `_ZNK7WebCore10FileHandlecvbEv`
