# libSceVoiceChat

## remove [sceVoiceChatDeleteRequest, sceVoiceChatInitialize, sceVoiceChatProcessEvent and sceVoiceChatTerminate]

## remove [sceVoiceChatAbortRequest, sceVoiceChatRegisterChannelEventHandler,

## remove [sceVoiceChatRegisterHandlers and sceVoiceChatRegisterMicEventHandler]

## remove [sceVoiceChatRegisterMicEventHandler2 and sceVoiceChatUnregisterMicEventHandler2]

## add Functional

- [The 13.60 libSceVoiceChat module](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - the decisions that cite it come from own disassembly of firmware 13.60 `system/common/lib/libSceVoiceChat.sprx`, 107,008 bytes, SHA-256 `6e05f26d189c1db951a06e2272855fa7ef88f2f339dc4a79174a9fb9fd5f7399`, with each export found by its NID in the dynamic symbol table; the addresses given are its entry points. Its `0x816D00xx` errors carry names of ours. Not reproduced: `sceVoiceChatInitialize` answers `0x816D04FF` in a PS4 process, and every export takes the module's lock. No bytes of the module are in the repository; not measured on a console.

- [sceVoiceChatTerminate, sceVoiceChatDeleteRequest and sceVoiceChatAbortRequest](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - make the 13.60 module's checks: `NOT_INITIALIZED` (`0x816D0001`) before `sceVoiceChatInitialize` or after `sceVoiceChatTerminate` (`0x440`), which then clears the library's state and answers 0. `sceVoiceChatDeleteRequest` (`0xac0`) and `sceVoiceChatAbortRequest` (`0xb30`) refuse request id 0 with `0x816D0003`, then look the id up among live requests and answer `REQUEST_NOT_FOUND` (`0x816D0009`) when it is not one. No request is ever live here, as `sceVoiceChatCreateRequest` answers `SIGNED_OUT`, so every other id gets `0x816D0009`, which is what the module answers for it.

- [sceVoiceChatRegisterMicEventHandler, sceVoiceChatUnregisterMicEventHandler, sceVoiceChatRegisterMicEventHandler2 and sceVoiceChatUnregisterMicEventHandler2](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - keep the 13.60 module's two tables of four `(user id, handler, argument)` slots (`0x8d0`, `0x960`, `0x3500`, `0x3590`): after the init check, `0x816D0022` when the mic event mode given to `sceVoiceChatInitialize` (0 for the first pair, 1 for the `2` pair) is not theirs; a user id outside `0x10000000`-`0x3FFFFFFF` or a null handler answers `0x816D0003`; a full table `0x816D0016`, then a registered user `0x816D0015`; an unknown user on unregister `0x816D0014`. `sceVoiceChatInitialize` empties both tables.

- [sceVoiceChatRegisterChannelEventHandler, sceVoiceChatRegisterDaemonEventHandler, sceVoiceChatRegisterMemberEventHandler, sceVoiceChatRegisterPartyUserStateChangedHandler, sceVoiceChatRegisterVoiceEventHandler, the six sceVoiceChatStart*Event, the six sceVoiceChatStop*Event and the eight sceVoiceChatUnregister*Handler other than the mic ones](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - throw through `NotImplemented_nid_no_patch`. The NIDs of these 24 names are in neither the 13.60 libSceVoiceChat module's 37 exports nor any of the 572 files of the 13.60 firmware dump, so no title links to them on that firmware. Their parameter lists are unknown.

## add Silent stubs

- [sceVoiceChatInitialize](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - makes the 13.60 module's checks (`0x160`): `0x816D0002` when already initialized, `0x816D0003` for a null (or here unreadable) parameter, `0x816D0004` unless the 64-bit memory size at offset 0 is nonzero, a multiple of 0x4000 and below 4 GiB, the 28 bytes from offset 0xC are zero and the mic event mode at offset 8 is 0, or 1 for a title built with SDK 10.00 or later. Past them it records the mode and answers 0. The module also maps flexible memory of that size for its heap, reads the title's NP title id and connects to the voice chat daemon; none of that is done, as no voice chat daemon runs here. Closes when: a voice chat service answers the module's daemon requests.

- [sceVoiceChatRegisterHandlers, sceVoiceChatRegisterMicEventHandler and sceVoiceChatRegisterMicEventHandler2](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - keep the handlers and answer 0 past the 13.60 module's checks (`0x880`: init, then a null table answers `0x816D0003`; the 0x30-byte table holds six handler addresses, each registration replacing the last). The module then tells the voice chat daemon which events to send (a bit per non-null handler, or the user for the mic forms) and returns its answer; no daemon runs here, so nothing is sent and no handler is ever called. Closes when: a voice chat service delivers events.

- [sceVoiceChatProcessEvent](../../../core/libs/prx/libSceVoiceChat/Export.cpp) (libSceVoiceChat) - answers `0x816D0001` before initialization and 0 after, without dispatching anything. In the 13.60 module (`0x9d0`) it fetches the daemon's pending events and calls the registered handlers; no daemon runs here, so there is never an event. Closes when: a voice chat service delivers events.
