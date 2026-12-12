function(add_spirv_tools)
    if(NOT ANYPS5_ENABLE_SPIRV_TOOLS OR TARGET SPIRV-Tools-opt)
        return()
    endif()
    set(SPIRV-Headers_SOURCE_DIR "${ANYPS5_SPIRV_HEADERS_SOURCE_DIR}")
    set(SPIRV_SKIP_EXECUTABLES ON)
    set(SPIRV_SKIP_TESTS ON)
    if(MINGW)
        set(SKIP_SPIRV_TOOLS_INSTALL ON)
    endif()
    set(SPIRV_TOOLS_BUILD_STATIC ON)
    set(SPIRV_WERROR OFF)
    set(BUILD_SHARED_LIBS OFF)
    add_subdirectory("${PROJECT_SOURCE_DIR}/3rdparty/SPIRV-Tools" "${CMAKE_BINARY_DIR}/3rdparty/SPIRV-Tools" EXCLUDE_FROM_ALL)
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PatchSpirvTools.cmake")
endfunction()

function(shader_cache_final_step_sources out)
    set(sources
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvOptimizer.cmake"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/PatchSpirvTools.cmake"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderCacheVersion.cmake"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/include/SpirvBackend/SpirvOptimizer.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/include/SpirvBackend/SpirvSpecializedFinalStep.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvInstructionOperands.hpp")
    if(ANYPS5_ENABLE_SPIRV_TOOLS)
        list(APPEND sources "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvOptimizer.cpp")
    endif()
    set(${out} ${sources} PARENT_SCOPE)
endfunction()

function(add_spirv_optimizer target)
    if(NOT ANYPS5_ENABLE_SPIRV_TOOLS)
        return()
    endif()
    set(source "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvOptimizer.cpp")
    target_sources(${target} PRIVATE "${source}")
    if(WIN32)
        set_source_files_properties("${source}" TARGET_DIRECTORY ${target} PROPERTIES COMPILE_DEFINITIONS _WIN32_WINNT=0x0602)
    endif()
endfunction()
