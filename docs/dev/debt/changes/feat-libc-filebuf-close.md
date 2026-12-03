# libc

## add Functional

- [libc++ file buffer closing](../../../core/libs/prx/libc/src/FileAndHeap.cpp) (libc) - The retail firmware layout and provider are unverified. The file field and virtual slots follow the PS5 Payload SDK v0.42. A throwing sync clears the consumed file handle before propagating the exception. The SDK calls fclose during unwind and leaves the handle field unchanged.
