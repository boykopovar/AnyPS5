# shader

## add Functional

- [Runtime image descriptor fields](../../../core/shader/recompiler/Optimization/src/BindingAllocator.cpp) are opt-in. The recompiler still specializes normalized-value handling, D16 rounding, store quantization, FMASK format, minimum LOD, storage-read pairing, comparison state, gather shapes and dynamic storage mip count. Programs that exceed the descriptor budget or need an unavailable placeholder use specialized image and sampler bindings. Table capacity checks can be conservative on devices whose tables need update-after-bind.
