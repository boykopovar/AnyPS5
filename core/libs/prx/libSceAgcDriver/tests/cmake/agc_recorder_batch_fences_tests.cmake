add_test_executable(agc_recorder_batch_fences_tests EXCLUDE_FROM_ALL tests/RecorderBatchFences.cpp)
target_include_directories(agc_recorder_batch_fences_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_recorder_batch_fences_tests PRIVATE libSceAgcDriver libc)
set_target_properties(agc_recorder_batch_fences_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_recorder_batch_fences_tests)
if(BUILD_TESTING AND (MINGW OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SIZEOF_VOID_P EQUAL 8)))
    target_compile_definitions(agc_recorder_batch_fences_tests PRIVATE APS5_AGC_ALLOCATION_COUNT=1)
endif()

if(BUILD_TESTING)
    set_target_properties(agc_recorder_batch_fences_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_recorder_batch_fences COMMAND agc_recorder_batch_fences_tests)
    set_tests_properties(agc_recorder_batch_fences PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_recorder_batch_fences PROPERTIES ENVIRONMENT "APS5_UNLOCKED_HOOK_SETTLE=1;APS5_UNLOCKED_FLIP_SETTLE=1"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_batch_fences_locked COMMAND agc_recorder_batch_fences_tests --locked)
        set_tests_properties(agc_recorder_batch_fences_locked PROPERTIES TIMEOUT 30
            ENVIRONMENT_MODIFICATION "APS5_UNLOCKED_HOOK_SETTLE=unset:;APS5_UNLOCKED_FLIP_SETTLE=unset:;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_batch_fences_hook_only COMMAND agc_recorder_batch_fences_tests --hook-only)
        set_tests_properties(agc_recorder_batch_fences_hook_only PROPERTIES ENVIRONMENT "APS5_UNLOCKED_HOOK_SETTLE=1" TIMEOUT 30
            ENVIRONMENT_MODIFICATION "APS5_UNLOCKED_FLIP_SETTLE=unset:;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_batch_fences_flip_only COMMAND agc_recorder_batch_fences_tests --flip-only)
        set_tests_properties(agc_recorder_batch_fences_flip_only PROPERTIES ENVIRONMENT "APS5_UNLOCKED_FLIP_SETTLE=1" TIMEOUT 30
            ENVIRONMENT_MODIFICATION "APS5_UNLOCKED_HOOK_SETTLE=unset:;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_batch_fences_no_sync_through COMMAND agc_recorder_batch_fences_tests --no-sync-through)
        set_tests_properties(agc_recorder_batch_fences_no_sync_through PROPERTIES ENVIRONMENT "APS5_NO_SYNC_THROUGH=1;APS5_UNLOCKED_HOOK_SETTLE=1" TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_ledger_threads COMMAND agc_recorder_batch_fences_tests --ledger-threads)
        set_tests_properties(agc_recorder_ledger_threads PROPERTIES ENVIRONMENT "APS5_ASSERT_GPU_LOCK=1;APS5_UNLOCKED_HOOK_SETTLE=1;APS5_UNLOCKED_FLIP_SETTLE=1" TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        set(recorder_lock_violation_order "takes the GPU mutex under the recorder mutex")
        set(recorder_lock_violation_twice "takes the recorder mutex twice")
        set(recorder_lock_violation_hook "is reached under the recorder mutex")
        set(recorder_lock_violation_unlocked-write "writes the batch ledger without both")
        foreach(violation order twice hook unlocked-write)
            add_test(NAME agc_recorder_lock_${violation}_aborts COMMAND agc_recorder_batch_fences_tests --lock-violation ${violation})
            set_tests_properties(agc_recorder_lock_${violation}_aborts PROPERTIES ENVIRONMENT "APS5_ASSERT_GPU_LOCK=1" TIMEOUT 30
                PASS_REGULAR_EXPRESSION "\\[lock\\] ASSERT: .*${recorder_lock_violation_${violation}}"
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endforeach()
        if(CMAKE_BUILD_TYPE MATCHES "^(Release|RelWithDebInfo|MinSizeRel)$")
            add_test(NAME agc_recorder_lock_order_unchecked COMMAND agc_recorder_batch_fences_tests --lock-violation order)
            set_tests_properties(agc_recorder_lock_order_unchecked PROPERTIES TIMEOUT 30
                PASS_REGULAR_EXPRESSION "lock violation order went unnoticed" FAIL_REGULAR_EXPRESSION "ASSERT"
                ENVIRONMENT_MODIFICATION "APS5_ASSERT_GPU_LOCK=unset:;APS5_ASSERT_LOCK_ORDER=unset:;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
endif()
