if(BUILD_TESTING)
    add_test_executable(agc_pipeline_warm_policy_tests tests/PipelineWarmPolicy.cpp)
    target_include_directories(agc_pipeline_warm_policy_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )
    target_link_libraries(agc_pipeline_warm_policy_tests PRIVATE libSceAgcDriver libc)
    set_target_properties(agc_pipeline_warm_policy_tests PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_pipeline_warm_policy_tests)
    foreach(agcRuntimeFields IN ITEMS 0 1)
        set(agcWarmPolicyTest agc_pipeline_warm_policy)
        if(agcRuntimeFields)
            string(APPEND agcWarmPolicyTest _descriptor_fields)
        endif()
        add_test(NAME ${agcWarmPolicyTest} COMMAND agc_pipeline_warm_policy_tests)
        set_tests_properties(${agcWarmPolicyTest} PROPERTIES TIMEOUT 30 ENVIRONMENT "APS5_RUNTIME_DESCRIPTOR_FIELDS=${agcRuntimeFields}")
        if(WIN32)
            set_tests_properties(${agcWarmPolicyTest} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endif()
