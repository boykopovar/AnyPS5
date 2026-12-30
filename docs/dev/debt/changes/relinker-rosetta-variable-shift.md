# relinker

## add Functional

- Under Rosetta (M5, macOS 26.6.2), VPSRLVQ and VPSLLVQ read only the low 32 bits of each 64-bit count: a count with a nonzero upper half and a low half below 64 shifts by the low half instead of giving 0. `--to-rosetta` leaves both instructions in place ([matcher](../../../core/relinker/codegen/src/x86/Amd64OnlyInstructionMatcher.cpp)), so a title that uses such a count gets a wrong element; none has been observed, and titles were not searched for one. VPSRLVD, VPSLLVD, VPSRAVD and the uniform VPSRLQ and VPSLLQ gave the SDM result for every count tried. The [variable shift test](../../../core/relinker/codegen/tests/VariableShiftLoweringTests.cpp) accepts either result from the host instruction under Rosetta.
