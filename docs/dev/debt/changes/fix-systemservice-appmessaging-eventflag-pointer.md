# libSceSystemService

## add Unknown function info

- [sceAppMessagingTryGetEventFlag](../../../core/libs/prx/libSceSystemService/src/AppMessaging.cpp) (libSceSystemService) - not measured on a console: what the call returns for an output it cannot write. It stores the flags under a `GuestArena::HostWrite` bracket only when the whole word is writable, and otherwise returns the null-pointer result `0x80C50004` without clearing any flag; that value is a chosen one, not taken from firmware or an SDK header. `sceAppMessagingReceiveMsg` and `sceAppMessagingTryReceiveMsg` still store through the message pointer: nothing can put a message into the queue, so that store is unreachable and untested.
