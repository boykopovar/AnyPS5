if(BUILD_TESTING)
    set_tests_properties(agc_driver_storage_cache_budget agc_driver_storage_cache_entries PROPERTIES TIMEOUT 30)
    set_property(TEST agc_driver_storage_cache_budget APPEND PROPERTY ENVIRONMENT "APS5_NO_IMAGE_SLABS=1")
    add_test(NAME agc_driver_storage_cache_budget_slabs COMMAND agc_driver_storage_cache_budget_tests --budget-only)
    set_tests_properties(agc_driver_storage_cache_budget_slabs PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_cache_budget_slabs PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_storage_cache_retained_batch COMMAND agc_driver_storage_cache_budget_tests --retained-batch)
    set_tests_properties(agc_driver_storage_cache_retained_batch PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_storage_cache_stalled_release COMMAND agc_driver_storage_cache_budget_tests --stalled)
    add_test(NAME agc_driver_storage_cache_stalled_release_unset COMMAND agc_driver_storage_cache_budget_tests --stalled-unset)
    set_tests_properties(agc_driver_storage_cache_stalled_release agc_driver_storage_cache_stalled_release_unset PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_IMAGE_SLABS=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_storage_cache_entries_unlimited COMMAND agc_driver_storage_cache_entries_tests --unlimited)
    set_tests_properties(agc_driver_storage_cache_entries_unlimited PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_storage_cache_entries_profile COMMAND agc_driver_storage_cache_entries_tests --profile)
    set_tests_properties(agc_driver_storage_cache_entries_profile PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
        PASS_REGULAR_EXPRESSION "write-backs by reason .count/MiB.: .*entry cap 2/.*evictions by reason .count/MiB flushed.: .*entry cap 2/"
        FAIL_REGULAR_EXPRESSION "entry limit test failed")
    add_test(NAME agc_driver_storage_cache_entries_in_use COMMAND agc_driver_storage_cache_entries_tests --in-use)
    add_test(NAME agc_driver_storage_cache_entries_in_use_budget COMMAND agc_driver_storage_cache_entries_tests --in-use-budget)
    set_tests_properties(agc_driver_storage_cache_entries_in_use agc_driver_storage_cache_entries_in_use_budget PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_cache_retained_batch agc_driver_storage_cache_stalled_release agc_driver_storage_cache_stalled_release_unset agc_driver_storage_cache_entries_unlimited agc_driver_storage_cache_entries_profile agc_driver_storage_cache_entries_in_use agc_driver_storage_cache_entries_in_use_budget PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
