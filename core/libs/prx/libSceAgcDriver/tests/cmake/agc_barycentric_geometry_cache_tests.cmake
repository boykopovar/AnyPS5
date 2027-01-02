add_test_executable(agc_barycentric_geometry_cache_tests EXCLUDE_FROM_ALL tests/BarycentricGeometryCache.cpp
    Graphics/src/BarycentricGeometryCache.cpp)
target_include_directories(agc_barycentric_geometry_cache_tests PRIVATE ${LIBS_INCLUDE_DIR} ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
target_link_libraries(agc_barycentric_geometry_cache_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_barycentric_geometry_cache_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_barycentric_geometry_cache_tests)

if(BUILD_TESTING)
    set_target_properties(agc_barycentric_geometry_cache_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_barycentric_geometry_cache COMMAND agc_barycentric_geometry_cache_tests)
    if(WIN32)
        set_tests_properties(agc_barycentric_geometry_cache PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()
