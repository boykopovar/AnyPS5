# libSceNKWebKit

## add Unknown function info

- [WebSocketFrame, HitTestLocation, TextureMapperFPSCounter, GregorianDateTime and 3.20 ProtectionSpaceBase constructors](../../../core/libs/prx/libSceNKWebKit/src/WebSocketFrame.cpp) (libSceNKWebKit) - console fault behaviour for unmapped, unreadable or unwritable guest pointers is unverified. The constructors keep the existing null `std::invalid_argument` checks, copy guest `self`, `FloatPoint` and `WTF::String` storage through `GuestCopyIn` / `GuestCopyOut`, and call `GuestFault_nid_no_patch` named for the export the title called. Closes when: compared with a console module.
