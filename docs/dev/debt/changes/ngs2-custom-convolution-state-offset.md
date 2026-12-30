# libSceNgs2.native

## add Functional

- [NGS2 custom Convolution state offset](../../../core/libs/prx/libSceNgs2.native/src/Rack.cpp) - [Dean's PS5 firmware 13.60 run](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-7600948215) measured creation only. Offset 0 returned `0x804A8301` and offset 8 succeeded. Both native custom submixer creation paths reject offset 0 for Convolution `0x23` with [64 bytes of state](https://github.com/boykopovar/AnyPS5/issues/8039#issuecomment-6294323150). Other offsets, alignment, error precedence and size queries remain unverified. The check leaves zero-size state, PS4 and rendering unchanged.
