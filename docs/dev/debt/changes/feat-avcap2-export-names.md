# libSceAvcap2

## change `1Xp85wUaVTE`

| `sceAvcap2ReadHaptic` | `1Xp85wUaVTE` |

## change `4hkuDvkGu7U`

| `sceAvcap2DisableScanInEncode` | `4hkuDvkGu7U` |

## change `HrGLkn9o4MY`

| `sceAvcap2EnableScanInEncode` | `HrGLkn9o4MY` |

## change `Tzk7-W5mp0A`

| `sceAvcap2OpenHaptic` | `Tzk7-W5mp0A` |

## change `iy6ZcsdeoMk`

| `sceAvcap2SetVideoBitrate` | `iy6ZcsdeoMk` |

## change `117ggZLcGc0`

| `sceAvcap2GetVideoEncoderCapability` | `117ggZLcGc0` |

## change `Ez6n05jUI1U`

| `sceAvcap2RequestSkipFrame` | `Ez6n05jUI1U` |

## change `NEY5WpUI0Io`

| `sceAvcap2ChangeScanInResolution` | `NEY5WpUI0Io` |

## change [Later callable exports]

- [Later callable exports](../../../core/libs/prx/libSceAvcap2/Export.cpp) - the function exports of `libSceAvcap2` listed below throw through `NotImplemented_nid_no_patch` on every call; their parameter lists, return types and behavior are unknown, and the parameterless `int` declarations only resolve imports. The [PS5 13.60 export inventory](https://github.com/xdCloudy/PS5-13.60-Function-Stub-Library/blob/ba1933f305f1934ed2a12c94479a977844bdbe5a/data/firmware-13.60/libsceavcap2-9035a2a4ef.jsonl) lists them as function exports of the 13.60-labelled image only, not of its 3.20 reference; the label does not authenticate retail firmware. `sceAvcap2ReadVideo3` is not in the pinned NID database; the [ps5rs catalogue](https://github.com/claimore22/ps5rs/blob/5f252a658ff470bcb2b6cd15205fd8ca64ae4477/data/nids.csv) gives it for `TyUnv8GHF0o`, and the name hashes to that NID. Neither source names the others. `sceAvcap2ChangeScanInResolution`, `sceAvcap2GetVideoEncoderCapability` and `sceAvcap2RequestSkipFrame` are named by NID hash; `B+6003nL0AI` has no known name and uses a literal NID alias.

## add Unknown function info

- [sceAvcap2OpenHaptic, sceAvcap2ReadHaptic, sceAvcap2ChangeScanInResolution, sceAvcap2GetVideoEncoderCapability, sceAvcap2RequestSkipFrame, sceAvcap2SetVideoBitrate, sceAvcap2DisableScanInEncode, sceAvcap2EnableScanInEncode](../../../core/libs/prx/libSceAvcap2/Export.cpp) (libSceAvcap2) - unknown signatures and behavior; every call throws. The names come from the [ProsperoSunshine export notes](https://github.com/Darkatek7/ProsperoSunshine/blob/8f05e5cbc3cf1c72eca77bb81caaa350cf87bc78/docs/re/avcap2-exports.md) and each hashes to its NID; the notes' signatures are read from firmware 13.00 disassembly and are not adopted here. Nothing was measured on a console for this entry.
