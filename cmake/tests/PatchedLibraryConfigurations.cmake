cmake_minimum_required(VERSION 3.20)
file(REMOVE_RECURSE "${TEST_ROOT}")
file(MAKE_DIRECTORY "${TEST_ROOT}/source")
file(WRITE "${TEST_ROOT}/source/library.cpp"
    "extern \"C\" const char* Configuration() { return \"configuration=\" CONFIGURATION; }\n")
file(CONFIGURE OUTPUT "${TEST_ROOT}/source/CMakeLists.txt" CONTENT [=[
cmake_minimum_required(VERSION 3.20)
project(PatchedLibraryConfigurations CXX)
include("@CMAKE_CURRENT_LIST_DIR@/../PatchedRuntimeTargets.cmake")
set(patchedDirectory "${CMAKE_BINARY_DIR}/libs")
set(unpatchedDirectory "${patchedDirectory}/unpatched")
add_library(module SHARED library.cpp)
target_compile_definitions(module PRIVATE "CONFIGURATION=\"$<CONFIG>\"")
set_target_properties(module PROPERTIES PREFIX "" SUFFIX .prx)
set_unpatched_library_directories(module "${unpatchedDirectory}" "${patchedDirectory}/implib")
add_custom_command(OUTPUT "${patchedDirectory}/module.prx"
    COMMAND "${CMAKE_COMMAND}" -E copy "${unpatchedDirectory}/module.prx" "${patchedDirectory}/module.prx"
    DEPENDS module "${unpatchedDirectory}/module.prx")
add_patched_runtime_targets(libs "${patchedDirectory}/module.prx")
]=] @ONLY)

function(run_cmake)
    execute_process(COMMAND "${CMAKE_COMMAND}" ${ARGN}
        RESULT_VARIABLE result OUTPUT_VARIABLE output ERROR_VARIABLE output)
    if(NOT result EQUAL 0)
        list(JOIN ARGN " " command)
        message(FATAL_ERROR "cmake ${command} failed with ${result}\n${output}")
    endif()
endfunction()

run_cmake(-S "${TEST_ROOT}/source" -B "${TEST_ROOT}/build" -G "Ninja Multi-Config"
    "-DCMAKE_MAKE_PROGRAM=${NINJA}" "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
foreach(configuration IN ITEMS Debug Release Debug)
    run_cmake(--build "${TEST_ROOT}/build" --config ${configuration} --target libs_module)
    file(STRINGS "${TEST_ROOT}/build/libs/module.prx" found REGEX "configuration=${configuration}")
    if(NOT found)
        message(FATAL_ERROR "the ${configuration} build left another configuration in libs/module.prx")
    endif()
endforeach()
file(REMOVE_RECURSE "${TEST_ROOT}")
