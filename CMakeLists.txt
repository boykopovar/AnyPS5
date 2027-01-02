cmake_minimum_required(VERSION 3.20)
if(CMAKE_HOST_APPLE AND NOT ANYPS5_RELINKER_ONLY)
    set(CMAKE_APPLE_SILICON_PROCESSOR x86_64 CACHE STRING "Host processor CMake reports on Apple silicon")
    set(CMAKE_OSX_ARCHITECTURES x86_64 CACHE STRING "Architectures built on macOS")
endif()
project(Relinker CXX)

set(anyps5TestOutputRoot "${CMAKE_BINARY_DIR}/tests")
set(ANYPS5_TEST_OUTPUT_DIRECTORY "${anyps5TestOutputRoot}")
get_property(anyps5MultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(anyps5MultiConfig)
    string(APPEND ANYPS5_TEST_OUTPUT_DIRECTORY "/$<CONFIG>")
endif()
if(MINGW)
    enable_language(RC)
    function(configure_windows_resource_preprocessor target source)
        if(NOT CMAKE_HOST_WIN32 OR CMAKE_VERSION VERSION_LESS 3.25 OR NOT CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
            return()
        endif()
        get_filename_component(resourceCompiler "${CMAKE_RC_COMPILER}" NAME_WE)
        get_filename_component(resourceCompilerDirectory "${CMAKE_RC_COMPILER}" DIRECTORY)
        if(NOT resourceCompiler MATCHES "^(.*-mingw32-)?windres$" OR NOT resourceCompilerDirectory MATCHES " "
                OR NOT EXISTS "${resourceCompilerDirectory}/gcc.exe")
            return()
        endif()
        set(launcher "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/cmake/WindowsResourceCompiler.cmake")
        set_property(TARGET ${target} PROPERTY RULE_LAUNCH_COMPILE
            "\"${CMAKE_COMMAND}\" -P \"${launcher}\" --")
        set_property(SOURCE "${source}" APPEND PROPERTY OBJECT_DEPENDS "${launcher}")
    endfunction()

    function(add_test_executable_manifests_test)
        if(NOT BUILD_TESTING)
            return()
        endif()
        get_property(testExecutables GLOBAL PROPERTY ANYPS5_TEST_EXECUTABLES)
        list(TRANSFORM testExecutables REPLACE "^(.+)$" "$<TARGET_FILE:\\1>")
        list(JOIN testExecutables "\n" testExecutableFiles)
        set(testExecutableManifest "${CMAKE_BINARY_DIR}/test_executables.txt")
        if(anyps5MultiConfig)
            set(testExecutableManifest "${CMAKE_BINARY_DIR}/test_executables-$<CONFIG>.txt")
        endif()
        file(GENERATE OUTPUT "${testExecutableManifest}" CONTENT "${testExecutableFiles}\n")
        if(Python3_Interpreter_FOUND)
            add_test(NAME test_executable_manifests COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_SOURCE_DIR}/cmake/ExecutableManifests.py "${testExecutableManifest}")
        else()
            add_test(NAME test_executable_manifests COMMAND ${CMAKE_COMMAND} "-DEXECUTABLES=${testExecutableManifest}"
                -P ${CMAKE_SOURCE_DIR}/cmake/ExecutableManifests.cmake)
        endif()
        set_tests_properties(test_executable_manifests PROPERTIES TIMEOUT 60)
    endfunction()
    cmake_language(DEFER CALL add_test_executable_manifests_test)
endif()

function(add_test_executable target)
    cmake_parse_arguments(ATE "NO_RUNTIME_DLL_STAGING" "" "" ${ARGN})
    add_executable(${target} ${ATE_UNPARSED_ARGUMENTS})
    if(ATE_NO_RUNTIME_DLL_STAGING)
        set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${ANYPS5_TEST_OUTPUT_DIRECTORY}/nostage>")
    else()
        set_target_properties(${target} PROPERTIES RUNTIME_OUTPUT_DIRECTORY "$<1:${ANYPS5_TEST_OUTPUT_DIRECTORY}>")
    endif()
    if(MINGW)
        target_sources(${target} PRIVATE $<TARGET_OBJECTS:anyps5_windows_test_exit> $<TARGET_OBJECTS:anyps5_windows_test_manifest>)
        set_property(GLOBAL APPEND PROPERTY ANYPS5_TEST_EXECUTABLES ${target})
        target_link_options(${target} PRIVATE LINKER:--wrap=main)
        target_link_options(${target} PRIVATE LINKER:--disable-high-entropy-va)
    endif()
    if(WIN32 AND NOT CMAKE_VERSION VERSION_LESS 3.21 AND NOT ATE_NO_RUNTIME_DLL_STAGING)
        add_custom_command(TARGET ${target} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" "-DDEST_DIR=$<TARGET_FILE_DIR:${target}>" -P "${CMAKE_SOURCE_DIR}/cmake/CopyRuntimeFiles.cmake" $<TARGET_RUNTIME_DLLS:${target}> "$<TARGET_FILE:${target}>"
                COMMAND_EXPAND_LISTS
                VERBATIM
        )
    endif()
endfunction()

function(configure_host_test_executable target)
    if(MINGW)
        target_compile_options(${target} PRIVATE -fasynchronous-unwind-tables)
        target_link_options(${target} PRIVATE -static -static-libgcc -static-libstdc++)
    endif()
endfunction()

function(add_asan_test_options test options)
    if(ANYPS5_ENABLE_ASAN)
        set_property(TEST ${test} APPEND PROPERTY ENVIRONMENT_MODIFICATION "ASAN_OPTIONS=string_append::${options}")
    endif()
endfunction()

option(BUILD_TESTING "Build and register relinker tests" OFF)
option(ANYPS5_RELINKER_ONLY "Build the relinker without system libraries or third-party dependencies" OFF)
option(ANYPS5_BUILD_WASM "Build the browser relinker" OFF)
option(ANYPS5_RELINKER_CLI "Build the native relinker command line" ON)
if(ANYPS5_BUILD_WASM)
    if(NOT EMSCRIPTEN)
        message(FATAL_ERROR "ANYPS5_BUILD_WASM requires emcmake and Emscripten")
    endif()
    if(BUILD_TESTING)
        message(FATAL_ERROR "Use the native build for C++ tests and the browser tests for WASM")
    endif()
    set(ANYPS5_RELINKER_CLI OFF CACHE BOOL "Build the native relinker command line" FORCE)
    add_subdirectory(core/relinker)
    return()
endif()

if(BUILD_TESTING)
    enable_testing()
    if(MINGW)
        get_filename_component(testCompilerDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
        set(testRuntimeDirectories "${anyps5TestOutputRoot}")
        if(anyps5MultiConfig)
            set(testRuntimeDirectories ${CMAKE_CONFIGURATION_TYPES})
            list(TRANSFORM testRuntimeDirectories PREPEND "${anyps5TestOutputRoot}/")
        endif()
        foreach(runtimeName IN ITEMS libgcc_s_seh-1.dll libstdc++-6.dll libwinpthread-1.dll)
            if(NOT EXISTS "${testCompilerDirectory}/${runtimeName}")
                if(ANYPS5_RELINKER_ONLY)
                    continue()
                endif()
                message(FATAL_ERROR "Cannot locate MinGW runtime: ${runtimeName}")
            endif()
            foreach(directory IN LISTS testRuntimeDirectories)
                file(COPY "${testCompilerDirectory}/${runtimeName}" DESTINATION "${directory}")
                file(COPY "${testCompilerDirectory}/${runtimeName}" DESTINATION "${directory}/nostage")
            endforeach()
        endforeach()
        if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.28)
            function(anyps5_put_compiler_runtime_first directory compilerDirectory)
                file(RELATIVE_PATH relativeDirectory "${CMAKE_SOURCE_DIR}" "${directory}")
                if(relativeDirectory MATCHES "^3rdparty(/|$)")
                    return()
                endif()
                get_property(tests DIRECTORY "${directory}" PROPERTY TESTS)
                foreach(test IN LISTS tests)
                    set_property(TEST "${test}" DIRECTORY "${directory}" APPEND PROPERTY ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:${compilerDirectory}")
                endforeach()
                get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
                foreach(child IN LISTS children)
                    anyps5_put_compiler_runtime_first("${child}" "${compilerDirectory}")
                endforeach()
            endfunction()
            cmake_language(DEFER CALL anyps5_put_compiler_runtime_first "${CMAKE_CURRENT_SOURCE_DIR}" "${testCompilerDirectory}")
        else()
            message(STATUS "CMake older than 3.28: tests are not given the compiler's runtime directory on PATH")
        endif()
    endif()
endif()

option(ANYPS5_ENABLE_SPIRV_TOOLS "Enable SPIRV-Tools validation and optimization" OFF)
option(ANYPS5_ENABLE_ASAN "Build Linux targets with AddressSanitizer and use an ASan-compatible guest arena range" OFF)
option(ANYPS5_ENABLE_TSAN "Build Linux targets with ThreadSanitizer" OFF)
if(ANYPS5_ENABLE_ASAN AND ANYPS5_ENABLE_TSAN)
    message(FATAL_ERROR "ANYPS5_ENABLE_ASAN and ANYPS5_ENABLE_TSAN cannot be combined")
endif()
option(ANYPS5_BUILD_FUZZERS "Build the relinker libFuzzer targets with AddressSanitizer and UndefinedBehaviorSanitizer" OFF)
if(ANYPS5_BUILD_FUZZERS AND ANYPS5_ENABLE_TSAN)
    message(FATAL_ERROR "ANYPS5_BUILD_FUZZERS already selects AddressSanitizer and UndefinedBehaviorSanitizer; do not combine it with ANYPS5_ENABLE_TSAN")
endif()
option(APS5_ENABLE_TIMING_LOG "Write frame timings asynchronously to frame-timing.log" OFF)
option(APS5_ENABLE_TRACY "Build the Tracy profiler client and report performance timer scopes as Tracy zones" OFF)
option(ANYPS5_LIBRESSL_ORACLE "Build guest_libressl_oracle, which compares libSceLibreSsl with LibreSSL 2.5.4 downloaded from ftp.openbsd.org" OFF)
option(ANYPS5_USE_SYSTEM_DEPS "Resolve SDL2, freetype, Vulkan-Headers, SPIRV-Headers, glslang and SPIRV-Tools from the system instead of the bundled submodules" OFF)
add_compile_definitions(APS5_ENABLE_TIMING_LOG=$<BOOL:${APS5_ENABLE_TIMING_LOG}>)
include(cmake/SystemDeps.cmake)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fmacro-prefix-map=${CMAKE_SOURCE_DIR}/=>)
endif()
include(cmake/FloatContraction.cmake)

function(anyps5_zero_init_padding_bits directory)
    file(RELATIVE_PATH relativeDirectory "${CMAKE_SOURCE_DIR}" "${directory}")
    if(relativeDirectory MATCHES "^3rdparty(/|$)")
        return()
    endif()
    get_property(targets DIRECTORY "${directory}" PROPERTY BUILDSYSTEM_TARGETS)
    foreach(target IN LISTS targets)
        get_target_property(sourceDirectory ${target} SOURCE_DIR)
        get_target_property(sources ${target} SOURCES)
        foreach(source IN LISTS sources)
            if(source MATCHES "^\\$<" OR NOT source MATCHES "\\.(c|cc|cpp|cxx)$")
                continue()
            endif()
            cmake_path(ABSOLUTE_PATH source BASE_DIRECTORY "${sourceDirectory}" NORMALIZE)
            file(RELATIVE_PATH relativeSource "${CMAKE_SOURCE_DIR}" "${source}")
            file(RELATIVE_PATH relativeBinarySource "${CMAKE_BINARY_DIR}" "${source}")
            if(relativeSource MATCHES "^(3rdparty/|\\.\\./)" OR NOT relativeBinarySource MATCHES "^\\.\\./")
                continue()
            endif()
            if(source MATCHES "\\.c$")
                set(language C)
            else()
                set(language CXX)
            endif()
            if(ANYPS5_${language}_ZERO_INIT_PADDING_BITS)
                get_property(applied SOURCE "${source}" DIRECTORY "${directory}" PROPERTY ANYPS5_PADDING_APPLIED SET)
                if(NOT applied)
                    set_property(SOURCE "${source}" DIRECTORY "${directory}" APPEND PROPERTY COMPILE_OPTIONS -fzero-init-padding-bits=all)
                    set_property(SOURCE "${source}" DIRECTORY "${directory}" PROPERTY ANYPS5_PADDING_APPLIED TRUE)
                endif()
            endif()
        endforeach()
    endforeach()
    get_property(children DIRECTORY "${directory}" PROPERTY SUBDIRECTORIES)
    foreach(child IN LISTS children)
        anyps5_zero_init_padding_bits("${child}")
    endforeach()
endfunction()
function(anyps5_add_zero_init_padding_bits)
    if(CMAKE_C_COMPILER_ID STREQUAL "GNU")
        include(CheckCCompilerFlag)
        check_c_compiler_flag(-fzero-init-padding-bits=all ANYPS5_C_ZERO_INIT_PADDING_BITS)
    endif()
    if(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        include(CheckCXXCompilerFlag)
        check_cxx_compiler_flag(-fzero-init-padding-bits=all ANYPS5_CXX_ZERO_INIT_PADDING_BITS)
    endif()
    if(ANYPS5_C_ZERO_INIT_PADDING_BITS OR ANYPS5_CXX_ZERO_INIT_PADDING_BITS)
        anyps5_zero_init_padding_bits("${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endfunction()
cmake_language(DEFER CALL anyps5_add_zero_init_padding_bits)

include(CheckCXXSourceCompiles)
function(anyps5_check_cxx_links_standard_library)
    set(CMAKE_TRY_COMPILE_TARGET_TYPE EXECUTABLE)
    check_cxx_source_compiles("#include <string>\nint main(int argc, char**) { try { throw std::string(static_cast<std::size_t>(argc), 'x'); } catch (const std::string& text) { return static_cast<int>(text.size()) - argc; } }" ANYPS5_CXX_LINKS_STANDARD_LIBRARY)
endfunction()
anyps5_check_cxx_links_standard_library()
if(NOT ANYPS5_CXX_LINKS_STANDARD_LIBRARY)
    message(FATAL_ERROR "The C++ compiler ${CMAKE_CXX_COMPILER} cannot link a program that uses the C++ standard library. "
        "Set CMAKE_CXX_COMPILER to the C++ driver (g++ or clang++, not gcc or clang) in a new build directory. "
        "Supported toolchains are listed in docs/dev/BUILD.md.")
endif()

if(MINGW)
    check_cxx_source_compiles("#include <memory>\n#if defined(__GLIBCXX__) && !defined(_GLIBCXX_ATOMIC_WORD_BUILTINS) && !defined(_GLIBCXX_ATOMIC_BUILTINS)\nstatic_assert(__gnu_cxx::__default_lock_policy != __gnu_cxx::_S_atomic);\n#endif\nint main() { return 0; }" ANYPS5_CXX_HAS_COMPATIBLE_SHARED_PTR_ATOMICS)
    if(NOT ANYPS5_CXX_HAS_COMPATIBLE_SHARED_PTR_ATOMICS)
        message(FATAL_ERROR "The MinGW C++ standard library selected by ${CMAKE_CXX_COMPILER} uses incompatible shared_ptr reference-count operations (GCC PR125312). "
            "Select a corrected MinGW toolchain and configure in a new build directory. "
            "Supported toolchains are listed in docs/dev/BUILD.md.")
    endif()
endif()

if(ANYPS5_ENABLE_TSAN)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "ANYPS5_ENABLE_TSAN is supported only on Linux")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        message(FATAL_ERROR "ANYPS5_ENABLE_TSAN requires GCC or Clang")
    endif()
endif()

if(ANYPS5_BUILD_FUZZERS)
    if(NOT ANYPS5_RELINKER_ONLY)
        message(FATAL_ERROR "ANYPS5_BUILD_FUZZERS requires ANYPS5_RELINKER_ONLY")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang" OR APPLE OR WIN32)
        message(FATAL_ERROR "ANYPS5_BUILD_FUZZERS requires Clang on Linux")
    endif()
    set(ANYPS5_RELINKER_CLI OFF CACHE BOOL "Build the native relinker command line" FORCE)
    add_compile_options(-fsanitize=address,undefined,fuzzer-no-link -fno-sanitize=function -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
elseif(ANYPS5_ENABLE_ASAN)
    if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux")
        message(FATAL_ERROR "ANYPS5_ENABLE_ASAN is supported only on Linux")
    endif()
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang)$")
        message(FATAL_ERROR "ANYPS5_ENABLE_ASAN requires GCC or Clang")
    endif()
    add_compile_options(-fsanitize=address -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address)
    add_compile_definitions(ANYPS5_ENABLE_ASAN=1)
elseif(ANYPS5_ENABLE_TSAN)
    add_compile_options(-fsanitize=thread -fno-omit-frame-pointer)
    add_link_options(-fsanitize=thread)
    add_compile_definitions(ANYPS5_ENABLE_TSAN=1)
elseif(NOT APPLE)
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++")
    check_cxx_source_compiles("int main() { return 0; }" ANYPS5_CXX_LINKS_STATICALLY)
    if(NOT ANYPS5_CXX_LINKS_STATICALLY)
        message(FATAL_ERROR "The C++ compiler ${CMAKE_CXX_COMPILER} cannot link a program statically, which every build outside the sanitizer and fuzzer ones requires. "
            "Install the toolchain's static C and C++ libraries (on Fedora: sudo dnf install glibc-static libstdc++-static; on Debian and Ubuntu: libc6-dev and libstdc++-dev provide them) and configure in a new build directory. "
            "Supported toolchains are listed in docs/dev/BUILD.md.")
    endif()
endif()

if(APPLE AND NOT ANYPS5_RELINKER_ONLY)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fexperimental-library>)
    add_link_options(-fexperimental-library)
endif()

option(ANYPS5_LTO "Build every target with link-time optimization" OFF)
set(ANYPS5_MARCH "" CACHE STRING "Instruction set passed to -march, for example x86-64-v3; empty keeps the compiler default")
if((ANYPS5_LTO OR ANYPS5_MARCH) AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    message(FATAL_ERROR "ANYPS5_LTO and ANYPS5_MARCH require GCC")
endif()
if(ANYPS5_LTO)
    include(CheckIPOSupported)
    check_ipo_supported(RESULT anyps5IpoSupported OUTPUT anyps5IpoOutput LANGUAGES CXX)
    if(NOT anyps5IpoSupported)
        message(FATAL_ERROR "ANYPS5_LTO: ${anyps5IpoOutput}")
    endif()
    set(CMAKE_INTERPROCEDURAL_OPTIMIZATION ON)
    set(ANYPS5_LTO_JOBS 4 CACHE STRING "Parallel code generation jobs of one link-time optimized link")
    set(CMAKE_CXX_COMPILE_OPTIONS_IPO -flto=${ANYPS5_LTO_JOBS} -fno-fat-lto-objects)
    set(ANYPS5_LTO_EXCLUDE "libc;libkernel;windows_seh_personalities" CACHE STRING "Targets built without link-time optimization: the lto1 of GCC 15.2 MinGW crashes on them")
    set(ANYPS5_LTO_LINK_JOBS 2 CACHE STRING "Link-time optimized links that Ninja runs at once")
    set_property(GLOBAL APPEND PROPERTY JOB_POOLS anyps5_lto_link=${ANYPS5_LTO_LINK_JOBS})
    set(CMAKE_JOB_POOL_LINK anyps5_lto_link)
endif()
function(anyps5_apply_lto_exclusions)
    if(ANYPS5_LTO)
        foreach(anyps5LtoExcludedTarget IN LISTS ANYPS5_LTO_EXCLUDE)
            if(TARGET "${anyps5LtoExcludedTarget}")
                set_property(TARGET "${anyps5LtoExcludedTarget}" PROPERTY INTERPROCEDURAL_OPTIMIZATION OFF)
            endif()
        endforeach()
        if(TARGET windows_seh_personalities)
            set_property(TARGET windows_seh_personalities PROPERTY INTERPROCEDURAL_OPTIMIZATION OFF)
        endif()
    endif()
endfunction()
if(ANYPS5_MARCH)
    add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-march=${ANYPS5_MARCH}>)
    if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-Wa,-muse-unaligned-vector-move>)
    endif()
