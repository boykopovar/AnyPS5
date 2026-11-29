# libSceSystemService

## add Silent stubs

- [sceAppMessagingSendMsg, sceAppMessagingReceiveMsg, sceAppMessagingSetEventFlag, sceAppMessagingClearEventFlag and sceAppMessagingTryGetEventFlag](../../../core/libs/prx/libSceSystemService/AppMessaging.cpp) (libSceSystemService) - host model of one in-process message queue and one 64-bit event-flag word for the running title. `SendMsg` accepts only app id 1 and flag 0, copies up to 8192 payload bytes, and stamps sender 1 and a steady-clock microsecond timestamp; `ReceiveMsg` blocks until a message is queued. Event flags accumulate; `TryGetEventFlag` returns the masked bits, clears them when `clear` is nonzero, and returns `NO_MESSAGE` (0x80C50005) when no masked bit is set. The host queue is unbounded. Console cross-process delivery, queue bounds, timestamps, sender value and event-flag rules are unmeasured. Closes when: measured on a PS5.

- [sceAppMessagingSendMsgToShellCore and sceAppMessagingSendMsgToShellUI](../../../core/libs/prx/libSceSystemService/AppMessaging.cpp) (libSceSystemService) - throw: AnyPS5 has no shell core or shell UI process, so neither has a receiver and the host does not report a delivery it cannot make. Their console signatures follow the header; the console's result for a missing shell is unmeasured.

## add Unknown function info

- [App messaging host service](../../../core/libs/prx/libSceSystemService/AppMessaging.cpp) (libSceSystemService) - the error values 0x80C50004 and 0x80C50005 are PS4 values that StubMaker credits to psdevwiki and are not confirmed on a PS5; the 8216-byte message layout (sender, type, 8192-byte payload, payload size, timestamp) matches the layout etaHEN declares for `sceAppMessagingReceiveMsg`. The argument-check order, the answer for an oversized payload (throws here), a null data pointer with nonzero size (`NULL_POINTER` here), an application id other than the running title (throws here), nonzero `flags` (throws here), a null or unreadable output pointer (`NULL_POINTER` here, errno preserved) and a `mask` of 0 (`NO_MESSAGE` here) are host choices; delivery from another process and client-thread behavior are unmeasured. Closes when: measured on a PS5.
