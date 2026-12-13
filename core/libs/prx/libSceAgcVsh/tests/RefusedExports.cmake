set(refused_exports
    sceAgcAcbAcquireMem
    sceAgcAcbAtomicGds
    sceAgcAcbAtomicMem
    sceAgcAcbCopyData
    sceAgcAcbDmaData
    sceAgcAcbJump
    sceAgcAcbPrimeUtcl2
    sceAgcAcbResetQueue
    sceAgcAcbRewind
    sceAgcAcbSetFlip
    sceAgcAcbSetMarker
    sceAgcAcbWaitRegMem
    sceAgcAcbWaitUntilSafeForRendering
    sceAgcAcbWriteData
    sceAgcCbMemSemaphore
    sceAgcDcbAtomicGds
    sceAgcDcbContextStateOp
    sceAgcDcbResetQueue
    sceAgcDcbSetFlip
    sceAgcDcbWaitUntilSafeForRendering
    sceAgcGetRegisterDefaults
    sceAgcGetRegisterDefaultsInternal
    sceAgcSuspendPoint
    sceAgcSuspendPointAndCheckStatus
)

foreach(export IN LISTS refused_exports)
    execute_process(COMMAND "${TEST_EXE}" "${export}"
        RESULT_VARIABLE result
        OUTPUT_VARIABLE output
        ERROR_VARIABLE error)
    if(NOT "${output}${error}" MATCHES "${export}\\(\\) is not allowed to be called from agc vsh\\.")
        message(FATAL_ERROR "${export} did not report the Vsh trap (exit ${result}):\n${output}\n${error}")
    endif()
endforeach()
