if(BUILD_TESTING)
    foreach(extraMipMode IN ITEMS recorded immediate readback clearmip mirror single-pass layer-borrow)
        string(REPLACE "-" "_" extraMipTestMode "${extraMipMode}")
        add_test(NAME agc_driver_extra_mip_${extraMipTestMode} COMMAND agc_driver_extra_mip_color_target_tests --${extraMipMode})
        set_tests_properties(agc_driver_extra_mip_${extraMipTestMode} PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}"
                FAIL_REGULAR_EXPRESSION "VUID-|SYNC-HAZARD-")
        if(WIN32)
            set_tests_properties(agc_driver_extra_mip_${extraMipTestMode} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_tests_properties(agc_driver_extra_mip_color_target agc_driver_view_past_last_mip PROPERTIES FAIL_REGULAR_EXPRESSION "VUID-|SYNC-HAZARD-")
    set_property(TEST agc_driver_extra_mip_recorded APPEND PROPERTY ENVIRONMENT "APS5_PROFILE_DRAW=1")
    set_property(TEST agc_driver_extra_mip_immediate APPEND PROPERTY ENVIRONMENT "APS5_SYNC_DRAWS=1;APS5_PROFILE_DRAW=1")
    set_property(TEST agc_driver_extra_mip_readback APPEND PROPERTY ENVIRONMENT
            "APS5_DUMP_STORAGE=4x2x2:20;APS5_DUMP_STORAGE_GATE=extra-mip-readback.ready")
endif()
