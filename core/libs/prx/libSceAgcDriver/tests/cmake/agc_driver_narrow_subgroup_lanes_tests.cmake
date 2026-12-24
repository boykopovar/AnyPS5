add_test(NAME agc_driver_narrow_subgroup_lanes_single_lane COMMAND agc_driver_narrow_subgroup_lanes_tests)
set_tests_properties(agc_driver_narrow_subgroup_lanes_single_lane PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SINGLE_LANE=all" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(WIN32)
    set_tests_properties(agc_driver_narrow_subgroup_lanes_single_lane PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
