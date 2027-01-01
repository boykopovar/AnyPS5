# relinker

## add Functional

- [F16C lowering](../../../core/relinker/codegen/src/x86/F16cLowering.cpp) under `--to-avx` lowers 128/256-bit VCVTPH2PS and VCVTPS2PH (register/memory, immediate/MXCSR rounding) in an integer loop below the red zone, saving RFLAGS, seven GPRs and one scratch YMM. The stubs accumulate and OR into MXCSR the exception status flags hardware sets: IE for signaling NaN, DE for denormal VCVTPS2PH input when DAZ is clear, OE+PE for overflow, UE+PE for inexact tiny results, PE for other inexact results. They do not raise #XM on unmasked exceptions; they set flags and continue. DAZ is honored for VCVTPS2PH and ignored for VCVTPH2PS; FTZ is ignored, matching the SDM and hardware measurements. Precise fault delivery inside a spill sequence is unverified. Tests cover all 65,536 half values for VCVTPH2PS and normal/subnormal/overflow/underflow/NaN/DAZ/FTZ/rounding cases for VCVTPS2PH against an SDM model and host hardware.
