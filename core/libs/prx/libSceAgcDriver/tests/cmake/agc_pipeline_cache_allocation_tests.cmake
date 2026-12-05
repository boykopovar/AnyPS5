add_test_executable(agc_pipeline_cache_allocation_tests EXCLUDE_FROM_ALL tests/PipelineCacheFailures.cpp
    Graphics/src/PipelineCache.cpp tests/AllocationFailure.cpp)
target_include_directories(agc_pipeline_cache_allocation_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/core/shader/recompiler ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_pipeline_cache_allocation_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_pipeline_cache_allocation_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_pipeline_cache_allocation_tests)

if(BUILD_TESTING)
    set_target_properties(agc_pipeline_cache_allocation_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    foreach(mode startup now busy destructor worker)
        add_test(NAME agc_pipeline_cache_allocation_${mode} COMMAND agc_pipeline_cache_allocation_tests ${mode})
        set_tests_properties(agc_pipeline_cache_allocation_${mode} PROPERTIES TIMEOUT 25)
        if(WIN32)
            set_tests_properties(agc_pipeline_cache_allocation_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_pipeline_cache_first_save COMMAND agc_pipeline_cache_allocation_tests first-save)
    set_tests_properties(agc_pipeline_cache_first_save PROPERTIES TIMEOUT 25)
    add_test(NAME agc_pipeline_cache_concurrent_save
        COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_LIST_DIR}/../PipelineCacheConcurrentSave.cmake"
            "$<TARGET_FILE:agc_pipeline_cache_allocation_tests>" "${CMAKE_CURRENT_BINARY_DIR}")
    set_tests_properties(agc_pipeline_cache_concurrent_save PROPERTIES TIMEOUT 25)
    if(WIN32)
        set_tests_properties(agc_pipeline_cache_concurrent_save PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_pipeline_cache_external_merge COMMAND agc_pipeline_cache_allocation_tests external-merge)
    set_tests_properties(agc_pipeline_cache_external_merge PROPERTIES TIMEOUT 25)
    add_test(NAME agc_pipeline_cache_setting COMMAND agc_pipeline_cache_allocation_tests setting)
    set_tests_properties(agc_pipeline_cache_setting PROPERTIES TIMEOUT 25)
    add_test(NAME agc_pipeline_cache_put_off COMMAND agc_pipeline_cache_allocation_tests put-off)
    set_tests_properties(agc_pipeline_cache_put_off PROPERTIES TIMEOUT 25)
    if(WIN32)
        set_tests_properties(agc_pipeline_cache_first_save agc_pipeline_cache_external_merge agc_pipeline_cache_setting agc_pipeline_cache_put_off PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        add_test(NAME agc_pipeline_cache_read_retry COMMAND agc_pipeline_cache_allocation_tests read-retry)
        set_tests_properties(agc_pipeline_cache_read_retry PROPERTIES TIMEOUT 25 ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        foreach(mode mapped mapped-low-memory mapped-default mapped-no-slot mapped-no-protection mapped-no-helper mapped-working-set mapped-stress mapped-starved)
            string(REPLACE "-" "_" name ${mode})
            add_test(NAME agc_pipeline_cache_${name} COMMAND agc_pipeline_cache_allocation_tests ${mode})
            set_tests_properties(agc_pipeline_cache_${name} PROPERTIES TIMEOUT 25 ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endforeach()
    endif()
endif()
