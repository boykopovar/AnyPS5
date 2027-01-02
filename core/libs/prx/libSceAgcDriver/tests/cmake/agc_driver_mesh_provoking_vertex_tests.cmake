if(BUILD_TESTING)
    add_test(NAME agc_driver_mesh_emulated_barycentrics_submit COMMAND agc_driver_mesh_provoking_vertex_tests --emulated-barycentrics)
    add_test(NAME agc_driver_mesh_geometry_back_emulated_barycentrics_submit COMMAND agc_driver_mesh_provoking_vertex_tests --geometry-back --emulated-barycentrics)
    add_test(NAME agc_driver_mesh_geometry_back_provoking_vertex COMMAND agc_driver_mesh_provoking_vertex_tests --geometry-back)
    set_tests_properties(agc_driver_mesh_emulated_barycentrics_submit agc_driver_mesh_geometry_back_emulated_barycentrics_submit PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_FRAGMENT_SHADER_BARYCENTRIC=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_mesh_geometry_back_provoking_vertex PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 TIMEOUT 60 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_mesh_emulated_barycentrics_submit agc_driver_mesh_geometry_back_emulated_barycentrics_submit agc_driver_mesh_geometry_back_provoking_vertex PROPERTIES
                ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
