# libSceNKWebKit

## add Functional

- [`WebCore::AsyncFileStream::perform` and `getSize` guest pointer behaviour](../../../core/libs/prx/libSceNKWebKit/src/AsyncFileStream.cpp) (libSceNKWebKit) - the console's behaviour for an unreadable `FileStreamOperationFunction`/`OptionalWallTime` or an unwritable `FileStreamOperationFunction` is unmeasured; `perform` snapshots `callable` with `GuestReadable`/`GuestCopyIn`, requires `GuestWritable` and clears the guest field through `GuestArena::HostWrite`/`GuestCopyOut`, and `getSize` snapshots `hasValue` and `value` with `GuestReadable`/`GuestCopyIn`, throwing `std::invalid_argument` while preserving `errno`. Closes when: console behavior for invalid guest pointers in these exports is verified on hardware.
