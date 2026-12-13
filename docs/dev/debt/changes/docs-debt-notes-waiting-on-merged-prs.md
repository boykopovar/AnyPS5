# libSceNKWebKit

## change [Security origins]

- [Security origins](../../../core/libs/prx/libSceNKWebKit/src/URL.cpp) (libSceNKWebKit) - `WKSecurityOriginCreateFromString` still throws; URL parsing and default-port normalization (#13766) are not wired into origin creation. Value objects follow [the pinned WebKit source](https://github.com/neonmodder123/PS5-WebKit-11.x/tree/80f77e94c63ee7202eec3d4b5b1a021dd89011ba/Source); console execution and ABI are unverified.

# libSceAppContent

## change [The entitlement-label and mount-point exports of libSceAppContent]

- [The entitlement-label and mount-point exports of libSceAppContent](../../../core/libs/prx/libSceAppContent/Export.cpp) - returning `SCE_APP_CONTENT_ERROR_PARAMETER` for an unreadable entitlement label or mount point, or an unwritable output, via `GuestCopyIn_nid_no_patch` / `GuestCopyOut_nid_no_patch` / `CopyGuestString_nid_no_patch`, is a host-safety fallback preserving host `errno`; console behavior on unmapped guest memory is unmeasured.

# libSceAgcDriver

## change [Guest texture formats without a host format]

- [Guest texture formats without a host format](../../../core/libs/prx/libSceAgcDriver/Graphics/src/TextureFormat.cpp) (libSceAgcDriver) - most defined image formats still have no `kFormatLookup` row and throw `unsupported guest texture format`. Depth-stencil 8_24 (141-142) and X24_8_32 (145-146) map to D24_UNORM_S8_UINT and D32_SFLOAT_S8_UINT, but a sampled depth-stencil T# needs depth/stencil-aspect views; 24_8 (143-144) has no Vulkan format. GB_GR (147) and BG_RG (151) map to B8G8R8G8_422_UNORM and G8B8G8R8_422_UNORM but pack two texels per element, which `copyTexelsPerElement` cannot express; their SNORM, UINT and SRGB variants (148-150, 152-154) have no Vulkan format, nor do 138-140, FMASK (156-168) and MM_* (265-284). Names follow [PAL's gfx10_3 table](https://github.com/GPUOpen-Drivers/pal/blob/dev/tools/generate/formats/data/gfx10_3.yaml) and Mesa's `ac_translate_tex_dataformat`; console usage is unmeasured.
