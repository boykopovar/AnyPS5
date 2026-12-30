if(BUILD_TESTING)
    foreach(mode point linear)
        add_test(NAME agc_driver_image_sample_skip_degamma_${mode} COMMAND agc_driver_image_sample_force_degamma_tests --skip-${mode})
        set_tests_properties(agc_driver_image_sample_skip_degamma_${mode} PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30)
        add_test(NAME agc_driver_image_sample_skip_degamma_${mode}_uncached COMMAND agc_driver_image_sample_force_degamma_tests --skip-${mode})
        set_tests_properties(agc_driver_image_sample_skip_degamma_${mode}_uncached PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_TEXTURE_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 30)
        if(WIN32)
            set_tests_properties(agc_driver_image_sample_skip_degamma_${mode} agc_driver_image_sample_skip_degamma_${mode}_uncached PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    add_test(NAME agc_driver_image_sample_skip_degamma_composed COMMAND agc_driver_image_sample_force_degamma_tests --skip-composed)
    set_tests_properties(agc_driver_image_sample_skip_degamma_composed PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_WRITE_WATCH_IMPORTS=watch;APS5_NO_SAMPLED_FROM_STORAGE=1;APS5_ASSERT_GPU_LOCK=1;APS5_BARRIER_VALIDATE=1" SKIP_RETURN_CODE 77 TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_image_sample_skip_degamma_composed PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
