add_test_executable(agc_driver_mesh_tests EXCLUDE_FROM_ALL tests/Mesh.cpp)
target_include_directories(agc_driver_mesh_tests PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_driver_mesh_tests PRIVATE libSceAgcDriver SDL2-static libc)
set_target_properties(agc_driver_mesh_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_driver_mesh_tests)

if(BUILD_TESTING)
    agc_add_default_test(agc_driver_mesh_tests)
    if(Python3_Interpreter_FOUND)
        foreach(postDrawCase IN ITEMS color mesh_cpu mesh_gpu)
            add_test(NAME agc_driver_postdraw_${postDrawCase} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/check_postdraw.py $<TARGET_FILE:agc_driver_mesh_tests> ${postDrawCase})
            set_tests_properties(agc_driver_postdraw_${postDrawCase} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77)
            if(WIN32)
                set_tests_properties(agc_driver_postdraw_${postDrawCase} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
    endif()
endif()
