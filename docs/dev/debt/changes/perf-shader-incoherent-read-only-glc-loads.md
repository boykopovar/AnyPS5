# shader

## add Functional

- [Read-only GLC and DLC loads](../../../core/shader/recompiler/SpirvBackend/src/SpirvSpecialization.cpp) (shader recompiler) - a GLC or DLC buffer load can miss a buffer store that another stage of the same draw makes, such as a vertex shader store read by the fragment shader: `UseIncoherentReadOnlyLoads` checks one module. When no reachable block of a module writes a storage buffer, a physical storage buffer or a texel buffer, it reads the module's GLC and DLC loads through the buffer array without `Coherent` and drops their `Volatile`; a load inside a loop, or in a function a loop calls, keeps both. Earlier draws and dispatches are ordered by barriers. A write another queue makes while the draw runs can also be missed, which a console load outside a loop sees only by timing. No title is known to pass data between the stages of one draw this way. Closes when: the check covers every stage of a pipeline.

## change [Coherent buffer loads]

- [Coherent buffer loads](../../../core/shader/recompiler/SpirvBackend/src/SpirvRuntimeBuffer.cpp) (shader recompiler) - a `glc` buffer load is a `Volatile` `OpLoad` on the coherent binding, except in a program whose reads the read-only GLC and DLC loads entry moves off it. The RX 6750 XT Windows driver ignores `Volatile` there: its ISA (`VK_KHR_pipeline_executable_properties`) keeps no load in a loop that waits for another workgroup's flag, so the loop never ends (in a retail title's scan) and the device is lost. `APS5_COHERENT_ATOMIC_LOADS=1` emits device-scope relaxed `OpAtomicLoad`, as the address-based path does; the [test](../../../core/libs/prx/libSceAgcDriver/tests/execution/CoherentAtomicLoads.cpp) and that scan complete with it. Off by default pending wider testing. Closes when: on by default.
