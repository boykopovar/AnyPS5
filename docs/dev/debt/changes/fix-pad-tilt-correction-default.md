# libScePad

## add Unknown function info

- [scePadSetTiltCorrectionState default](../../../core/libs/prx/libScePad/src/PadState.cpp) (libScePad) - tilt correction starts off on every port. The default is read from the disassembly of the 13.60 module, which sets a handle's motion settings to 8 at open and close (bit 0 tilt correction, bit 1 the angular velocity deadband, bit 3 the motion sensor) and corrects the tilt only while bit 0 is set, and Sony's Windows libScePad 1.9 also starts with it off. Neither is measured on a console, and what the kernel does by itself is unknown. The setting is kept per port and does not go back to off when a handle is closed, unlike in the module
