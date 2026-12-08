set_tests_properties(agc_driver_draw_recipe_capacity PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_CACHE_ENTRIES=1;APS5_DISPATCH_VARIANTS=2")

add_test(NAME agc_driver_draw_recipe_byte_budget COMMAND agc_driver_draw_recipe_capacity_tests --byte-budget)
set_tests_properties(agc_driver_draw_recipe_byte_budget PROPERTIES
    ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_CACHE_ENTRIES=2;APS5_DRAW_CACHE_BYTES=65536"
    SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
if(WIN32)
    set_tests_properties(agc_driver_draw_recipe_byte_budget PROPERTIES ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()
