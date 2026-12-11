# libSceAgcDriver

## add Native multisampled D32S8 depth copies

- [Multisampled D32S8 depth copies on llvmpipe](../../../core/libs/prx/libSceAgcDriver/Execution/include/MultisampleStencilDepthCopy.hpp) (libSceAgcDriver) - Mesa lavapipe before 26.2.6 loses samples 1 to n-1 in a vkCmdCopyImage between the depth aspect of a multisampled D32_SFLOAT_S8_UINT image and a multisampled R32_SFLOAT image (measured with 4 samples on Mesa 26.2.4, LLVM 22.1.2; its special case for these copies of differing block size maps only sample 0, fixed by Mesa commit 14a29869524 in 26.2.6 and later), so llvmpipe with a driver version below 26.2.6 takes the staging buffer path for those copies. Not verified: other sample counts, D16_S8 and D24_S8, Mesa 26.1.x or later branches that may have backported the fix, and whether the fix is independent of the LLVM version