endif()

if(MINGW)
    add_library(anyps5_windows_test_exit OBJECT cmake/WindowsTestExit.cpp)
    add_library(anyps5_windows_test_manifest OBJECT cmake/WindowsManifest.rc)
    set_source_files_properties(cmake/WindowsManifest.rc PROPERTIES OBJECT_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/cmake/WindowsManifest.manifest)
    configure_windows_resource_preprocessor(anyps5_windows_test_manifest cmake/WindowsManifest.rc)
endif()

if(BUILD_TESTING)
    add_test_executable(shader_cache_file_read_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/tests/CacheFileReadTests.cpp)
    target_include_directories(shader_cache_file_read_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler)
    add_test(NAME shader_cache_file_read COMMAND shader_cache_file_read_tests)
    set_tests_properties(shader_cache_file_read PROPERTIES TIMEOUT 20)
    if(NOT MSVC)
        add_test_executable(float_contraction_tests ${CMAKE_CURRENT_SOURCE_DIR}/core/libs/tests/FloatContraction.cpp)
        add_test(NAME float_contraction COMMAND float_contraction_tests)
        set_tests_properties(float_contraction PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 20)
    endif()
    add_test_executable(request_serializer_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/tests/RequestSerializerTests.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/ControlFlow/src/RequestSerializer.cpp)
    set(spirvTargetHeader "${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/Recompiler.hpp")
    set(spirvTargetBools "${CMAKE_CURRENT_BINARY_DIR}/request_serializer/SpirvTargetBools.inc")
    set(spirvTargetBoolsScript "${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/tests/SpirvTargetBools.cmake")
    add_custom_command(
        OUTPUT "${spirvTargetBools}"
        COMMAND "${CMAKE_COMMAND}" "-DINPUT=${spirvTargetHeader}" "-DOUTPUT=${spirvTargetBools}" -P "${spirvTargetBoolsScript}"
        DEPENDS "${spirvTargetHeader}" "${spirvTargetBoolsScript}"
        VERBATIM)
    target_sources(request_serializer_tests PRIVATE "${spirvTargetBools}")
    target_include_directories(request_serializer_tests PRIVATE
        ${CMAKE_CURRENT_BINARY_DIR}/request_serializer
        ${CMAKE_CURRENT_SOURCE_DIR}/core/libs
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/ControlFlow/include)
    include(core/shader/recompiler/ControlFlow/RequestFields.cmake)
    add_request_fields(request_serializer_tests "${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/ControlFlow/src/RequestFields")
    add_test(NAME request_serializer COMMAND request_serializer_tests)
    set_property(TEST request_serializer APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_RUNTIME_GRAPHICS_FIELDS=unset:")
    set_tests_properties(request_serializer PROPERTIES TIMEOUT 20)
    add_test(NAME request_serializer_runtime_descriptor COMMAND request_serializer_tests)
    set_tests_properties(request_serializer_runtime_descriptor PROPERTIES TIMEOUT 20 ENVIRONMENT "APS5_RUNTIME_DESCRIPTOR_FIELDS=1" ENVIRONMENT_MODIFICATION "APS5_RUNTIME_GRAPHICS_FIELDS=unset:")
    foreach(mode IN ITEMS 1 stride)
        add_test(NAME request_serializer_runtime_graphics_${mode} COMMAND request_serializer_tests --layouts)
        set_tests_properties(request_serializer_runtime_graphics_${mode} PROPERTIES TIMEOUT 20 ENVIRONMENT "APS5_RUNTIME_GRAPHICS_FIELDS=${mode}")
    endforeach()
    add_test(NAME request_serializer_runtime_descriptor_graphics COMMAND request_serializer_tests --layouts)
    set_tests_properties(request_serializer_runtime_descriptor_graphics PROPERTIES TIMEOUT 20 ENVIRONMENT "APS5_RUNTIME_DESCRIPTOR_FIELDS=1;APS5_RUNTIME_GRAPHICS_FIELDS=1")
    add_test_executable(request_field_list_tests
        core/shader/recompiler/tests/RequestFieldListTests.cpp
        core/shader/recompiler/ControlFlow/src/RequestSerializer.cpp)
    target_include_directories(request_field_list_tests PRIVATE
        core/libs
        core/shader/recompiler
        core/shader/recompiler/ControlFlow/include)
    add_request_fields(request_field_list_tests "${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/tests/request_field_list")
    add_test(NAME request_field_list COMMAND request_field_list_tests)
    add_test(NAME request_field_list_descriptor_limits COMMAND request_field_list_tests)
    set_tests_properties(request_field_list request_field_list_descriptor_limits PROPERTIES TIMEOUT 20)
    set_property(TEST request_field_list request_field_list_descriptor_limits APPEND PROPERTY ENVIRONMENT_MODIFICATION "APS5_RUNTIME_GRAPHICS_FIELDS=unset:")
    set_tests_properties(request_field_list_descriptor_limits PROPERTIES ENVIRONMENT "APS5_RUNTIME_DESCRIPTOR_FIELDS=1")
    foreach(mode IN ITEMS 1 stride)
        add_test(NAME request_field_list_runtime_graphics_${mode} COMMAND request_field_list_tests)
        set_tests_properties(request_field_list_runtime_graphics_${mode} PROPERTIES TIMEOUT 20 ENVIRONMENT "APS5_RUNTIME_GRAPHICS_FIELDS=${mode}")
    endforeach()
    find_package(Python3 QUIET COMPONENTS Interpreter)
    add_test_executable(shader_ir_use_rewrite_tests
        core/shader/recompiler/IntermediateRepresentation/tests/UseRewrite.cpp
        core/shader/recompiler/IntermediateRepresentation/tests/UseRewriteAllocation.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrValue.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrBlock.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrOpcode.cpp
        core/shader/recompiler/IntermediateRepresentation/src/GuestRegister.cpp)
    target_include_directories(shader_ir_use_rewrite_tests PRIVATE
        core/shader/recompiler/IntermediateRepresentation/include)
    add_test(NAME shader_ir_use_rewrite COMMAND shader_ir_use_rewrite_tests)
    set_tests_properties(shader_ir_use_rewrite PROPERTIES TIMEOUT 20)
    add_test_executable(shader_ssa_pass_reads_tests
        core/shader/recompiler/tests/SsaPassReads.cpp
        core/shader/recompiler/Optimization/src/SsaBuilder/SsaPass.cpp
        core/shader/recompiler/Optimization/src/SsaBuilder/SsaDefTable.cpp
        core/shader/recompiler/Optimization/src/SsaBuilder/SsaVariable.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrProgram.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrValue.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrBlock.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrOpcode.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrType.cpp
        core/shader/recompiler/IntermediateRepresentation/src/GuestRegister.cpp)
    target_include_directories(shader_ssa_pass_reads_tests PRIVATE
        core/shader/recompiler
        core/shader/recompiler/IntermediateRepresentation/include
        core/shader/recompiler/Optimization/include
        core/shader/recompiler/RdnaDecoder/include
        core/shader/recompiler/ControlFlow/include)
    add_test(NAME shader_ssa_pass_reads COMMAND shader_ssa_pass_reads_tests)
    set_tests_properties(shader_ssa_pass_reads PROPERTIES TIMEOUT 20)
    add_test_executable(shader_image_overwrite_proof_tests
        core/shader/recompiler/tests/ImageOverwriteProof.cpp
        core/shader/recompiler/Optimization/src/ImageOverwriteProof.cpp
        core/shader/recompiler/RdnaDecoder/src/RdnaImageOpDecoder.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrProgram.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrValue.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrBlock.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrOpcode.cpp
        core/shader/recompiler/IntermediateRepresentation/src/IrType.cpp
        core/shader/recompiler/IntermediateRepresentation/src/GuestRegister.cpp)
    target_include_directories(shader_image_overwrite_proof_tests PRIVATE
        core/shader/recompiler
        core/shader/recompiler/IntermediateRepresentation/include
        core/shader/recompiler/Optimization/include
        core/shader/recompiler/RdnaDecoder/include
        core/shader/recompiler/ControlFlow/include)
    add_test(NAME shader_image_overwrite_proof COMMAND shader_image_overwrite_proof_tests)
    set_tests_properties(shader_image_overwrite_proof PROPERTIES TIMEOUT 20)
    file(GLOB shaderDecoderSources CONFIGURE_DEPENDS core/shader/recompiler/RdnaDecoder/src/*.cpp)
    add_library(rdna_decoder_host_test_objects OBJECT EXCLUDE_FROM_ALL ${shaderDecoderSources})
    target_include_directories(rdna_decoder_host_test_objects PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/core/libs
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/IntermediateRepresentation/include
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/RdnaDecoder/include
        ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/ControlFlow/include)
    set_target_properties(rdna_decoder_host_test_objects PROPERTIES CXX_EXTENSIONS OFF)
    if(MINGW)
        target_compile_options(rdna_decoder_host_test_objects PRIVATE -fasynchronous-unwind-tables)
    endif()
    add_test_executable(shader_decoder_llvm_reference_tests
        core/shader/recompiler/tests/DecoderLlvmReference.cpp
        $<TARGET_OBJECTS:rdna_decoder_host_test_objects>)
    target_include_directories(shader_decoder_llvm_reference_tests PRIVATE
        core/libs
        core/shader/recompiler
        core/shader/recompiler/IntermediateRepresentation/include
        core/shader/recompiler/RdnaDecoder/include
        core/shader/recompiler/ControlFlow/include)
    add_test(NAME shader_decoder_llvm_reference COMMAND shader_decoder_llvm_reference_tests)
    set_tests_properties(shader_decoder_llvm_reference PROPERTIES TIMEOUT 20)
    add_test_executable(pad_command_file_tests core/libs/prx/libScePad/tests/InputCommandFile.cpp)
    target_include_directories(pad_command_file_tests PRIVATE core/libs)
    add_test(NAME pad_command_file COMMAND pad_command_file_tests)
    set_tests_properties(pad_command_file PROPERTIES TIMEOUT 20)
    add_test_executable(pad_recording_tests core/libs/prx/libScePad/tests/PadRecording.cpp)
    target_include_directories(pad_recording_tests PRIVATE core/libs)
    add_test(NAME pad_recording COMMAND pad_recording_tests)
    set_tests_properties(pad_recording PROPERTIES TIMEOUT 20)
    add_test_executable(pad_input_script_tests core/libs/prx/libScePad/tests/InputScript.cpp)
    target_include_directories(pad_input_script_tests PRIVATE core/libs)
    add_test(NAME pad_input_script COMMAND pad_input_script_tests)
    set_tests_properties(pad_input_script PROPERTIES TIMEOUT 20)
    set(anyps5HostTestTemp ${CMAKE_BINARY_DIR}/test-temp)
    file(MAKE_DIRECTORY ${anyps5HostTestTemp})
    set_property(TEST shader_cache_file_read pad_command_file pad_recording pad_input_script APPEND PROPERTY
        ENVIRONMENT_MODIFICATION
        "TMPDIR=set:${anyps5HostTestTemp};TEMP=set:${anyps5HostTestTemp};TMP=set:${anyps5HostTestTemp}")
    if(Python3_Interpreter_FOUND)
        get_property(tooling_tests_before DIRECTORY PROPERTY TESTS)
        add_test(NAME mingw_host_only_test_targets COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_mingw_host_only_test_targets.py)
        set_tests_properties(mingw_host_only_test_targets PROPERTIES TIMEOUT 30)
        add_test(NAME patch_lib_atrac9 COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_patch_lib_atrac9.py ${CMAKE_COMMAND})
        set_tests_properties(patch_lib_atrac9 PROPERTIES TIMEOUT 60)
        add_test(NAME subprocess_encoding COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_subprocess_encoding.py)
        set_tests_properties(subprocess_encoding PROPERTIES TIMEOUT 60)
        add_test(NAME build_changed_guest_tests COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_build_changed_guest_tests.py)
        set_tests_properties(build_changed_guest_tests PROPERTIES TIMEOUT 30)
        add_test(NAME shader_cache_native_paths COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/tests/test_shader_cache_native_paths.py
            ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler/ShaderCacheVersion.cmake ${CMAKE_COMMAND})
        set_tests_properties(shader_cache_native_paths PROPERTIES TIMEOUT 20)
        set(shader_cache_sources_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_shader_cache_runtime_sources.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${shader_cache_sources_test_source}")
        file(STRINGS "${shader_cache_sources_test_source}" shader_cache_sources_cases REGEX "^    def test_")
        list(LENGTH shader_cache_sources_cases shader_cache_sources_shards)
        math(EXPR shader_cache_sources_last_shard "${shader_cache_sources_shards} - 1")
        foreach(shard RANGE 0 ${shader_cache_sources_last_shard})
            if(shard EQUAL 0)
                set(shader_cache_sources_test_name shader_cache_runtime_sources)
            else()
                set(shader_cache_sources_test_name shader_cache_runtime_sources_shard_${shard})
            endif()
            add_test(NAME ${shader_cache_sources_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_shader_cache_runtime_sources.py
                ${CMAKE_CURRENT_SOURCE_DIR}/core/shader/recompiler ${CMAKE_COMMAND} --shard ${shard}/${shader_cache_sources_shards})
            set_tests_properties(${shader_cache_sources_test_name} PROPERTIES TIMEOUT 180)
        endforeach()
        add_test(NAME tools_nid_name_audit COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_audit_nid_names.py)
        add_test(NAME import_retest COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_import_retest.py)
        add_test(NAME run_report_summary COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_run_report_summary.py)
        set_tests_properties(run_report_summary PROPERTIES TIMEOUT 30)
        add_test(NAME investigate_runs COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_investigate.py)
        add_test(NAME frame_timing_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_frame_timing_report.py)
        set_tests_properties(frame_timing_report PROPERTIES TIMEOUT 30)
        add_test(NAME shader_stutter COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_shader_stutter.py)
        set_tests_properties(shader_stutter PROPERTIES TIMEOUT 30)
        add_test(NAME sync_dependencies COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_sync_dependencies.py)
        set_tests_properties(sync_dependencies PROPERTIES TIMEOUT 30)
        set_tests_properties(tools_nid_name_audit PROPERTIES TIMEOUT 20)
        add_test(NAME tools_library_oracle COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/library-oracle/test_library_oracle.py)
        set_tests_properties(tools_library_oracle PROPERTIES TIMEOUT 60)
        add_test(NAME tools_frame_capture_minimize COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_frame_capture_minimize.py)
        set_tests_properties(tools_frame_capture_minimize PROPERTIES TIMEOUT 60)
        add_test(NAME tools_shader_compare COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_shader_compare.py)
        set_tests_properties(tools_shader_compare PROPERTIES TIMEOUT 60)
        add_test(NAME tools_patch_advisor_json COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_patch_advisor_json.py)
        set_tests_properties(tools_patch_advisor_json PROPERTIES TIMEOUT 60)
        add_test(NAME tools_suggest_patches COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_suggest_patches.py)
        set_tests_properties(tools_suggest_patches PROPERTIES TIMEOUT 60)
        add_test(NAME pr_overlap_encoding COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_encoding.py)
        add_test(NAME pr_overlap_dependencies COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_dependencies.py)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(pr_overlap_tools_test_name pr_overlap_tools)
            else()
                set(pr_overlap_tools_test_name pr_overlap_tools_shard_${shard})
            endif()
            add_test(NAME ${pr_overlap_tools_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap.py --shard ${shard}/4)
        endforeach()
        add_test(NAME pr_overlap_from_file COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_from_file.py)
        add_test(NAME pr_labels COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_labels.py)
        set_tests_properties(pr_labels PROPERTIES TIMEOUT 30)
        add_test(NAME progress_history_date_window COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_history.py HistoryDateWindowTests)
        set_tests_properties(progress_history_date_window PROPERTIES TIMEOUT 20)
        add_test(NAME import_evidence COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_import_evidence.py)
        set_tests_properties(import_evidence PROPERTIES TIMEOUT 30)
        add_test(NAME pr_ready COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_ready.py)
        set_tests_properties(pr_ready PROPERTIES TIMEOUT 30)
        add_test(NAME pr_unchanged COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_unchanged.py)
        foreach(shard RANGE 0 5)
            if(shard EQUAL 0)
                set(progress_history_test_name progress_history)
            else()
                set(progress_history_test_name progress_history_shard_${shard})
            endif()
            add_test(NAME ${progress_history_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_history.py --shard ${shard}/6)
            set_tests_properties(${progress_history_test_name} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME progress_history_csv COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_history.py HistoryCsvTests)
        set_tests_properties(progress_history_csv PROPERTIES TIMEOUT 20)
        add_test(NAME progress_history_output COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_history.py HistoryReportOutputTests)
        set_tests_properties(progress_history_output PROPERTIES TIMEOUT 20)
        add_test(NAME progress_history_helpers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_history.py
            LocationAndSeriesTests UtcDayTests SpreadTests LabelledTests ShaderCountsTests ClosedPipeTests
            ProgressHistoryShardTests)
        set_tests_properties(progress_history_helpers PROPERTIES TIMEOUT 20)
        add_test(NAME progress_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress.py)
        add_test(NAME progress_fast_analysis COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_fast_analysis.py)
        add_test(NAME progress_open_pr_page COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_open_pr_page.py)
        foreach(shard RANGE 0 2)
            if(shard EQUAL 0)
                set(progress_prs_test_name progress_prs)
            else()
                set(progress_prs_test_name progress_prs_shard_${shard})
            endif()
            add_test(NAME ${progress_prs_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_prs.py --shard ${shard}/3)
        endforeach()
        add_test(NAME shader_scan COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_shader_scan.py)
        add_test(NAME isa_profiles COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_isa_profiles.py)
        add_test(NAME progress_report_inputs COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_report_inputs.py)
        add_test(NAME tools_compdb_inventory COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_compile_database_inventory.py)
        set_tests_properties(tools_compdb_inventory PROPERTIES TIMEOUT 20)
        add_test(NAME tools_mingw_unwind_sections COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/tests/test_check_mingw_unwind.py)
        add_test(NAME compile_slot COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_compile_slot.py)
        set_tests_properties(compile_slot PROPERTIES TIMEOUT 60)
        add_test(NAME progress_encoding COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_encoding.py)
        add_test(NAME progress_render_sliver COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_render_sliver.py)
        add_test(NAME tools_progress_diff_json COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_diff_json.py)
        set_tests_properties(tools_progress_diff_json PROPERTIES TIMEOUT 20)
        add_test(NAME tools_progress_diff COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_diff.py)
        add_test(NAME progress_wrappers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_wrappers.py)
        add_test(NAME progress_read_encoding COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_read_encoding.py)
        add_test(NAME tools_audit_strict_partial COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_audit_strict_partial.py)
        set_tests_properties(tools_audit_strict_partial PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 2)
            if(shard EQUAL 0)
                set(import_audit_test_name import_audit)
            else()
                set(import_audit_test_name import_audit_shard_${shard})
            endif()
            add_test(NAME ${import_audit_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_import_audit.py --shard ${shard}/3)
        endforeach()
        add_test(NAME guest_pointer_audit COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_guest_pointer_audit.py)
        add_test(NAME guest_pointer_audit_libSceVideoOut COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/guest_pointer_audit.py libSceVideoOut --require-zero)
        set_tests_properties(guest_pointer_audit_libSceVideoOut PROPERTIES TIMEOUT 20)
        if(Python3_VERSION VERSION_GREATER_EQUAL 3.11)
            add_test(NAME tools_catalog_json COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_catalog_json.py)
            set_tests_properties(tools_catalog_json PROPERTIES TIMEOUT 20)
            add_test(NAME validate_patch_catalog COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_validate_patch_catalog.py)
            set_tests_properties(validate_patch_catalog PROPERTIES TIMEOUT 30)
        endif()
        add_test(NAME annotation_symbols_ghidra COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_annotation_symbols_ghidra.py)
        set_tests_properties(annotation_symbols_ghidra PROPERTIES TIMEOUT 20)
        add_test(NAME annotate_module COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_annotate_module.py)
        set(annotate_module_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_annotate_module.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${annotate_module_test_source}")
        file(STRINGS "${annotate_module_test_source}" annotate_module_cases REGEX "^class |^    def test_")
        set(annotate_module_first TRUE)
        foreach(test_case IN LISTS annotate_module_cases)
            if(test_case MATCHES "^class ([A-Za-z0-9_]+)")
                set(annotate_module_class "${CMAKE_MATCH_1}")
            else()
                string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${test_case}")
                if(annotate_module_first)
                    set_tests_properties(annotate_module PROPERTIES
                        ENVIRONMENT "ANNOTATE_MODULE_TEST=${annotate_module_class}.${test_case}" TIMEOUT 20)
                    set(annotate_module_first FALSE)
                else()
                    add_test(NAME annotate_module_${annotate_module_class}_${test_case} COMMAND ${Python3_EXECUTABLE}
                        "${annotate_module_test_source}" "${annotate_module_class}.${test_case}")
                    set_tests_properties(annotate_module_${annotate_module_class}_${test_case} PROPERTIES TIMEOUT 20)
                endif()
            endif()
        endforeach()
        add_test(NAME build_mingw_host_only_tests_script COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_build_mingw_host_only_tests.py)
        set_tests_properties(build_mingw_host_only_tests_script PROPERTIES TIMEOUT 60)
        add_test(NAME export_gap COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_export_gap.py)
        set_tests_properties(isa_profiles PROPERTIES TIMEOUT 60)
        set_tests_properties(export_gap PROPERTIES TIMEOUT 30)
        add_test(NAME base_ref_resolve COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_base_ref.py)
        set_tests_properties(base_ref_resolve PROPERTIES TIMEOUT 60)
        add_test(NAME package_headers_package COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_package_headers_package.py)
        set_tests_properties(package_headers_package PROPERTIES TIMEOUT 60)
        add_test(NAME run_job_manager_cli_path COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_run_job_manager_reference.py)
        set_tests_properties(run_job_manager_cli_path PROPERTIES TIMEOUT 60)
        add_test(NAME unwrap_self COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_unwrap_self.py)
        add_test(NAME tools_compile_plan COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_compile_plan.py)
        set_tests_properties(tools_compile_plan PROPERTIES TIMEOUT 20)
        add_test(NAME audit_dump COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_audit_dump.py)
        set_tests_properties(audit_dump PROPERTIES TIMEOUT 30)
        add_test(NAME forced_include_paths COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_forced_include_paths.py
            --cmake "${CMAKE_COMMAND}" --compiler "${CMAKE_CXX_COMPILER}"
            --generator "${CMAKE_GENERATOR}" --make-program "${CMAKE_MAKE_PROGRAM}")
        set_tests_properties(forced_include_paths PROPERTIES TIMEOUT 30)
        add_test(NAME ffmpeg_cache_keys COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ffmpeg_cache_keys.py)
        set_tests_properties(ffmpeg_cache_keys PROPERTIES TIMEOUT 30)
        add_test(NAME ffmpeg_package_sha256 COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ffmpeg_package_sha256.py --cmake "${CMAKE_COMMAND}")
        set_tests_properties(ffmpeg_package_sha256 PROPERTIES TIMEOUT 30)
        add_test(NAME winlibs_digest COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_winlibs_digest.py)
        set_tests_properties(winlibs_digest PROPERTIES TIMEOUT 30)
        add_test(NAME build_cache_saves COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_build_cache_saves.py)
        set_tests_properties(build_cache_saves PROPERTIES TIMEOUT 30)
        add_test(NAME progress_comment_concurrency COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_progress_comment_concurrency.py)
        set_tests_properties(progress_comment_concurrency PROPERTIES TIMEOUT 30)
        add_test(NAME eligibility_paths COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_eligibility_paths.py)
        add_test(NAME release_workflow COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_release_workflow.py)
        set_tests_properties(release_workflow PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 11)
            if(shard EQUAL 0)
                set(conventions_test_name conventions_function_bodies)
            else()
                set(conventions_test_name conventions_function_bodies_shard_${shard})
            endif()
            add_test(NAME ${conventions_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_comments.py --shard ${shard}/12)
            set_tests_properties(${conventions_test_name} PROPERTIES TIMEOUT 120)
        endforeach()
        add_test(NAME performance_csv COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_csv.py)
        set_tests_properties(performance_csv PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(performance_bisect_test_name performance_bisect)
            else()
                set(performance_bisect_test_name performance_bisect_shard_${shard})
            endif()
            add_test(NAME ${performance_bisect_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_bisect.py --shard ${shard}/4)
            set_tests_properties(${performance_bisect_test_name} PROPERTIES TIMEOUT 20)
        endforeach()
        add_test(NAME emsdk_pin COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_emsdk_pin.py)
        set_tests_properties(emsdk_pin PROPERTIES TIMEOUT 20)
        set(conventions_wrapped_declarations_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_wrapped_declarations.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${conventions_wrapped_declarations_source}")
        file(STRINGS "${conventions_wrapped_declarations_source}" conventions_wrapped_declarations_cases REGEX "^class [A-Za-z0-9_]*Tests\\(|^    def test_")
        set(conventions_wrapped_declarations_class "")
        set(conventions_wrapped_declarations_first TRUE)
        foreach(test_case IN LISTS conventions_wrapped_declarations_cases)
            if(test_case MATCHES "^class ([A-Za-z0-9_]+)")
                set(conventions_wrapped_declarations_class "${CMAKE_MATCH_1}")
            elseif(test_case MATCHES "^    def (test_[A-Za-z0-9_]+)")
                if(conventions_wrapped_declarations_first)
                    set(conventions_wrapped_declarations_name conventions_wrapped_declarations)
                    set(conventions_wrapped_declarations_first FALSE)
                else()
                    set(conventions_wrapped_declarations_name conventions_wrapped_declarations_${conventions_wrapped_declarations_class}_${CMAKE_MATCH_1})
                endif()
                add_test(NAME ${conventions_wrapped_declarations_name} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_wrapped_declarations.py "${conventions_wrapped_declarations_class}.${CMAKE_MATCH_1}")
                set_tests_properties(${conventions_wrapped_declarations_name} PROPERTIES TIMEOUT 20)
            endif()
        endforeach()
        add_test(NAME conventions_ci_gate COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_ci_gate.py)
        set_tests_properties(conventions_ci_gate PROPERTIES TIMEOUT 20)
        add_test(NAME preview_pad_timeline COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_preview_pad_timeline.py)
        set_tests_properties(preview_pad_timeline PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(conventions_git_errors_test_name conventions_git_errors)
            else()
                set(conventions_git_errors_test_name conventions_git_errors_shard_${shard})
            endif()
            add_test(NAME ${conventions_git_errors_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_git.py --shard ${shard}/4)
            set_tests_properties(${conventions_git_errors_test_name} PROPERTIES TIMEOUT 20)
        endforeach()
        add_test(NAME tools_base_ref COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_base_ref.py)
        set_tests_properties(tools_base_ref PROPERTIES TIMEOUT 20)
        add_test(NAME tools_configure_diff COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_compare_configure_checks.py)
        set_tests_properties(tools_configure_diff PROPERTIES TIMEOUT 20)
        add_test(NAME ctest_no_tests_flag COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_ctest_no_tests_flag.py)
        set_tests_properties(ctest_no_tests_flag PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_doc_links COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_doc_links.py)
        set_tests_properties(conventions_doc_links PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 1 3)
            add_test(NAME conventions_doc_anchors_shard_${shard} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_doc_anchors.py --shard ${shard}/4)
            set_tests_properties(conventions_doc_anchors_shard_${shard} PROPERTIES TIMEOUT 20)
        endforeach()
        add_test(NAME conventions_doc_anchors COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_doc_anchors.py --shard 0/4)
        set_tests_properties(conventions_doc_anchors PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(conventions_unknown_nids_test_name conventions_unknown_nids)
            else()
                set(conventions_unknown_nids_test_name conventions_unknown_nids_shard_${shard})
            endif()
            add_test(NAME ${conventions_unknown_nids_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_unknown_nids.py --shard ${shard}/4)
            set_tests_properties(${conventions_unknown_nids_test_name} PROPERTIES TIMEOUT 20)
        endforeach()
        add_test(NAME conventions_duplicate_nids COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_duplicate_nids.py)
        set_tests_properties(conventions_duplicate_nids PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_debt_length COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_debt_length.py)
        set_tests_properties(conventions_debt_length PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(conventions_debt_fragments_test_name conventions_debt_fragments)
            else()
                set(conventions_debt_fragments_test_name conventions_debt_fragments_shard_${shard})
            endif()
            add_test(NAME ${conventions_debt_fragments_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_debt_fragments.py --shard ${shard}/4)
            set_tests_properties(${conventions_debt_fragments_test_name} PROPERTIES TIMEOUT 20)
        endforeach()
        add_test(NAME conventions_debt_labels COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_debt_labels.py)
        set_tests_properties(conventions_debt_labels PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_helpers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_helpers.py)
        set_tests_properties(conventions_helpers PROPERTIES TIMEOUT 20)
        add_test(NAME test_registration COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_test_registration.py RegistrationTests)
        set_tests_properties(test_registration PROPERTIES TIMEOUT 60)
        set(test_registration_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_test_registration.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${test_registration_source}")
        file(STRINGS "${test_registration_source}" test_registration_classes REGEX "^class [A-Za-z0-9_]*Tests\\(")
        foreach(test_class IN LISTS test_registration_classes)
            string(REGEX REPLACE "^class ([A-Za-z0-9_]+).*" "\\1" test_class "${test_class}")
            if(NOT test_class STREQUAL "RegistrationTests")
                add_test(NAME test_registration_${test_class} COMMAND ${Python3_EXECUTABLE} "${test_registration_source}" ${test_class})
                set_tests_properties(test_registration_${test_class} PROPERTIES TIMEOUT 60)
            endif()
        endforeach()
        add_test(NAME unbuilt_exports COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_unbuilt_exports.py)
        set_tests_properties(unbuilt_exports PROPERTIES TIMEOUT 20)
        add_test(NAME check_emutls_imports COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_emutls_imports.py)
        set_tests_properties(check_emutls_imports PROPERTIES TIMEOUT 20)
        add_test(NAME test_script_registration COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/check_test_registration.py --scripts)
        set_tests_properties(test_script_registration PROPERTIES TIMEOUT 60)
        add_test(NAME tools_sanitizer_json COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_sanitizer_json.py)
        set_tests_properties(tools_sanitizer_json PROPERTIES TIMEOUT 20)
        add_test(NAME build_eligibility COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_build_eligibility.py)
        set_tests_properties(build_eligibility PROPERTIES TIMEOUT 20)
        add_test(NAME tools_release_notes_check COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_release_notes_check.py)
        set_tests_properties(tools_release_notes_check PROPERTIES TIMEOUT 20)
        add_test(NAME tools_prepare_release_notes COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_prepare_release_notes.py)
        add_test(NAME check_skips_ctest COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_skips_ctest.py)
        set_tests_properties(check_skips_ctest PROPERTIES TIMEOUT 30)
        add_test(NAME tools_frame_replay_against_cpu COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_frame_replay_against_cpu.py)
        set_tests_properties(tools_frame_replay_against_cpu PROPERTIES TIMEOUT 60)
        add_test(NAME pr_intake_reopen COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_intake_workflow.py)
        set_tests_properties(pr_intake_reopen PROPERTIES TIMEOUT 60)
        add_test(NAME tools_pe_inventory COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_pe_symbol_inventory.py)
        set_tests_properties(tools_pe_inventory PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 5)
            if(shard EQUAL 0)
                set(rebase_verify_test_name rebase_verify)
            else()
                set(rebase_verify_test_name rebase_verify_shard_${shard})
            endif()
            add_test(NAME ${rebase_verify_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_rebase_verify.py --shard ${shard}/6)
            set_tests_properties(${rebase_verify_test_name} PROPERTIES TIMEOUT 60)
        endforeach()
        add_test(NAME check_test_registration_script COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_test_registration.py)
        set_tests_properties(check_test_registration_script PROPERTIES TIMEOUT 60)
        add_test(NAME check_skips COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_skips.py
            SkipJsonTests RequiredTestsTests SkipReportTests NotRunTests)
        add_test(NAME check_skips_privilege COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_skips.py CheckSkipsTests SymlinkPrivilegeLimitationTests)
        add_test(NAME check_skips_ctest_policy COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_skips.py CtestSkipPolicyTests)
        add_test(NAME check_skips_device_policy COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_skips.py DeviceSkipPolicyTests DeviceLimitationsTests HighRefreshLimitationTests EnvironmentLoaderRetentionTests)
        add_test(NAME check_skips_cli_output COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_skips.py SkipCliOutputTests)
        set_tests_properties(check_skips check_skips_privilege check_skips_ctest_policy
            check_skips_device_policy check_skips_cli_output PROPERTIES TIMEOUT 20)
        add_test(NAME tools_decoder_reference COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_decoder_reference.py)
        set_tests_properties(tools_decoder_reference PROPERTIES TIMEOUT 20)
        add_test(NAME relinker_seed_manifest COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_seed_manifest.py)
        set_tests_properties(relinker_seed_manifest PROPERTIES TIMEOUT 20)
        add_test(NAME relinker_benchmark_arguments COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_benchmark_arguments.py)
        set_tests_properties(relinker_benchmark_arguments PROPERTIES TIMEOUT 20)
        add_test(NAME sanitizer_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_sanitizer_report.py)
        set_tests_properties(sanitizer_report PROPERTIES TIMEOUT 20)
        add_test(NAME sanitizer_comparison COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_compare_sanitizer_runs.py)
        set_tests_properties(sanitizer_comparison PROPERTIES TIMEOUT 20)
        add_test(NAME relinker_fuzz_fixture_warnings COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_fuzz_fixture_warnings.py)
        set_tests_properties(relinker_fuzz_fixture_warnings PROPERTIES TIMEOUT 20)
        add_test(NAME select_tests COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_select_tests.py)
        set_tests_properties(select_tests PROPERTIES TIMEOUT 20)
        add_test(NAME relinker_test_step COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_test_step.py)
        set_tests_properties(relinker_test_step PROPERTIES TIMEOUT 20)
        add_test(NAME tools_self_inspect COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_inspect_self.py)
        set_tests_properties(tools_self_inspect PROPERTIES TIMEOUT 20)
        add_test(NAME check_main_sync COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_main_sync.py CheckMainSyncTests)
        set_tests_properties(check_main_sync PROPERTIES TIMEOUT 30)
        set(check_main_sync_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_main_sync.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${check_main_sync_source}")
        file(STRINGS "${check_main_sync_source}" check_main_sync_classes REGEX "^class [A-Za-z0-9_]*Tests\\(")
        foreach(test_class IN LISTS check_main_sync_classes)
            string(REGEX REPLACE "^class ([A-Za-z0-9_]+).*" "\\1" test_class "${test_class}")
            if(NOT test_class STREQUAL "CheckMainSyncTests")
                add_test(NAME check_main_sync_${test_class} COMMAND ${Python3_EXECUTABLE} "${check_main_sync_source}" ${test_class})
                set_tests_properties(check_main_sync_${test_class} PROPERTIES TIMEOUT 30)
            endif()
        endforeach()
        set(select_tests_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_select_tests.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${select_tests_source}")
        file(STRINGS "${select_tests_source}" select_tests_classes REGEX "^class [A-Za-z0-9_]*Tests\\(")
        foreach(test_class IN LISTS select_tests_classes)
            string(REGEX REPLACE "^class ([A-Za-z0-9_]+).*" "\\1" test_class "${test_class}")
            if(test_class STREQUAL "SelectTests")
                set_tests_properties(select_tests PROPERTIES ENVIRONMENT "ANYPS5_SELECT_TEST_CLASS=SelectTests" TIMEOUT 30)
            else()
                add_test(NAME select_tests_${test_class} COMMAND ${Python3_EXECUTABLE} "${select_tests_source}" ${test_class})
                set_tests_properties(select_tests_${test_class} PROPERTIES TIMEOUT 60)
            endif()
        endforeach()
        add_test(NAME relinker_fuzz_configurations COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_fuzz_configurations.py)
        set_tests_properties(relinker_fuzz_configurations PROPERTIES TIMEOUT 30)
        add_test(NAME configure_seed COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py ConfigureSeedTests)
        set_tests_properties(configure_seed PROPERTIES TIMEOUT 30)
        add_test(NAME configure_seed_paths COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py ConfigureSeedPathTests)
        set_tests_properties(configure_seed_paths PROPERTIES TIMEOUT 20)
        add_test(NAME configure_seed_check_name_round_trips COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py ConfigureSeedCheckNameRoundTripTests)
        set_tests_properties(configure_seed_check_name_round_trips PROPERTIES TIMEOUT 30)
        add_test(NAME configure_seed_round_trips COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py ConfigureSeedRoundTripTests)
        set_tests_properties(configure_seed_round_trips PROPERTIES TIMEOUT 30)
        add_test(NAME configure_seed_stdout COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py ConfigureSeedStdoutTests)
        set_tests_properties(configure_seed_stdout PROPERTIES TIMEOUT 20)
        add_test(NAME configure_seed_parsing COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py ChecksParsingTests)
        set_tests_properties(configure_seed_parsing PROPERTIES TIMEOUT 20)
        add_test(NAME configure_seed_selection COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py SelectionTests)
        set_tests_properties(configure_seed_selection PROPERTIES TIMEOUT 20)
        add_test(NAME configure_seed_render_line COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py RenderLineTests)
        set_tests_properties(configure_seed_render_line PROPERTIES TIMEOUT 20)
        add_test(NAME configure_seed_write_seed COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_configure_seed.py WriteSeedTests)
        set_tests_properties(configure_seed_write_seed PROPERTIES TIMEOUT 20)
        add_test(NAME vulkan_validation_gate_reports COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py ReportTests)
        add_test(NAME vulkan_validation_gate_encoding COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py EncodingTests)
        add_test(NAME vulkan_validation_gate_integration COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py IntegrationTests)
        add_test(NAME vulkan_validation_gate_timeouts COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py TimeoutTests)
        add_test(NAME vulkan_validation_gate_validation COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py ValidationTests)
        add_test(NAME vulkan_validation_gate_layers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py LayerTests)
        add_test(NAME vulkan_validation_gate_output COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py OutputTests)
        add_test(NAME vulkan_validation_gate_attribution COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py AttributionTests)
        add_test(NAME vulkan_validation_gate_setup COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py SetupTests)
        add_test(NAME vulkan_validation_gate_commands COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py CommandTests)
        if(WIN32)
            add_test(NAME vulkan_validation_gate_containment COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py ContainmentTests)
            add_test(NAME vulkan_validation_gate_nested_containment COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py NestedContainmentTests)
        endif()
        add_test(NAME frame_capture_minimize_replay COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_SOURCE_DIR}/tools/tests/test_frame_capture_minimize_replay.py)
        set_tests_properties(frame_capture_minimize_replay PROPERTIES TIMEOUT 20)
        add_test(NAME vulkan_validation_gate_arguments COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py ArgumentTests)
        add_test(NAME vulkan_validation_gate_identity COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py IdentityTests)
        add_test(NAME vulkan_validation_gate_cache COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py CacheTests)
        add_test(NAME vulkan_validation_gate_save COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py SaveTests)
        add_test(NAME vulkan_validation_gate_wait COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py WaitTests)
        add_test(NAME vulkan_validation_gate_parse_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_vulkan_validation_gate.py ParseReportTests)
        add_test(NAME stubgen COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_stubgen.py)
        set(debt_split_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_debt_split.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${debt_split_source}")
        file(STRINGS "${debt_split_source}" debt_split_cases REGEX "^class [A-Za-z0-9_]*Tests\\(|^    def test_")
        set(debt_split_class "")
        set(debt_split_first TRUE)
        foreach(test_case IN LISTS debt_split_cases)
            if(test_case MATCHES "^class ([A-Za-z0-9_]+)")
                set(debt_split_class "${CMAKE_MATCH_1}")
            elseif(test_case MATCHES "^    def (test_[A-Za-z0-9_]+)")
                if(debt_split_first)
                    set(debt_split_name debt_split)
                    set(debt_split_first FALSE)
                else()
                    set(debt_split_name debt_split_${debt_split_class}_${CMAKE_MATCH_1})
                endif()
                add_test(NAME ${debt_split_name} COMMAND ${Python3_EXECUTABLE}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_debt_split.py "${debt_split_class}.${CMAKE_MATCH_1}")
                set_tests_properties(${debt_split_name} PROPERTIES TIMEOUT 20)
            endif()
        endforeach()
        add_test(NAME debt_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_debt_report.py)
        foreach(shard RANGE 0 3)
            if(shard EQUAL 0)
                set(agc_test_split_test_name agc_test_split)
            else()
                set(agc_test_split_test_name agc_test_split_shard_${shard})
            endif()
            add_test(NAME ${agc_test_split_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_agc_test_split.py --shard ${shard}/4)
            set_tests_properties(${agc_test_split_test_name} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME debt_fold COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_debt_fold.py)
        add_test(NAME stubgen_stdout_newlines COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_stubgen_stdout_newlines.py)
        add_test(NAME hardware_oracle COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/hw-oracle/test_hw_oracle.py)
        add_test(NAME hardware_oracle_probe_catalog COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/hw-oracle/test_probe_catalog.py)
        set_tests_properties(hardware_oracle_probe_catalog PROPERTIES TIMEOUT 30)
        add_test(NAME job_reference_errors COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_job_reference_errors.py)
        set_tests_properties(job_reference_errors PROPERTIES TIMEOUT 20)
        add_test(NAME hardware_oracle_compare COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/hw-oracle/test_compare_results.py)
        set_tests_properties(hardware_oracle_compare PROPERTIES TIMEOUT 120)
        foreach(shard RANGE 0 4)
            if(shard EQUAL 0)
                set(pr_overlap_exports_test_name pr_overlap_exports)
            else()
                set(pr_overlap_exports_test_name pr_overlap_exports_shard_${shard})
            endif()
            add_test(NAME ${pr_overlap_exports_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_exports.py --shard ${shard}/5)
        endforeach()
        add_test(NAME pr_overlap_wrapped_exports COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_wrapped_exports.py)
        add_test(NAME pr_overlap_own_branch COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_own_branch.py)
        add_test(NAME main_sync_renames COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_main_sync_renames.py RenamedPathsTests.test_feature_rename_keeps_the_original_path)
        set_tests_properties(main_sync_renames PROPERTIES TIMEOUT 20)
        foreach(test_case IN ITEMS test_feature_rename_with_detection_disabled test_main_rename_keeps_the_original_path test_main_rename_with_detection_disabled)
            add_test(NAME main_sync_renames_${test_case} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_main_sync_renames.py RenamedPathsTests.${test_case})
            set_tests_properties(main_sync_renames_${test_case} PROPERTIES TIMEOUT 20)
        endforeach()
        add_test(NAME pr_overlap_errors COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_errors.py)
        add_test(NAME pr_overlap_branch_scan COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py BranchScanTests)
        add_test(NAME pr_overlap_branch_scan_probes COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py BranchProbeTests)
        add_test(NAME pr_overlap_branch_scan_cache COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py BranchCacheTests)
        add_test(NAME pr_overlap_branch_scan_paths COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py BranchPathTests)
        add_test(NAME pr_overlap_branch_scan_selection COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py BranchSelectionTests)
        add_test(NAME pr_overlap_branch_scan_alias COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py BranchAliasTests)
        add_test(NAME pr_overlap_branch_scan_export_changes COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py ExportChangeTests)
        add_test(NAME pr_overlap_branch_scan_exports COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_branch_scan.py ExportSourceTests)
        add_test(NAME pr_overlap_progress COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_progress.py)
        add_test(NAME pr_overlap_pages COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_pages.py)
        add_test(NAME pr_overlap_merge_bases COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_merge_bases.py)
        add_test(NAME pr_overlap_export_cache COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_export_cache.py)
        add_test(NAME pr_overlap_fail_closed COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_fail_closed.py)
        add_test(NAME pr_overlap_names COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_names.py NamesLookupTests)
        add_test(NAME pr_overlap_names_aliases COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_names.py NamesAliasTests)
        add_test(NAME pr_overlap_names_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pr_overlap_names.py NamesReportTests LibraryStatusScanTests)
        add_test(NAME nid_database_cache COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_nid_names.py)
        add_test(NAME sce_error COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_sce_error.py)
        set_tests_properties(sce_error PROPERTIES TIMEOUT 20)
        add_test(NAME release_package COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_package_release.py)
        add_test(NAME package_headers COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_package_headers.py)
        add_test(NAME linux_release_abi COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_linux_release_abi.py)
        set_tests_properties(linux_release_abi PROPERTIES TIMEOUT 60)
        add_test(NAME web_release COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_web_release.py)
        set_tests_properties(web_release PROPERTIES TIMEOUT 120)
        add_test(NAME web_library_assets COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_build_web.py)
        set_tests_properties(web_library_assets PROPERTIES TIMEOUT 20)
        add_test(NAME tools_pad_preview COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pad_preview.py)
        set_tests_properties(tools_pad_preview PROPERTIES TIMEOUT 20)
        add_test(NAME pad_input COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pad_input.py)
        set_tests_properties(pad_input PROPERTIES TIMEOUT 20)
        add_test(NAME harfbuzz_icu_script_names COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_harfbuzz_icu_script_names.py)
        set_tests_properties(harfbuzz_icu_script_names PROPERTIES TIMEOUT 20)
        add_test(NAME stale_conflicts_workflow COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_stale_conflicts_workflow.py)
        add_test(NAME pad_timeline COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_pad_timeline.py)
        set_tests_properties(pad_timeline PROPERTIES TIMEOUT 20)
        add_test(NAME runtime_call_graph COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_runtime_call_graph.py)
        set_tests_properties(runtime_call_graph PROPERTIES TIMEOUT 20)
        function(register_check_compile_remaining_tests)
            if(TEST check_compile)
                set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile.py")
                file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile.py"
                    check_compile_lines REGEX "^class[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*[(]|^    def test_")
                foreach(line IN LISTS check_compile_lines)
                    if(line MATCHES "^class[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*[(]")
                        set(check_compile_class "${CMAKE_MATCH_1}")
                    elseif(NOT check_compile_class MATCHES "^CheckCompile(Fixture|Tests|OutputTests)$")
                        string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${line}")
                        add_test(NAME check_compile_${check_compile_class}_${test_case} COMMAND ${Python3_EXECUTABLE}
                            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile.py ${check_compile_class}.${test_case})
                        set_tests_properties(check_compile_${check_compile_class}_${test_case} PROPERTIES TIMEOUT 60)
                    endif()
                endforeach()
            endif()
        endfunction()
        cmake_language(DEFER CALL register_check_compile_remaining_tests)
        set(check_compile_modes_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile_modes.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${check_compile_modes_source}")
        file(STRINGS "${check_compile_modes_source}" check_compile_modes_cases REGEX "^    def test_")
        foreach(test_case IN LISTS check_compile_modes_cases)
            string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${test_case}")
            add_test(NAME check_compile_modes_${test_case} COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile_modes.py" CheckCompileModeTests.${test_case})
            set_tests_properties(check_compile_modes_${test_case} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME behavior_replay COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_behavior_replay.py)
        set(diagnostics_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_diagnostics.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${diagnostics_test_source}")
        file(STRINGS "${diagnostics_test_source}" diagnostics_lines REGEX "^(class |    def test_)")
        foreach(line IN LISTS diagnostics_lines)
            if(line MATCHES "^class ([A-Za-z0-9_]+)")
                set(case_class "${CMAKE_MATCH_1}")
            elseif(line MATCHES "^    def (test_[a-z0-9_]+)")
                add_test(NAME diagnostics_${CMAKE_MATCH_1} COMMAND ${Python3_EXECUTABLE}
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_diagnostics.py" ${case_class}.${CMAKE_MATCH_1})
            endif()
        endforeach()
        add_test(NAME trace_digest COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_trace_digest.py)
        add_test(NAME memory_trace_address COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_memory_trace_address.py)
        set_tests_properties(memory_trace_address PROPERTIES TIMEOUT 20)
        add_test(NAME symbolize_samples COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_symbolize_samples.py)
        add_test(NAME ab_split COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ab_split.py)
        set_tests_properties(ab_split PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_bom_shebang COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_bom_shebang.py)
        set_tests_properties(conventions_bom_shebang PROPERTIES TIMEOUT 20)
        add_test(NAME tool_script_modes COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_tool_script_modes.py)
        set_tests_properties(tool_script_modes PROPERTIES TIMEOUT 20)
        add_test(NAME env_reference COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_env_reference.py)
        set_tests_properties(env_reference PROPERTIES TIMEOUT 20)
        set(env_reference_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_env_reference.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${env_reference_test_source}")
        file(STRINGS "${env_reference_test_source}" env_reference_cases REGEX "^    def test_")
        foreach(test_case IN LISTS env_reference_cases)
            string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${test_case}")
            add_test(NAME conventions_env_reference_${test_case} COMMAND ${Python3_EXECUTABLE}
                "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_env_reference.py" "EnvReferenceDiffTests.${test_case}")
            set_tests_properties(conventions_env_reference_${test_case} PROPERTIES TIMEOUT 30)
        endforeach()
        foreach(ctest_bundle_compare_class IN ITEMS BundleValidationTests OutcomeTests ObservationTests FingerprintTests CliTests CTestIntegrationTests WriteStdoutTests)
            add_test(NAME ctest_bundle_compare_${ctest_bundle_compare_class} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ctest_bundle_compare.py ${ctest_bundle_compare_class})
            set_tests_properties(ctest_bundle_compare_${ctest_bundle_compare_class} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME tools_annotation_symbols_json COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_annotation_symbols_json.py)
        set_tests_properties(tools_annotation_symbols_json PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_body_bom COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_body_bom.py)
        set_tests_properties(conventions_body_bom PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_blob_reads COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_blob_reads.py)
        set_tests_properties(conventions_blob_reads PROPERTIES TIMEOUT 20)
        add_test(NAME ab_split_csv COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ab_split_csv.py)
        set_tests_properties(ab_split_csv PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_agent_files COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_agent_files.py)
        set_tests_properties(conventions_agent_files PROPERTIES TIMEOUT 20)
        add_test(NAME tools_nid_offline COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_nid_offline.py)
        set_tests_properties(tools_nid_offline PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_alignment COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_alignment.py)
        set_tests_properties(conventions_alignment PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_heap_table COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_heap_table.py)
        set_tests_properties(conventions_heap_table PROPERTIES TIMEOUT 20)
        add_test(NAME conventions_comment_masking COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_comment_masking.py)
        set_tests_properties(conventions_comment_masking PROPERTIES TIMEOUT 20)
        add_test(NAME tools_intervals_complete COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_intervals_complete.py)
        set_tests_properties(tools_intervals_complete PROPERTIES TIMEOUT 20)
        add_test(NAME tools_sync_bench COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_libkernel_sync_bench.py)
        set_tests_properties(tools_sync_bench PROPERTIES TIMEOUT 20)
        add_test(NAME trace_intervals_csv COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_trace_intervals_csv.py)
        set_tests_properties(trace_intervals_csv PROPERTIES TIMEOUT 20)
        add_test(NAME trace_timeline COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_trace_timeline.py)
        set_tests_properties(trace_timeline PROPERTIES TIMEOUT 60)

        add_test(NAME trace_diff COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_trace_diff.py)
        set_tests_properties(trace_diff PROPERTIES TIMEOUT 60)
        set(trace_digest_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_trace_digest.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${trace_digest_test_source}")
        file(STRINGS "${trace_digest_test_source}" trace_digest_cases REGEX "^class |^    def test_")
        set(trace_digest_selections)
        foreach(test_case IN LISTS trace_digest_cases)
            if(test_case MATCHES "^class ([A-Za-z0-9_]+)")
                set(trace_digest_class "${CMAKE_MATCH_1}")
            elseif(trace_digest_class STREQUAL "TraceDigestTests")
                string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${test_case}")
                list(APPEND trace_digest_selections "${trace_digest_class}.${test_case}")
            else()
                list(APPEND trace_digest_selections "${trace_digest_class}")
            endif()
        endforeach()
        list(REMOVE_DUPLICATES trace_digest_selections)
        list(POP_FRONT trace_digest_selections trace_digest_first)
        set_tests_properties(trace_digest PROPERTIES ENVIRONMENT "TRACE_DIGEST_TEST=${trace_digest_first}" TIMEOUT 20)
        foreach(selection IN LISTS trace_digest_selections)
            string(REPLACE "." "_" test_name "${selection}")
            add_test(NAME trace_digest_${test_name} COMMAND ${Python3_EXECUTABLE} "${trace_digest_test_source}" "${selection}")
            set_tests_properties(trace_digest_${test_name} PROPERTIES TIMEOUT 20)
        endforeach()
        set(unwrap_self_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_unwrap_self.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${unwrap_self_test_source}")
        file(STRINGS "${unwrap_self_test_source}" unwrap_self_cases REGEX "^class |^    def test_")
        set(unwrap_self_first TRUE)
        foreach(test_case IN LISTS unwrap_self_cases)
            if(test_case MATCHES "^class ([A-Za-z0-9_]+)")
                set(unwrap_self_class "${CMAKE_MATCH_1}")
            else()
                string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${test_case}")
                if(unwrap_self_first)
                    set_tests_properties(unwrap_self PROPERTIES
                        ENVIRONMENT "UNWRAP_SELF_TEST=${unwrap_self_class}.${test_case}" TIMEOUT 30)
                    set(unwrap_self_first FALSE)
                else()
                    add_test(NAME unwrap_self_${unwrap_self_class}_${test_case} COMMAND ${Python3_EXECUTABLE}
                        "${unwrap_self_test_source}" "${unwrap_self_class}.${test_case}")
                    set_tests_properties(unwrap_self_${unwrap_self_class}_${test_case} PROPERTIES TIMEOUT 30)
                endif()
            endif()
        endforeach()
        add_test(NAME tools_headers_manifest COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_public_headers_manifest.py)
        set_tests_properties(tools_headers_manifest PROPERTIES TIMEOUT 20)
        foreach(shard RANGE 0 2)
            if(shard EQUAL 0)
                set(conventions_pr_template_test_name conventions_pr_template)
            else()
                set(conventions_pr_template_test_name conventions_pr_template_shard_${shard})
            endif()
            add_test(NAME ${conventions_pr_template_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_conventions_pr_template.py --shard ${shard}/3)
            set_tests_properties(${conventions_pr_template_test_name} PROPERTIES TIMEOUT 180)
        endforeach()
        add_test(NAME check_compile_preprocessor COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile_preprocessor.py)
        set_tests_properties(check_compile_preprocessor PROPERTIES TIMEOUT 20)
        set(check_compile_test_source "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile.py")
        set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${check_compile_test_source}")
        file(STRINGS "${check_compile_test_source}" check_compile_cases REGEX "^class[ \t]+[A-Za-z_][A-Za-z0-9_]*[ \t]*[(]|^    def test_")
        foreach(test_case IN LISTS check_compile_cases)
            if(test_case MATCHES "^class[ \t]+([A-Za-z_][A-Za-z0-9_]*)[ \t]*[(]")
                set(check_compile_class "${CMAKE_MATCH_1}")
            else()
                string(REGEX REPLACE "^    def (test_[A-Za-z0-9_]+).*" "\\1" test_case "${test_case}")
                add_test(NAME check_compile_${test_case} COMMAND ${Python3_EXECUTABLE}
                    "${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_check_compile.py" "${check_compile_class}.${test_case}")
                set_tests_properties(check_compile_${test_case} PROPERTIES TIMEOUT 30)
            endif()
        endforeach()
        add_test(NAME tools_seed_check COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_check_configure_seed.py)
        set_tests_properties(tools_seed_check PROPERTIES TIMEOUT 20)
        add_test(NAME tools_cmake_fuzzer_sanitizers COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/tests/test_cmake_fuzzer_sanitizers.py)
        set_tests_properties(tools_cmake_fuzzer_sanitizers PROPERTIES TIMEOUT 120)

        add_test(NAME title_run_paths COMMAND ${Python3_EXECUTABLE} -u
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_title_run_paths.py -v)
        set_tests_properties(title_run_paths PROPERTIES TIMEOUT 300)
        add_test(NAME title_run_summary_atomic COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_title_run_summary_atomic.py)
        set_tests_properties(title_run_summary_atomic PROPERTIES TIMEOUT 30)
        add_test(NAME title_run_identity COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_title_run_identity.py)
        set_tests_properties(title_run_identity PROPERTIES TIMEOUT 30)
        add_test(NAME performance_pair COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_pair.py)
        set_tests_properties(performance_pair PROPERTIES TIMEOUT 120)
        add_test(NAME performance_compare COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_compare.py)
        set_tests_properties(performance_compare PROPERTIES TIMEOUT 20)
        add_test(NAME presentmon_compare COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_presentmon_compare.py)
        set_tests_properties(presentmon_compare PROPERTIES TIMEOUT 30)
        add_test(NAME presentmon_manifest_path COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_presentmon_manifest_path.py)
        set_tests_properties(presentmon_manifest_path PROPERTIES TIMEOUT 30)
        add_test(NAME benchmark_compare COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_benchmark_compare.py)
        set_tests_properties(benchmark_compare PROPERTIES TIMEOUT 30)
        add_test(NAME frame_replay_report COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_frame_replay_report.py)
        set_tests_properties(frame_replay_report PROPERTIES TIMEOUT 30)
        foreach(shard RANGE 0 2)
            if(shard EQUAL 0)
                set(frame_replay_compare_test_name frame_replay_compare)
            else()
                set(frame_replay_compare_test_name frame_replay_compare_shard_${shard})
            endif()
            add_test(NAME ${frame_replay_compare_test_name} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_frame_replay_compare.py --shard ${shard}/3)
            set_tests_properties(${frame_replay_compare_test_name} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME title_run COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_title_run.py)
        set_tests_properties(title_run PROPERTIES TIMEOUT 60)
        foreach(performance_capture_class WindowParsing CaptureEnvironment CompletedCapture InvalidSummaries InvalidTraces BoundsAndLinks LossEvidence)
            add_test(NAME performance_capture_${performance_capture_class} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_capture.py ${performance_capture_class})
            set_tests_properties(performance_capture_${performance_capture_class} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME performance_capture_AbScheduleWarnings COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_capture.py AbScheduleWarnings)
        set_tests_properties(performance_capture_AbScheduleWarnings PROPERTIES TIMEOUT 30)
        add_test(NAME performance_console COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_performance_console.py)
        set_tests_properties(performance_console PROPERTIES TIMEOUT 30)
        foreach(performance_runner_class PerformancePhaseTests PerformanceRunTests PerformanceArgumentTests PerformanceMainTests PadPhaseReadinessTests)
            add_test(NAME performance_runner_${performance_runner_class} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_title_run_performance.py ${performance_runner_class})
            set_tests_properties(performance_runner_${performance_runner_class} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME relinker_fuzz_seeds COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_fuzz_seeds.py)
        set_tests_properties(relinker_fuzz_seeds PROPERTIES TIMEOUT 20)
        add_test(NAME relinker_benchmark_image COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_relinker_benchmark_image.py)
        set_tests_properties(relinker_benchmark_image PROPERTIES TIMEOUT 20)
        foreach(ctest_bundle_class Prepare Finish Path Cli CMake Repeat)
            string(TOLOWER "${ctest_bundle_class}" ctest_bundle_group)
            add_test(NAME ctest_bundle_${ctest_bundle_group} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ctest_bundle.py CTestBundle${ctest_bundle_class}Tests)
            set_tests_properties(ctest_bundle_${ctest_bundle_group} PROPERTIES TIMEOUT 30)
        endforeach()
        add_test(NAME ctest_bundle_write_stdout COMMAND ${Python3_EXECUTABLE}
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests/test_ctest_bundle.py WriteStdoutTests)
        set_tests_properties(ctest_bundle_write_stdout PROPERTIES TIMEOUT 30)
        get_property(tooling_tests_after DIRECTORY PROPERTY TESTS)
        list(REMOVE_ITEM tooling_tests_after ${tooling_tests_before})
        function(configure_tooling_tests)
            foreach(tooling_test IN LISTS ARGN)
                set_property(TEST ${tooling_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION
                    "GIT_CONFIG_GLOBAL=set:/dev/null" "GIT_CONFIG_NOSYSTEM=set:1")
                if(WIN32)
                    get_test_property(${tooling_test} TIMEOUT windows_tooling_timeout)
                    if(windows_tooling_timeout STREQUAL "windows_tooling_timeout-NOTFOUND" OR (windows_tooling_timeout MATCHES "^[0-9.]+$" AND windows_tooling_timeout LESS 120))
                        set_tests_properties(${tooling_test} PROPERTIES TIMEOUT 120)
                    endif()
                    set_property(TEST ${tooling_test} APPEND PROPERTY ENVIRONMENT_MODIFICATION "PYTHONUTF8=set:1")
                endif()
            endforeach()
        endfunction()
        configure_tooling_tests(${tooling_tests_after})
        function(configure_deferred_tooling_tests)
            get_property(deferred_tooling_tests DIRECTORY PROPERTY TESTS)
            list(FILTER deferred_tooling_tests INCLUDE REGEX "^check_compile_")
            configure_tooling_tests(${deferred_tooling_tests})
        endfunction()
        cmake_language(DEFER CALL configure_deferred_tooling_tests)
    endif()
    if(ANYPS5_ENABLE_TSAN AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_test_executable(tsan_lavapipe_unload_tests tools/tests/TsanLavapipeUnload.cpp)
        target_link_libraries(tsan_lavapipe_unload_tests PRIVATE ${CMAKE_DL_LIBS})
        set(tsanUnloadLibraries)
        foreach(libraryName vulkan_lvp LLVM pulsecommon)
            add_library(tsan_unload_${libraryName} MODULE tools/tests/TsanLavapipeUnloadLibrary.cpp)
            set_target_properties(tsan_unload_${libraryName} PROPERTIES
                OUTPUT_NAME ${libraryName}
                LIBRARY_OUTPUT_DIRECTORY "$<1:${ANYPS5_TEST_OUTPUT_DIRECTORY}/tsan_unload>")
            add_dependencies(tsan_lavapipe_unload_tests tsan_unload_${libraryName})
            list(APPEND tsanUnloadLibraries "$<TARGET_FILE:tsan_unload_${libraryName}>")
        endforeach()
        add_test(NAME tsan_lavapipe_unload COMMAND tsan_lavapipe_unload_tests ${tsanUnloadLibraries})
        set_tests_properties(tsan_lavapipe_unload PROPERTIES
            ENVIRONMENT "TSAN_OPTIONS=suppressions=${CMAKE_SOURCE_DIR}/tools/tsan-suppressions.txt"
            TIMEOUT 60)
    endif()
endif()

if(ANYPS5_RELINKER_ONLY)
    add_subdirectory(core/relinker)
    anyps5_apply_lto_exclusions()
    return()
endif()

if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES STREQUAL "x86_64")
    message(FATAL_ERROR "The full build on macOS is x86-64 only; configure without CMAKE_OSX_ARCHITECTURES or set it to x86_64")
endif()

set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
set(SDL_TEST OFF CACHE BOOL "" FORCE)
set(SDL_VIDEO ON CACHE BOOL "" FORCE)
set(SDL_RENDER OFF CACHE BOOL "" FORCE)
set(SDL_X11 ON CACHE BOOL "" FORCE)
set(SDL_WAYLAND ON CACHE BOOL "" FORCE)
set(SDL_OPENGL OFF CACHE BOOL "" FORCE)
set(SDL_OPENGLES OFF CACHE BOOL "" FORCE)
set(SDL_VULKAN ON CACHE BOOL "" FORCE)
set(SDL_JOYSTICK ON CACHE BOOL "" FORCE)
set(SDL_HAPTIC OFF CACHE BOOL "" FORCE)
set(SDL_HIDAPI ON CACHE BOOL "" FORCE)
set(SDL_SENSOR OFF CACHE BOOL "" FORCE)
set(SDL_STATIC_PIC ON CACHE BOOL "" FORCE)

function(anyps5_add_bundled_sdl2)
    set(CMAKE_EXE_LINKER_FLAGS "")
    set(HAVE_DLOPEN OFF)
    set(HAVE_CLOCK_GETTIME OFF)
    add_subdirectory(3rdparty/SDL2)
endfunction()

if(NOT ANYPS5_USE_SYSTEM_DEPS)
    anyps5_add_bundled_sdl2()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        get_directory_property(ANYPS5_SDL_WAYLAND DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_WAYLAND)
        if(ANYPS5_SDL_WAYLAND)
            get_directory_property(ANYPS5_SDL_WAYLAND_LIBDECOR DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_WAYLAND_LIBDECOR)
            include(cmake/PatchSdlWayland.cmake)
        endif()
        get_directory_property(ANYPS5_SDL_PULSEAUDIO DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_PULSEAUDIO)
        if(ANYPS5_SDL_PULSEAUDIO)
            include(cmake/PatchSdlPulseAudio.cmake)
        endif()
        get_directory_property(ANYPS5_SDL_X11_XRANDR DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_X11_XRANDR)
        if(NOT ANYPS5_SDL_X11_XRANDR)
            message(FATAL_ERROR "SDL has no XRandR support, so X11 display refresh rates cannot be queried. "
                "Install libxrandr-dev (Debian, Ubuntu) or libXrandr-devel (Fedora, openSUSE), "
                "enable SDL_X11_XRANDR, then rerun configuration.")
        endif()
        get_directory_property(ANYPS5_SDL_LIBUDEV DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_LIBUDEV_H)
        if(NOT ANYPS5_SDL_LIBUDEV)
            unset(HAVE_LIBUDEV_HEADER CACHE)
            message(FATAL_ERROR "SDL found no libudev development files, so it cannot open controllers through hidraw "
                "and a DualSense or DualShock 4 gets no touchpad, light bar or trigger effects. "
                "Install libudev-dev (Debian, Ubuntu) or systemd-devel (Fedora, openSUSE), then rerun configuration.")
        endif()
        get_directory_property(ANYPS5_SDL_PIPEWIRE DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_PIPEWIRE)
        get_directory_property(ANYPS5_SDL_PULSEAUDIO DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_PULSEAUDIO)
        get_directory_property(ANYPS5_SDL_ALSA DIRECTORY 3rdparty/SDL2 DEFINITION HAVE_ALSA)
        if(NOT ANYPS5_SDL_PIPEWIRE AND NOT ANYPS5_SDL_PULSEAUDIO AND NOT ANYPS5_SDL_ALSA)
            message(FATAL_ERROR "SDL found no PipeWire, PulseAudio or ALSA development files, so audio output would be silent. "
                "Install libpipewire-0.3-dev, libpulse-dev and libasound2-dev (Debian, Ubuntu), "
                "pipewire-devel, pulseaudio-libs-devel and alsa-lib-devel (Fedora), or "
                "pipewire-devel, libpulse-devel and alsa-devel (openSUSE), then rerun configuration.")
        endif()
    endif()
endif()
set(ARCHITECTURE x86_64)
set(FFMPEG_PREBUILT_DIR "" CACHE PATH "Directory containing an unpacked FFmpeg package")
if(FFMPEG_PREBUILT_DIR)
    cmake_path(ABSOLUTE_PATH FFMPEG_PREBUILT_DIR)
    if(FFMPEG_PREBUILT_DIR MATCHES "/[.][.](/|$)" AND EXISTS "${FFMPEG_PREBUILT_DIR}")
        while(FFMPEG_PREBUILT_DIR MATCHES "/[.][.](/|$)")
            string(FIND "${FFMPEG_PREBUILT_DIR}/" "/../" ffmpegParentOffset)
            math(EXPR ffmpegPrefixLength "${ffmpegParentOffset} + 1")
            string(SUBSTRING "${FFMPEG_PREBUILT_DIR}" 0 ${ffmpegPrefixLength} ffmpegPrefix)
            file(REAL_PATH "${ffmpegPrefix}" ffmpegPrefix)
            if(NOT CMAKE_HOST_WIN32 OR NOT ffmpegPrefix MATCHES "^//[^/]+/[^/]+$")
                cmake_path(GET ffmpegPrefix PARENT_PATH ffmpegPrefix)
            endif()
            math(EXPR ffmpegSuffixOffset "${ffmpegParentOffset} + 3")
            string(SUBSTRING "${FFMPEG_PREBUILT_DIR}" ${ffmpegSuffixOffset} -1 ffmpegSuffix)
            set(FFMPEG_PREBUILT_DIR "${ffmpegPrefix}${ffmpegSuffix}")
        endwhile()
        file(REAL_PATH "${FFMPEG_PREBUILT_DIR}" FFMPEG_PREBUILT_DIR)
    endif()
endif()
include(cmake/FfmpegPackage.cmake)
anyps5_add_ffmpeg(3rdparty/ffmpeg-core)
get_directory_property(ffmpegPackageDirectory DIRECTORY 3rdparty/ffmpeg-core DEFINITION FFMPEG_PREBUILT_DIR)
get_filename_component(ffmpegPackageDirectory "${ffmpegPackageDirectory}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/3rdparty/ffmpeg-core")
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/release-ffmpeg-notices.txt"
     CONTENT "${ffmpegPackageDirectory}/share/ffmpeg\n")
if(MINGW)
    target_link_libraries(ffmpeg INTERFACE bcrypt ole32 user32 ws2_32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(ffmpeg INTERFACE LINKER:--exclude-libs,ALL)
elseif(APPLE)
    get_target_property(ffmpegArchives ffmpeg INTERFACE_LINK_LIBRARIES)
    list(FILTER ffmpegArchives INCLUDE REGEX "\\.a$")
    foreach(ffmpegArchive IN LISTS ffmpegArchives)
        target_link_options(ffmpeg INTERFACE LINKER:-load_hidden,${ffmpegArchive})
    endforeach()
endif()

if(APS5_ENABLE_TRACY)
    include(cmake/Tracy.cmake)
endif()

set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
set(FT_DISABLE_HVF ON CACHE BOOL "" FORCE)
set(FT_ENABLE_ERROR_STRINGS ON CACHE BOOL "" FORCE)
set(SKIP_INSTALL_ALL ON CACHE BOOL "" FORCE)
if(NOT ANYPS5_USE_SYSTEM_DEPS)
    add_subdirectory(3rdparty/freetype EXCLUDE_FROM_ALL)
    set_target_properties(freetype PROPERTIES POSITION_INDEPENDENT_CODE ON)
    if(WIN32)
        get_target_property(freetypeSources freetype SOURCES)
        list(FILTER freetypeSources EXCLUDE REGEX "ftver\\.rc$")
        set_target_properties(freetype PROPERTIES SOURCES "${freetypeSources}")
    endif()
endif()

include(cmake/Jxr.cmake)

set(LIBUSB_BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(LIBUSB_INSTALL_TARGETS OFF CACHE BOOL "" FORCE)
set(LIBUSB_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(LIBUSB_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(LIBUSB_ENABLE_UDEV OFF CACHE BOOL "" FORCE)
if(APPLE)
    set(HAVE_PIPE2 "" CACHE INTERNAL "")
endif()
add_subdirectory(3rdparty/libusb-cmake EXCLUDE_FROM_ALL)
set_target_properties(usb-1.0 PROPERTIES POSITION_INDEPENDENT_CODE ON)

include(cmake/ZArchive.cmake)
include(cmake/Opus.cmake)
include(cmake/Sqlite.cmake)
include(cmake/Icu.cmake)
if(WIN32 OR APPLE OR (CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT ANYPS5_ENABLE_ASAN AND NOT ANYPS5_ENABLE_TSAN))
    set(MI_BUILD_SHARED ON CACHE BOOL "" FORCE)
    set(MI_BUILD_STATIC OFF CACHE BOOL "" FORCE)
    set(MI_BUILD_OBJECT OFF CACHE BOOL "" FORCE)
    set(MI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
    set(MI_OVERRIDE ON CACHE BOOL "" FORCE)
    set(MI_WIN_REDIRECT ON CACHE BOOL "" FORCE)
    set(MI_FREE_IS_CHECKED SHARED CACHE STRING "" FORCE)
    add_subdirectory(3rdparty/mimalloc EXCLUDE_FROM_ALL)
    if(MINGW)
        target_compile_definitions(mimalloc PRIVATE MI_MINGW_UCRT64=1)
        target_link_options(mimalloc PRIVATE -static
                LINKER:--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=strdup,--wrap=_strdup)
        target_sources(mimalloc PRIVATE ${CMAKE_SOURCE_DIR}/core/libs/allocator/RuntimeHeap.c)
    elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_link_options(mimalloc PRIVATE LINKER:--as-needed)
    endif()
endif()

add_subdirectory(core/shader/recompiler)
add_subdirectory(core/Decoder/Jpeg)
add_subdirectory(core/Decoder/Png)
add_subdirectory(core/libs)
add_subdirectory(core/relinker)
add_subdirectory(tools/library-oracle)
anyps5_apply_lto_exclusions()
