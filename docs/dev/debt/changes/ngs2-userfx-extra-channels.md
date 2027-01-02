# libSceNgs2.native

## change [NGS2 custom UserFx]

- [NGS2 custom UserFx](../../../core/libs/prx/libSceNgs2.native/src/Custom.cpp) - Sample storage uses separate buffers, so channel address spacing differs from PS5. Not every routing was measured. Errors and reentry remain unverified. Non-null module options throw. The 48-byte context, initial flags and extra channels follow [13.590.001 console runs, section C](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6792157201). With source and extra both 0 the second buffer starts at slot 37, otherwise extra pointers follow the source channels, aliasing them for equal ids. The handler works on source between two copies to dest. Module 0x19, its 40-byte parameter with handler and three data words, and id `0x40001900 | index` follow [the 12.70 reading](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6319332943). Custom sampler 0x4001 uses one buffer.
