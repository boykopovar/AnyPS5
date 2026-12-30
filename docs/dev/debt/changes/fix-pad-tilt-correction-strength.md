# libScePad

## add Functional

- [scePadSetTiltCorrectionState, correction strength](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - read from the disassembly of the 13.60 module and Sony's Windows libScePad 1.9, not measured on a console: while the acceleration is within 0.08 g of 1 g, each report turns the orientation towards gravity by 4% of the remaining angle per 8 ms (at most 8% per report), and an angle whose sine is at most 0.01 is left alone. Here the orientation is updated per read and not per report, so 2% per 4 ms, the DualSense's USB report time, is compounded over the time since the last update without the 8% limit, using the newest sample; this is the project's choice
