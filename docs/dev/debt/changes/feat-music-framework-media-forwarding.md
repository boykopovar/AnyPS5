# libSceMusicFrameworkInterface

## remove sceMusicFwSkipNext and sceMusicFwSkipPrevious

## remove [Additional exports]

## change X9GN6gWabWM, sceMusicFwGetVolume2 and sceMusicFwInitialize2

- [all 37 sceMusicFw exports and the X9GN6gWabWM alias](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - argument counts, widths and validation follow the 12.70 `libSceMusicFrameworkInterface.sprx` disassembly (sha256 `6d7f951cf78c979bd12f0902d0001afb60258fc08c48674d8638dd38ff7c72c1`, read from disassembly, not measured on a console): null pointers and message sizes above `0x40000` return `0x81797001`, unknown 32-bit handles return `0x81797003`. Twenty-six exports forward to the same-shaped `sceMediaFw*` export, which still throws through `NotImplemented_nid_no_patch` here. The firmware maps media results through an error table this implementation does not replicate, so forwarded results pass through untranslated. Nine exports throw past validation; `Initialize` and `Initialize2` reset the handle set and return 0.

## add Functional

- [sceMusicFwGetLoop, sceMusicFwGetNetworkState, sceMusicFwGetCapability and libSceMusicFrameworkInterfaceUnknown_X9GN6gWabWM_nid_no_patch](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - output sizes are read from the 12.70 disassembly, not measured on a console: the loop and network-state getters copy a 4-byte temporary, the capability getter copies `0x28` bytes, and the `X9GN6gWabWM` wrapper builds a `0x2488`-byte entry through `sceMediaFwGetMediaListEntryInfo`. The layouts behind those bytes are unverified, so the outputs stay `void*` except for the two 4-byte getters.
- [sceMusicFwAddSrc, sceMusicFwRegisterNotifyMessage, sceMusicFwSendMessageAsynchronously and sceMusicFwSendMessageSynchronously](../../../core/libs/prx/libSceMusicFrameworkInterface/Export.cpp) (libSceMusicFrameworkInterface) - only the positions the 12.70 disassembly checks are settled: three null-checked pointers for `AddSrc`; first- and third-pointer null checks for `RegisterNotifyMessage`; and for the two senders a 32-bit message formatted into the payload prefix, a data pointer with a `0x40000`-bounded size, a second bounded size and two trailing pointers for the synchronous form versus one trailing pointer and no second-size check for the asynchronous form. Roles beyond those checks are unverified; the remaining parameters are positional placeholders.

# libSceMediaFrameworkInterface

## change [Additional callable exports]

- [Additional callable exports](../../../core/libs/prx/libSceMediaFrameworkInterface/Export.cpp) (libSceMediaFrameworkInterface) - 177 entries observed in a 3.20-labelled image and a later 13.60-labelled image are import-resolution declarations only. Neither image label authenticates a retail firmware version. Thirty-one of them now carry signatures verified against the 12.70 `libSceMediaFrameworkInterface.sprx` disassembly (sha256 `a97da476136bcc1b07f53ada15c7d71cf1a14894506539d7e6cefa89a6e90cf5`, read from disassembly, not measured on a console); the rest keep parameterless `int` placeholders, not verified ABI contracts. Six NID aliases resolved to aerolib names (`sceMediaFwIsEnded`, `sceMediaFwIsSeeking`, `sceMediaFwIsStopped`, `sceMediaFwSkipNext`, `sceMediaFwSkipPrevious` and `sceMediaFwSendMessageAsynchronously`) and are declared under those names. Every entry still throws through `NotImplemented_nid_no_patch`; no runtime functionality is implemented.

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
