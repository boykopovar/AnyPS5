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
        set_tests_properties(agc_recorder_batch_fences PROPERTIES ENVIRONMENT "APS5_UNLOCKED_HOOK_SETTLE=1"
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_batch_fences_locked COMMAND agc_recorder_batch_fences_tests --locked)
        set_tests_properties(agc_recorder_batch_fences_locked PROPERTIES TIMEOUT 30
            ENVIRONMENT_MODIFICATION "APS5_UNLOCKED_HOOK_SETTLE=unset:;PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_recorder_batch_fences_no_sync_through COMMAND agc_recorder_batch_fences_tests --no-sync-through)
        set_tests_properties(agc_recorder_batch_fences_no_sync_through PROPERTIES ENVIRONMENT "APS5_NO_SYNC_THROUGH=1;APS5_UNLOCKED_HOOK_SETTLE=1" TIMEOUT 30
            ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
