# libc

## add Functional

- [libc++ file buffer closing](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - The retail firmware layout and provider are unverified. The file field and virtual slots follow the PS5 Payload SDK v0.42. The host detaches the handle immediately before closing so a failed guest write cannot leave a retired stream attached. It checks that synchronization retained ownership and preserves a synchronization exception if cleanup fails. The SDK clears the field after fclose on normal return and leaves the field unchanged during unwind.
