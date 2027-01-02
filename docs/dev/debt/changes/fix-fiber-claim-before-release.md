# libSceFiber

## add Functional

- [sceFiberFinalize and sceFiberInitialize over an existing fiber](../../../core/libs/prx/libSceFiber/Export.cpp) claim the fiber before releasing its host stack, so a `sceFiberRun` or `sceFiberSwitch` of it from another thread returns SCE_FIBER_ERROR_STATE, and the attach-context forms return SCE_FIBER_ERROR_INVALID. The claim follows the compare-exchange in shadPS4's [finalize](https://github.com/shadps4-emu/shadPS4/blob/f68923fe807f657348e6719ce658bcbd0a2b1c72/src/core/libraries/fiber/fiber.cpp#L252-L255); the console's result for the overlap is not measured.
