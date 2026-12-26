# libSceSystemService

## add Functional

- [sceAppMessagingReceiveMsg, sceAppMessagingTryReceiveMsg](../../../core/libs/prx/libSceSystemService/src/AppMessaging.cpp) (libSceSystemService) - returning `0x80C50004` for a non-null message pointer the host cannot write, before waiting for or reporting an empty queue, is a host-safety fallback, as `sceAppMessagingTryGetEventFlag` already does for its output; whether the console faults or returns that code on unmapped memory, and whether it checks the pointer before reporting an empty queue, is unmeasured. Nothing enqueues a message, so `sceAppMessagingReceiveMsg` still blocks forever on a usable pointer
