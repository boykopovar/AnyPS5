if(BUILD_TESTING)
    add_test(NAME agc_driver_storage_dcc_single_component_clear COMMAND agc_driver_dcc_keys_first_write_tests --storage-single-component-clear)
    add_test(NAME agc_driver_storage_dcc_uncompressed_alias COMMAND agc_driver_dcc_keys_first_write_tests --storage-uncompressed-alias)
    add_test(NAME agc_driver_dcc_keys_writer_trace COMMAND agc_driver_dcc_keys_first_write_tests --trace-dcc-key-writers)
    set_tests_properties(agc_driver_storage_dcc_single_component_clear agc_driver_storage_dcc_uncompressed_alias PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_KEYS_FILL_CLEAR=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_dcc_keys_writer_trace PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_TRACE_DCC_KEYS=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    add_test(NAME agc_driver_dcc_keys_rewrite_after_memo COMMAND agc_driver_dcc_keys_first_write_tests --rewrite-after-memo)
    add_test(NAME agc_driver_dcc_keys_rewrite_after_refresh_proof COMMAND agc_driver_dcc_keys_first_write_tests --rewrite-after-refresh-proof)
    add_test(NAME agc_driver_dcc_keys_rewrite_after_epoch_proof COMMAND agc_driver_dcc_keys_first_write_tests --rewrite-after-epoch-proof)
    add_test(NAME agc_driver_dcc_keys_partial_rewrite_keeps_store COMMAND agc_driver_dcc_keys_first_write_tests --partial-rewrite-keeps-store)
    add_test(NAME agc_driver_dcc_keys_write_beside_keys_keeps_store COMMAND agc_driver_dcc_keys_first_write_tests --write-beside-keys-keeps-store)
    add_test(NAME agc_driver_dcc_keys_rewrite_to_register_clear COMMAND agc_driver_dcc_keys_first_write_tests --rewrite-to-register-clear)
    set_tests_properties(agc_driver_dcc_keys_rewrite_after_memo agc_driver_dcc_keys_rewrite_after_refresh_proof agc_driver_dcc_keys_partial_rewrite_keeps_store agc_driver_dcc_keys_write_beside_keys_keeps_store agc_driver_dcc_keys_rewrite_to_register_clear PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1;APS5_NO_DRAW_PIPELINE=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_dcc_keys_rewrite_after_epoch_proof PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1;APS5_DRAW_PIPELINE=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_storage_dcc_single_component_clear agc_driver_storage_dcc_uncompressed_alias agc_driver_dcc_keys_writer_trace agc_driver_dcc_keys_rewrite_after_memo agc_driver_dcc_keys_rewrite_after_refresh_proof agc_driver_dcc_keys_rewrite_after_epoch_proof agc_driver_dcc_keys_partial_rewrite_keeps_store agc_driver_dcc_keys_write_beside_keys_keeps_store agc_driver_dcc_keys_rewrite_to_register_clear PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_store_after_title_write COMMAND agc_driver_dcc_keys_first_write_tests --store-after-title-write)
    set_tests_properties(agc_driver_store_after_title_write PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_DRAW_PIPELINE=1" TIMEOUT 60 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_store_after_title_write PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
