if(NOT ANYPS5_AGC_EXECUTION_TESTS OR "PooledBufferRange" IN_LIST ANYPS5_AGC_EXECUTION_TESTS)
    add_test(NAME agc_driver_pooled_buffer_robust_read COMMAND agc_driver_pooled_buffer_range_tests --robust-only)
    set_tests_properties(agc_driver_pooled_buffer_robust_read PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_pooled_buffer_robust_read PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    target_sources(agc_driver_pooled_buffer_range_tests PRIVATE
            Graphics/src/BufferPool.cpp Graphics/src/Resources.cpp tests/AllocationFailure.cpp tests/CommandBatchFailure.cpp)
endif()
