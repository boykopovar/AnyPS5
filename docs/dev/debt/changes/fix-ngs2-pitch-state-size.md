# libSceNgs2.native

## add Functional

- [NGS2 custom PitchShift state size](../../../core/libs/prx/libSceNgs2.native/src/Rack.cpp) - [Dean's PS5 firmware 13.60 run](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215) measured native creation only: PitchShift `0x20` accepted state size 0 and returned `0x804A8302` for 8, 16, 32 and 64, whereas [fma-rc's 12.70 module reading](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6294323150) listed 8. Both native creation APIs now reject nonzero `state_size` for PitchShift on custom sampler (`0x4001`) and custom submixer (`0x4002`) racks after `Ngs2CheckCustomRack` and before allocation. Size queries, PS4, custom mastering, invalid-option error precedence and rendering remain unchanged; error precedence, earlier firmware behavior, other state sizes and `state_offset` remain unverified.
