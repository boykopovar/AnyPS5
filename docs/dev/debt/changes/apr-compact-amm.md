# libkernel

## add Functional

- [Apr::_execute marker-2/6 compact records](../../../core/libs/prx/libkernel/Apr/src/Apr.cpp) (libkernel) - two 4-byte compact records `libSceAmpr` emits inline during PRT setup are consumed without applying any effect: marker `2` (`0x_002`, framing) and marker `6` (`0x_006`, a trailer after `AmmMapAsPrt`). Each has a 4-bit value field (bits 12-15) but no address, and the side-effects are unmeasured, so `_execute` only advances past them. Closes when a hardware probe shows whether such a record writes guest memory — and if so its target and value — or confirms it is a pure ordering fence.
