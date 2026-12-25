if(BUILD_TESTING AND TARGET agc_driver_dispatch_cache_defaults_tests)
    function(agc_add_dispatch_cache_defaults_test agcTestName agcEnvironment agcBytes agcEntries)
        add_test(NAME ${agcTestName} COMMAND agc_driver_dispatch_cache_defaults_tests expect ${agcBytes} ${agcEntries})
        set(agcModifications
                "ANYPS5_NO_SHADER_CACHE=set:1"
                "APS5_DISPATCH_CACHE_BYTES=unset:"
                "APS5_DISPATCH_CACHE_ENTRIES=unset:"
                "APS5_DISPATCH_STAMP_VALIDATE=unset:"
                "APS5_DISPATCH_VARIANTS=unset:")
        foreach(agcSetting IN LISTS agcEnvironment)
            string(REPLACE "=" "=set:" agcModification "${agcSetting}")
            list(APPEND agcModifications "${agcModification}")
        endforeach()
        if(WIN32)
            list(APPEND agcModifications "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
        set_tests_properties(${agcTestName} PROPERTIES TIMEOUT 20
                ENVIRONMENT_MODIFICATION "${agcModifications}" SKIP_RETURN_CODE 77)
    endfunction()

    agc_add_dispatch_cache_defaults_test(agc_driver_dispatch_cache_defaults_budget_256m
            "APS5_DISPATCH_CACHE_BYTES=268435456" 268435456 65536)
    agc_add_dispatch_cache_defaults_test(agc_driver_dispatch_cache_defaults_budget_8m
            "APS5_DISPATCH_CACHE_BYTES=8388608" 8388608 8192)
    agc_add_dispatch_cache_defaults_test(agc_driver_dispatch_cache_defaults_budget_8m_two_variants
            "APS5_DISPATCH_CACHE_BYTES=8388608;APS5_DISPATCH_VARIANTS=2" 8388608 16384)
    agc_add_dispatch_cache_defaults_test(agc_driver_dispatch_cache_defaults_entries_override
            "APS5_DISPATCH_CACHE_BYTES=1073741824;APS5_DISPATCH_CACHE_ENTRIES=12345" 1073741824 12345)
    agc_add_dispatch_cache_defaults_test(agc_driver_dispatch_cache_defaults_stamp_validate
            "APS5_DISPATCH_CACHE_BYTES=1073741824;APS5_DISPATCH_STAMP_VALIDATE=1" 1073741824 4096)
endif()
