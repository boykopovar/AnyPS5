if(BUILD_TESTING)
    add_test(NAME agc_driver_array_layer_target_cpu COMMAND agc_driver_array_layer_target_tests)
    set_tests_properties(agc_driver_array_layer_target_cpu PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_array_layer_borrow COMMAND agc_driver_array_layer_target_tests --layer-borrow)
    set_tests_properties(agc_driver_array_layer_borrow PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_array_layer_borrow_off COMMAND agc_driver_array_layer_target_tests --layer-borrow)
    set_tests_properties(agc_driver_array_layer_borrow_off PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_ALIAS_BORROW=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_array_layer_borrow_beside_upload COMMAND agc_driver_array_layer_target_tests --borrow-beside-upload)
    set_tests_properties(agc_driver_array_layer_borrow_beside_upload PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_taller_alias_borrow COMMAND agc_driver_array_layer_target_tests --taller-borrow)
    set_tests_properties(agc_driver_taller_alias_borrow PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_taller_alias_borrow_off COMMAND agc_driver_array_layer_target_tests --taller-borrow)
    set_tests_properties(agc_driver_taller_alias_borrow_off PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_ALIAS_BORROW=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_clear_hand_over_padding COMMAND agc_driver_array_layer_target_tests --clear-hand-over-padding)
    set_tests_properties(agc_driver_clear_hand_over_padding PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    add_test(NAME agc_driver_volume_from_layers COMMAND agc_driver_array_layer_target_tests --volume-from-layers)
    set_tests_properties(agc_driver_volume_from_layers PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_driver_array_layer_target_cpu agc_driver_array_layer_borrow agc_driver_array_layer_borrow_off agc_driver_array_layer_borrow_beside_upload agc_driver_taller_alias_borrow agc_driver_taller_alias_borrow_off agc_driver_clear_hand_over_padding agc_driver_volume_from_layers PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
