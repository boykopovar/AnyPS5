# libSceMusicFrameworkInterface

## remove sceMusicFwSkipNext and sceMusicFwSkipPrevious

## remove [Additional exports]

## change X9GN6gWabWM, sceMusicFwGetVolume2 and sceMusicFwInitialize2

- [all 37 sceMusicFw exports and the X9GN6gWabWM alias](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - argument counts, widths and validation follow the 12.70 `libSceMusicFrameworkInterface.sprx` disassembly (sha256 `6d7f951cf78c979bd12f0902d0001afb60258fc08c48674d8638dd38ff7c72c1`, read from disassembly, not measured on a console): null pointers and message sizes above `0x40000` return `0x81797001`, unknown 32-bit handles return `0x81797003`. Twenty-eight exports forward to the same-shaped `sceMediaFw*` export; `GetLoop` replicates the firmware 4-byte temporary copy. Media results go through the firmware error table, whose 14 pairs were read from the module rodata (exact key match, `0x81790FFF` default). Seven exports throw past validation; `Initialize` and `Initialize2` pass `{0x18, 0x3F, 0x2BC}` or the caller's two values to the media `S8+GY2JSXnA` initializer, then reset the handle set.

## add Functional

- [sceMusicFwGetNetworkState, sceMusicFwGetCapability and libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - output sizes are read from the 12.70 disassembly, not measured on a console: the network-state getter copies a 4-byte temporary, the capability getter copies `0x28` bytes, and the `X9GN6gWabWM` wrapper builds a `0x2488`-byte entry through `sceMediaFwGetMediaListEntryInfo`. The media values and layouts behind those bytes are unevidenced, so these three still throw past validation; the loop getter is implemented with the same firmware-exact 4-byte temporary copy because the media layer stores its loop counter.
- [sceMusicFwAddSrc, sceMusicFwRegisterNotifyMessage, sceMusicFwSendMessageAsynchronously and sceMusicFwSendMessageSynchronously](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - only the positions the 12.70 disassembly checks are settled: three null-checked pointers for `AddSrc`; first- and third-pointer null checks for `RegisterNotifyMessage`; and for the two senders a 32-bit message formatted into the payload prefix, a data pointer with a `0x40000`-bounded size, a second bounded size and two trailing pointers for the synchronous form versus one trailing pointer and no second-size check for the asynchronous form. Roles beyond those checks are unverified; the remaining parameters are positional placeholders.

# libSceMediaFrameworkInterface

## add Functional

- [libSceMediaFrameworkInterfaceUnknown_S8_plus_GY2JSXnA_nid_no_patch](../../../core/libs/prx/libSceMediaFrameworkInterface/Export.cpp) (libSceMediaFrameworkInterface) - from the 12.70 disassembly, not measured on a console: an `sceMediaFwInitialize` variant that runs the same internal initializer with a mode byte of 1 instead of 0, and returns `0x81790001` for a null parameter or a non-zero second argument. Like `sceMediaFwInitialize` it only opens the init gate: the parameter block and the mode byte are ignored, and failures of the initializer's sub-steps are not modelled. The name is unresolved.

## change [Additional callable exports]

- [Additional callable exports](../../../core/libs/prx/libSceMediaFrameworkInterface/Export.cpp) (libSceMediaFrameworkInterface) - 177 entries observed in a 3.20-labelled image and a later 13.60-labelled image are import-resolution declarations only. Thirty-one now carry signatures verified against the 12.70 disassembly (sha256 `a97da476136bcc1b07f53ada15c7d71cf1a14894506539d7e6cefa89a6e90cf5`, read from disassembly, not measured on a console): null pointers return `0x81790001`, and past validation every export returns `0x8179000D` until `sceMediaFwInitialize` runs. Six NID aliases resolved to aerolib names and are declared under those names. AddSrc allocates a registry handle into the caller struct, RemoveSrc erases it, volume/muted/loop/shuffle/time accessors use stored per-handle state, and Load, Play, Pause, Stop drive playing/paused flags; time is frozen and IsEnded/IsSeeking report false. The rest throw past the gate; media internals, initial values, output sizes unmeasured.

## change `+teOflV0v-M`

| `sceMediaFwIsStopped` | `+teOflV0v-M` |

## change `-Lf8KOdIynA`

| `sceMediaFwIsSeeking` | `-Lf8KOdIynA` |

## change `3AIbeP-Tj6Q`

| `sceMediaFwSkipPrevious` | `3AIbeP-Tj6Q` |

## change `IBcQZfrqN4M`

| `sceMediaFwSkipNext` | `IBcQZfrqN4M` |

## change `ihT8S4xb7mM`

| `sceMediaFwSendMessageAsynchronously` | `ihT8S4xb7mM` |

## change `zbDNeWDHhTc`

| `sceMediaFwIsEnded` | `zbDNeWDHhTc` |
