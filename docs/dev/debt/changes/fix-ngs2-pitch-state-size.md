# libSceNgs2.native

## add Functional

- [NGS2 custom PitchShift state size](../../../core/libs/prx/libSceNgs2.native/src/Rack.cpp) - Error precedence, `state_offset`, state sizes outside the tested set and earlier firmware behaviour are unmeasured. [Dean's PS5 firmware 13.60 run](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215) found that native rack creation accepted 0 bytes and returned `0x804A8302` for 8, 16, 32 and 64 bytes. [The 12.70 module analysis](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6294323150) listed 8 bytes of state.
