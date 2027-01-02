if(BUILD_TESTING)
    add_test_executable(agc_preparation_inputs_tests
            tests/PreparationInputs.cpp
            Execution/src/Driver/Shaders/ShaderDiagnostics.cpp
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler/ControlFlow/src/RequestSerializer.cpp)
    include(${CMAKE_SOURCE_DIR}/core/shader/recompiler/ControlFlow/RequestFields.cmake)
    add_request_fields(agc_preparation_inputs_tests ${CMAKE_SOURCE_DIR}/core/shader/recompiler/ControlFlow/src/RequestFields)
    target_include_directories(agc_preparation_inputs_tests PRIVATE
            ${LIBS_INCLUDE_DIR}
            $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR})
    target_link_libraries(agc_preparation_inputs_tests PRIVATE libc libkernel)
    configure_windows_unwind(agc_preparation_inputs_tests)
    foreach(mode enabled disabled selected failure failure-only concurrent write-failure capture-write-failure clock-on clock-off clock-capture)
        add_test(NAME agc_preparation_inputs_${mode} COMMAND agc_preparation_inputs_tests ${mode})
        set_tests_properties(agc_preparation_inputs_${mode} PROPERTIES TIMEOUT 20)
        if(WIN32)
            set_tests_properties(agc_preparation_inputs_${mode} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_tests_properties(agc_preparation_inputs_clock-on PROPERTIES ENVIRONMENT "APS5_PAUSE_CLOCK_FOR_PIPELINES=1;APS5_FRAME_CAPTURE=")
    set_tests_properties(agc_preparation_inputs_clock-off PROPERTIES ENVIRONMENT "APS5_PAUSE_CLOCK_FOR_PIPELINES=0;APS5_FRAME_CAPTURE=")
    set_tests_properties(agc_preparation_inputs_clock-capture PROPERTIES ENVIRONMENT "APS5_PAUSE_CLOCK_FOR_PIPELINES=0;APS5_FRAME_CAPTURE=1")
endif()

function(ensure_agc_glslang)
    if(TARGET glslang AND TARGET SPIRV AND TARGET glslang-standalone)
        return()
    endif()

    if(TARGET glslang)
        if(NOT TARGET SPIRV)
            message(FATAL_ERROR "glslang exists but SPIRV target is missing")
        endif()
        if(NOT TARGET glslang-standalone)
            message(FATAL_ERROR "glslang exists but glslang-standalone target is missing")
        endif()
        return()
    endif()

    set(BUILD_SHARED_LIBS OFF)
    set(BUILD_EXTERNAL OFF)
    set(GLSLANG_TESTS OFF)
    set(GLSLANG_ENABLE_INSTALL OFF)
    set(ENABLE_GLSLANG_BINARIES ON)
    set(ENABLE_SPIRV ON)
    set(ENABLE_SPVREMAPPER OFF)
    set(ENABLE_HLSL OFF)
    set(ENABLE_OPT OFF)

    add_subdirectory(
            "${CMAKE_SOURCE_DIR}/3rdparty/glslang"
            "${CMAKE_BINARY_DIR}/3rdparty/glslang"
            EXCLUDE_FROM_ALL
    )
endfunction()

ensure_agc_glslang()

if(BUILD_TESTING AND WIN32)
    add_test_executable(agc_process_sampler_stack_tests tests/ProcessSamplerStack.cpp Execution/src/WorkerSampler.cpp)
    target_include_directories(agc_process_sampler_stack_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(agc_process_sampler_stack_tests PRIVATE libc)
    configure_windows_unwind(agc_process_sampler_stack_tests)
    add_test(NAME agc_process_sampler_stack COMMAND agc_process_sampler_stack_tests)
    set_tests_properties(agc_process_sampler_stack PROPERTIES TIMEOUT 20 ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
endif()

if(BUILD_TESTING)
    add_test_executable(agc_aspect_fit_tests tests/AspectFit.cpp Execution/src/AspectFit.cpp)
    target_include_directories(agc_aspect_fit_tests PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(agc_aspect_fit_tests PRIVATE libc)
    configure_windows_unwind(agc_aspect_fit_tests)
    add_test(NAME agc_aspect_fit COMMAND agc_aspect_fit_tests)
    set_tests_properties(agc_aspect_fit PROPERTIES TIMEOUT 20)
    if(WIN32)
        set_tests_properties(agc_aspect_fit PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

set(agcTextureDetileShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/TextureDetile.comp)
set(agcTextureDetileGeneratedRoot ${CMAKE_CURRENT_BINARY_DIR}/generated)
set(agcTextureDetileGeneratedDir ${agcTextureDetileGeneratedRoot}/prx/libSceAgcDriver/Graphics/shaders)
set(agcTextureDetileShaderSpv ${agcTextureDetileGeneratedDir}/TextureDetile.spv)
set(agcTextureDetileShaderHeader ${agcTextureDetileGeneratedDir}/TextureDetile_spv.h)
add_custom_command(
        OUTPUT "${agcTextureDetileShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcTextureDetileShaderSpv}" "${agcTextureDetileShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcTextureDetileShaderSpv} -DOUTPUT=${agcTextureDetileShaderHeader}
        -DSYMBOL=TEXTURE_DETILE_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcTextureDetileShaderSource}" glslang-standalone
        VERBATIM
)
set(agcTextureDetileImageShaderSpv ${agcTextureDetileGeneratedDir}/TextureDetileImage.spv)
set(agcTextureDetileImageShaderHeader ${agcTextureDetileGeneratedDir}/TextureDetileImage_spv.h)
add_custom_command(
        OUTPUT "${agcTextureDetileImageShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -DLINEAR_IMAGE=1 -o "${agcTextureDetileImageShaderSpv}" "${agcTextureDetileShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcTextureDetileImageShaderSpv} -DOUTPUT=${agcTextureDetileImageShaderHeader}
        -DSYMBOL=TEXTURE_DETILE_IMAGE_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcTextureDetileShaderSource}" glslang-standalone
        VERBATIM
)
set(agcTextureDetileWordsShaderSpv ${agcTextureDetileGeneratedDir}/TextureDetileWords.spv)
set(agcTextureDetileWordsShaderHeader ${agcTextureDetileGeneratedDir}/TextureDetileWords_spv.h)
add_custom_command(
        OUTPUT "${agcTextureDetileWordsShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -DWHOLE_WORDS=1 -o "${agcTextureDetileWordsShaderSpv}" "${agcTextureDetileShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcTextureDetileWordsShaderSpv} -DOUTPUT=${agcTextureDetileWordsShaderHeader}
        -DSYMBOL=TEXTURE_DETILE_WORDS_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcTextureDetileShaderSource}" glslang-standalone
        VERBATIM
)
set(agcTextureDetileImageWordsShaderSpv ${agcTextureDetileGeneratedDir}/TextureDetileImageWords.spv)
set(agcTextureDetileImageWordsShaderHeader ${agcTextureDetileGeneratedDir}/TextureDetileImageWords_spv.h)
add_custom_command(
        OUTPUT "${agcTextureDetileImageWordsShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -DLINEAR_IMAGE=1 -DWHOLE_WORDS=1 -o "${agcTextureDetileImageWordsShaderSpv}" "${agcTextureDetileShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcTextureDetileImageWordsShaderSpv} -DOUTPUT=${agcTextureDetileImageWordsShaderHeader}
        -DSYMBOL=TEXTURE_DETILE_IMAGE_WORDS_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcTextureDetileShaderSource}" glslang-standalone
        VERBATIM
)

set(agcMeshArgumentsShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/MeshArguments.comp)
foreach(agcReadbackKind IN ITEMS Uint Depth)
    string(TOUPPER ${agcReadbackKind} agcReadbackSymbol)
    if(agcReadbackKind STREQUAL "Depth")
        set(agcReadbackDepth 1)
    else()
        set(agcReadbackDepth 0)
    endif()
    set(agcReadbackSpv ${agcTextureDetileGeneratedDir}/MultisampleReadback${agcReadbackKind}.spv)
    set(agcReadbackHeader ${agcTextureDetileGeneratedDir}/MultisampleReadback${agcReadbackKind}_spv.h)
    add_custom_command(
            OUTPUT "${agcReadbackHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -DREAD_DEPTH=${agcReadbackDepth} -o "${agcReadbackSpv}" "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/MultisampleSampledReadback.comp"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcReadbackSpv} -DOUTPUT=${agcReadbackHeader}
            -DSYMBOL=MULTISAMPLE_READBACK_${agcReadbackSymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/MultisampleSampledReadback.comp" glslang-standalone
            VERBATIM
    )
    list(APPEND agcReadbackHeaders ${agcReadbackHeader})
endforeach()

set(agcMultisampleUploadSpv ${agcTextureDetileGeneratedDir}/MultisampleUpload.spv)
set(agcMultisampleUploadHeader ${agcTextureDetileGeneratedDir}/MultisampleUpload_spv.h)
set(agcMultisampleUploadFragSpv ${agcTextureDetileGeneratedDir}/MultisampleUploadFrag.spv)
set(agcMultisampleUploadFragHeader ${agcTextureDetileGeneratedDir}/MultisampleUploadFrag_spv.h)
add_custom_command(
        OUTPUT "${agcMultisampleUploadHeader}" "${agcMultisampleUploadFragHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcMultisampleUploadSpv}" "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/MultisampleUpload.comp"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcMultisampleUploadSpv} -DOUTPUT=${agcMultisampleUploadHeader}
        -DSYMBOL=MULTISAMPLE_UPLOAD_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -S frag -DCOLOR_ATTACHMENT_UPLOAD=1 -o "${agcMultisampleUploadFragSpv}" "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/MultisampleUpload.comp"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcMultisampleUploadFragSpv} -DOUTPUT=${agcMultisampleUploadFragHeader}
        -DSYMBOL=MULTISAMPLE_UPLOAD_FRAG_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/MultisampleUpload.comp" glslang-standalone
        VERBATIM
)

set(agcMeshArgumentsShaderSpv ${agcTextureDetileGeneratedDir}/MeshArguments.spv)
set(agcMeshArgumentsShaderHeader ${agcTextureDetileGeneratedDir}/MeshArguments_spv.h)
add_custom_command(
        OUTPUT "${agcMeshArgumentsShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcMeshArgumentsShaderSpv}" "${agcMeshArgumentsShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcMeshArgumentsShaderSpv} -DOUTPUT=${agcMeshArgumentsShaderHeader}
        -DSYMBOL=MESH_ARGUMENTS_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcMeshArgumentsShaderSource}" glslang-standalone
        VERBATIM
)

set(agcFirstPipelineShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/FirstPipeline.comp)
set(agcFirstPipelineShaderSpv ${agcTextureDetileGeneratedDir}/FirstPipeline.spv)
set(agcFirstPipelineShaderHeader ${agcTextureDetileGeneratedDir}/FirstPipeline_spv.h)
add_custom_command(
        OUTPUT "${agcFirstPipelineShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcFirstPipelineShaderSpv}" "${agcFirstPipelineShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcFirstPipelineShaderSpv} -DOUTPUT=${agcFirstPipelineShaderHeader}
        -DSYMBOL=FIRST_PIPELINE_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcFirstPipelineShaderSource}" glslang-standalone
        VERBATIM
)

set(agcPackedMergeShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/PackedMerge.comp)
set(agcPackedMergeShaderSpv ${agcTextureDetileGeneratedDir}/PackedMerge.spv)
set(agcPackedMergeShaderHeader ${agcTextureDetileGeneratedDir}/PackedMerge_spv.h)
add_custom_command(
        OUTPUT "${agcPackedMergeShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcPackedMergeShaderSpv}" "${agcPackedMergeShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcPackedMergeShaderSpv} -DOUTPUT=${agcPackedMergeShaderHeader}
        -DSYMBOL=PACKED_MERGE_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcPackedMergeShaderSource}" glslang-standalone
        VERBATIM
)

set(agcStagingCopyBackShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/StagingCopyBack.comp)
set(agcStagingCopyBackShaderSpv ${agcTextureDetileGeneratedDir}/StagingCopyBack.spv)
set(agcStagingCopyBackShaderHeader ${agcTextureDetileGeneratedDir}/StagingCopyBack_spv.h)
add_custom_command(
        OUTPUT "${agcStagingCopyBackShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcStagingCopyBackShaderSpv}" "${agcStagingCopyBackShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcStagingCopyBackShaderSpv} -DOUTPUT=${agcStagingCopyBackShaderHeader}
        -DSYMBOL=STAGING_COPY_BACK_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcStagingCopyBackShaderSource}" glslang-standalone
        VERBATIM
)

set(agcCmaskClearShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/CmaskClear.comp)
set(agcCmaskClearShaderSpv ${agcTextureDetileGeneratedDir}/CmaskClear.spv)
set(agcCmaskClearShaderHeader ${agcTextureDetileGeneratedDir}/CmaskClear_spv.h)
add_custom_command(
        OUTPUT "${agcCmaskClearShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcCmaskClearShaderSpv}" "${agcCmaskClearShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcCmaskClearShaderSpv} -DOUTPUT=${agcCmaskClearShaderHeader}
        -DSYMBOL=CMASK_CLEAR_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcCmaskClearShaderSource}" glslang-standalone
        VERBATIM
)

set(agcTextureRepackShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/TextureRepack.comp)
set(agcTextureRepackShaderSpv ${agcTextureDetileGeneratedDir}/TextureRepack.spv)
set(agcTextureRepackShaderHeader ${agcTextureDetileGeneratedDir}/TextureRepack_spv.h)
add_custom_command(
        OUTPUT "${agcTextureRepackShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcTextureRepackShaderSpv}" "${agcTextureRepackShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcTextureRepackShaderSpv} -DOUTPUT=${agcTextureRepackShaderHeader}
        -DSYMBOL=TEXTURE_REPACK_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcTextureRepackShaderSource}" glslang-standalone
        VERBATIM
)

set(agcBc1DecodeShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/Bc1Decode.comp)
set(agcBc1DecodeShaderSpv ${agcTextureDetileGeneratedDir}/Bc1Decode.spv)
set(agcBc1DecodeShaderHeader ${agcTextureDetileGeneratedDir}/Bc1Decode_spv.h)
add_custom_command(
        OUTPUT "${agcBc1DecodeShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcBc1DecodeShaderSpv}" "${agcBc1DecodeShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcBc1DecodeShaderSpv} -DOUTPUT=${agcBc1DecodeShaderHeader}
        -DSYMBOL=BC1_DECODE_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcBc1DecodeShaderSource}" glslang-standalone
        VERBATIM
)

set(agcDispatchArgumentsShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/DispatchArguments.comp)
set(agcDispatchArgumentsShaderSpv ${agcTextureDetileGeneratedDir}/DispatchArguments.spv)
set(agcDispatchArgumentsShaderHeader ${agcTextureDetileGeneratedDir}/DispatchArguments_spv.h)
add_custom_command(
        OUTPUT "${agcDispatchArgumentsShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcDispatchArgumentsShaderSpv}" "${agcDispatchArgumentsShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcDispatchArgumentsShaderSpv} -DOUTPUT=${agcDispatchArgumentsShaderHeader}
        -DSYMBOL=DISPATCH_ARGUMENTS_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcDispatchArgumentsShaderSource}" glslang-standalone
        VERBATIM
)

set(agcSplitSelectShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/SplitSelect.comp)
set(agcSplitSelectShaderSpv ${agcTextureDetileGeneratedDir}/SplitSelect.spv)
set(agcSplitSelectShaderHeader ${agcTextureDetileGeneratedDir}/SplitSelect_spv.h)
add_custom_command(
        OUTPUT "${agcSplitSelectShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcSplitSelectShaderSpv}" "${agcSplitSelectShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSplitSelectShaderSpv} -DOUTPUT=${agcSplitSelectShaderHeader}
        -DSYMBOL=SPLIT_SELECT_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcSplitSelectShaderSource}" glslang-standalone
        VERBATIM
)

set(agcStorePageGatherShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/StorePageGather.comp)
set(agcStorePageGatherShaderSpv ${agcTextureDetileGeneratedDir}/StorePageGather.spv)
set(agcStorePageGatherShaderHeader ${agcTextureDetileGeneratedDir}/StorePageGather_spv.h)
add_custom_command(
        OUTPUT "${agcStorePageGatherShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcStorePageGatherShaderSpv}" "${agcStorePageGatherShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcStorePageGatherShaderSpv} -DOUTPUT=${agcStorePageGatherShaderHeader}
        -DSYMBOL=STORE_PAGE_GATHER_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcStorePageGatherShaderSource}" glslang-standalone
        VERBATIM
)

set(agcSampleCounterShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/SampleCounter.comp)
set(agcSampleCounterShaderSpv ${agcTextureDetileGeneratedDir}/SampleCounter.spv)
set(agcSampleCounterShaderHeader ${agcTextureDetileGeneratedDir}/SampleCounter_spv.h)
add_custom_command(
        OUTPUT "${agcSampleCounterShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcSampleCounterShaderSpv}" "${agcSampleCounterShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSampleCounterShaderSpv} -DOUTPUT=${agcSampleCounterShaderHeader}
        -DSYMBOL=SAMPLE_COUNTER_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcSampleCounterShaderSource}" glslang-standalone
        VERBATIM
)

set(agcSampleDumpsShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/SampleDumps.comp)
set(agcSampleDumpsShaderSpv ${agcTextureDetileGeneratedDir}/SampleDumps.spv)
set(agcSampleDumpsShaderHeader ${agcTextureDetileGeneratedDir}/SampleDumps_spv.h)
add_custom_command(
        OUTPUT "${agcSampleDumpsShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcSampleDumpsShaderSpv}" "${agcSampleDumpsShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSampleDumpsShaderSpv} -DOUTPUT=${agcSampleDumpsShaderHeader}
        -DSYMBOL=SAMPLE_DUMPS_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcSampleDumpsShaderSource}" glslang-standalone
        VERBATIM
)
function(agc_embedded_shader SOURCE STEM SYMBOL OUT_LIST)
    set(source "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/${SOURCE}")
    set(spv "${agcTextureDetileGeneratedDir}/${STEM}.spv")
    set(header "${agcTextureDetileGeneratedDir}/${STEM}_spv.h")
    add_custom_command(
            OUTPUT "${header}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${spv}" "${source}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${spv} -DOUTPUT=${header}
            -DSYMBOL=${SYMBOL} -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${source}" glslang-standalone
            VERBATIM
    )
    set(${OUT_LIST} ${${OUT_LIST}} "${header}" PARENT_SCOPE)
endfunction()
set(agcDepthTransferShaderHeaders)
agc_embedded_shader(DepthToStorage.comp DepthToStorage DEPTH_TO_STORAGE_SPV agcDepthTransferShaderHeaders)
agc_embedded_shader(DepthConvert.comp DepthConvert DEPTH_CONVERT_SPV agcDepthTransferShaderHeaders)
agc_embedded_shader(DepthD24Lookup.frag DepthD24LookupFrag D16S8_D24_LOOKUP_FRAG_SPV agcDepthTransferShaderHeaders)
set(agcStagingCopyBackBoundShaderHeaders)
agc_embedded_shader(StagingCopyBackBound.comp StagingCopyBackBound STAGING_COPY_BACK_BOUND_SPV agcStagingCopyBackBoundShaderHeaders)
foreach(agcPresentationStage IN ITEMS Vert Frag)
    string(TOLOWER "${agcPresentationStage}" agcPresentationExtension)
    string(TOUPPER "${agcPresentationStage}" agcPresentationSymbol)
    set(agcPresentationShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/PresentationPass.${agcPresentationExtension})
    set(agcPresentationShaderSpv ${agcTextureDetileGeneratedDir}/PresentationPass${agcPresentationStage}.spv)
    set(agcPresentationShaderHeader ${agcTextureDetileGeneratedDir}/PresentationPass${agcPresentationStage}_spv.h)
    add_custom_command(
            OUTPUT "${agcPresentationShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcPresentationShaderSpv}" "${agcPresentationShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcPresentationShaderSpv} -DOUTPUT=${agcPresentationShaderHeader}
            -DSYMBOL=PRESENTATION_PASS_${agcPresentationSymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcPresentationShaderSource}" "${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/PqToSdr.glsl" glslang-standalone
            VERBATIM
    )
    list(APPEND agcPresentationShaderHeaders ${agcPresentationShaderHeader})
endforeach()
foreach(agcSampleOrderVariant IN ITEMS "R8;comp;-DTEXEL_FORMAT=r8ui" "R16;comp;-DTEXEL_FORMAT=r16ui" "R32;comp;-DTEXEL_FORMAT=r32ui" "RG32;comp;-DTEXEL_FORMAT=rg32ui" "RGBA32;comp;-DTEXEL_FORMAT=rgba32ui" "Vertex;vert;-DPLAIN=1" "Depth;frag;-DPLAIN=1" "StencilExport;frag;-DSTENCIL_EXPORT=1" "StencilBits;frag;-DSTENCIL_BITS=1" "DepthSingle;frag;-DDEPTH_SINGLE=1" "StencilExportSingle;frag;-DSTENCIL_EXPORT_SINGLE=1" "StencilBitsSingle;frag;-DSTENCIL_BITS_SINGLE=1")
    list(GET agcSampleOrderVariant 0 agcSampleOrderName)
    list(GET agcSampleOrderVariant 1 agcSampleOrderExtension)
    list(GET agcSampleOrderVariant 2 agcSampleOrderDefine)
    string(TOUPPER "${agcSampleOrderName}" agcSampleOrderSymbol)
    set(agcSampleOrderShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/SampleOrder.${agcSampleOrderExtension})
    set(agcSampleOrderShaderSpv ${agcTextureDetileGeneratedDir}/SampleOrder${agcSampleOrderName}.spv)
    set(agcSampleOrderShaderHeader ${agcTextureDetileGeneratedDir}/SampleOrder${agcSampleOrderName}_spv.h)
    add_custom_command(
            OUTPUT "${agcSampleOrderShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 ${agcSampleOrderDefine} -o "${agcSampleOrderShaderSpv}" "${agcSampleOrderShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSampleOrderShaderSpv} -DOUTPUT=${agcSampleOrderShaderHeader}
            -DSYMBOL=SAMPLE_ORDER_${agcSampleOrderSymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcSampleOrderShaderSource}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcSampleOrderShaderHeaders ${agcSampleOrderShaderHeader})
endforeach()
foreach(agcSampleZeroColorVariant IN ITEMS "R8;r8ui" "R16;r16ui" "R32;r32ui" "RG32;rg32ui" "RGBA32;rgba32ui")
    list(GET agcSampleZeroColorVariant 0 agcSampleZeroColorName)
    list(GET agcSampleZeroColorVariant 1 agcSampleZeroColorFormat)
    set(agcSampleZeroColorShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/SampleZeroColor.comp)
    set(agcSampleZeroColorShaderSpv ${agcTextureDetileGeneratedDir}/SampleZeroColor${agcSampleZeroColorName}.spv)
    set(agcSampleZeroColorShaderHeader ${agcTextureDetileGeneratedDir}/SampleZeroColor${agcSampleZeroColorName}_spv.h)
    add_custom_command(
            OUTPUT "${agcSampleZeroColorShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -DTEXEL_FORMAT=${agcSampleZeroColorFormat} -o "${agcSampleZeroColorShaderSpv}" "${agcSampleZeroColorShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSampleZeroColorShaderSpv} -DOUTPUT=${agcSampleZeroColorShaderHeader}
            -DSYMBOL=SAMPLE_ZERO_COLOR_${agcSampleZeroColorName}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcSampleZeroColorShaderSource}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcSampleZeroColorShaderHeaders ${agcSampleZeroColorShaderHeader})
endforeach()
foreach(agcBarycentricProbeVariant IN ITEMS "Vertex;vert;0;0" "Smooth;frag;0;0" "Linear;frag;1;0" "SmoothFragCoord;frag;0;1" "LinearFragCoord;frag;1;1")
    list(GET agcBarycentricProbeVariant 0 agcBarycentricProbeName)
    list(GET agcBarycentricProbeVariant 1 agcBarycentricProbeExtension)
    list(GET agcBarycentricProbeVariant 2 agcBarycentricProbeLinear)
    list(GET agcBarycentricProbeVariant 3 agcBarycentricProbeFragCoord)
    string(TOUPPER "${agcBarycentricProbeName}" agcBarycentricProbeSymbol)
    set(agcBarycentricProbeShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/BarycentricProbe.${agcBarycentricProbeExtension})
    set(agcBarycentricProbeShaderSpv ${agcTextureDetileGeneratedDir}/BarycentricProbe${agcBarycentricProbeName}.spv)
    set(agcBarycentricProbeShaderHeader ${agcTextureDetileGeneratedDir}/BarycentricProbe${agcBarycentricProbeName}_spv.h)
    add_custom_command(
            OUTPUT "${agcBarycentricProbeShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -DLINEAR=${agcBarycentricProbeLinear} -DFRAG_COORD=${agcBarycentricProbeFragCoord} -o "${agcBarycentricProbeShaderSpv}" "${agcBarycentricProbeShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcBarycentricProbeShaderSpv} -DOUTPUT=${agcBarycentricProbeShaderHeader}
            -DSYMBOL=BARYCENTRIC_PROBE_${agcBarycentricProbeSymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcBarycentricProbeShaderSource}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcBarycentricProbeShaderHeaders ${agcBarycentricProbeShaderHeader})
endforeach()
foreach(agcFirstSampleClass IN ITEMS Float Uint Sint Packed Nibble NibbleTruncated)
    string(TOUPPER "${agcFirstSampleClass}" agcFirstSampleSymbol)
    set(agcFirstSampleShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/FirstSample.frag)
    set(agcFirstSampleShaderSpv ${agcTextureDetileGeneratedDir}/FirstSample${agcFirstSampleClass}.spv)
    set(agcFirstSampleShaderHeader ${agcTextureDetileGeneratedDir}/FirstSample${agcFirstSampleClass}_spv.h)
    add_custom_command(
            OUTPUT "${agcFirstSampleShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -D${agcFirstSampleSymbol}_SAMPLES=1 -o "${agcFirstSampleShaderSpv}" "${agcFirstSampleShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcFirstSampleShaderSpv} -DOUTPUT=${agcFirstSampleShaderHeader}
            -DSYMBOL=FIRST_SAMPLE_${agcFirstSampleSymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcFirstSampleShaderSource}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcPresentationShaderHeaders ${agcFirstSampleShaderHeader})
endforeach()
foreach(agcOverlayStage IN ITEMS Vert Frag)
    string(TOLOWER "${agcOverlayStage}" agcOverlayExtension)
    string(TOUPPER "${agcOverlayStage}" agcOverlaySymbol)
    set(agcOverlayShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/PerformanceOverlay.${agcOverlayExtension})
    set(agcOverlayShaderSpv ${agcTextureDetileGeneratedDir}/PerformanceOverlay${agcOverlayStage}.spv)
    set(agcOverlayShaderHeader ${agcTextureDetileGeneratedDir}/PerformanceOverlay${agcOverlayStage}_spv.h)
    add_custom_command(
            OUTPUT "${agcOverlayShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcOverlayShaderSpv}" "${agcOverlayShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcOverlayShaderSpv} -DOUTPUT=${agcOverlayShaderHeader}
            -DSYMBOL=PERFORMANCE_OVERLAY_${agcOverlaySymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcOverlayShaderSource}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcPresentationShaderHeaders ${agcOverlayShaderHeader})
endforeach()
set(agcFsrIncludeDir ${CMAKE_SOURCE_DIR}/3rdparty/FidelityFX-FSR/ffx-fsr)
foreach(agcFsrFilter IN ITEMS Easu Rcas)
    string(TOUPPER "${agcFsrFilter}" agcFsrSymbol)
    set(agcFsrShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/shaders/Fsr${agcFsrFilter}.frag)
    set(agcFsrShaderSpv ${agcTextureDetileGeneratedDir}/Fsr${agcFsrFilter}Frag.spv)
    set(agcFsrShaderHeader ${agcTextureDetileGeneratedDir}/Fsr${agcFsrFilter}Frag_spv.h)
    add_custom_command(
            OUTPUT "${agcFsrShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTextureDetileGeneratedDir}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 "-I${agcFsrIncludeDir}" -o "${agcFsrShaderSpv}" "${agcFsrShaderSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcFsrShaderSpv} -DOUTPUT=${agcFsrShaderHeader}
            -DSYMBOL=FSR_${agcFsrSymbol}_FRAG_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcFsrShaderSource}" "${agcFsrIncludeDir}/ffx_a.h" "${agcFsrIncludeDir}/ffx_fsr1.h" glslang-standalone
            VERBATIM
    )
    list(APPEND agcPresentationShaderHeaders ${agcFsrShaderHeader})
endforeach()

set(agcDriverSources
        ${CMAKE_CURRENT_SOURCE_DIR}/Export.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Unimplemented.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/CompileMemory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ComputePipelineCapture.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/DisplayBuffer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/DisplayFormat.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HmdOutput.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HostHdr.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/DeviceAccess.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Diagnostics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/CapturedChunks.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DataHitVerification.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/Dispatch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchAhead.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchCache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchCacheStatistics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchInsert.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchRelocate.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchLookup.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/DispatchTiming.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/IndirectDispatch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Dispatch/VariantValidation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/Draw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawProgramTrace.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawCache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawCacheStatistics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawCapture.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawTargetHistory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawDecode.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawLookup.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawPipeline.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawPrecheck.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawRegisterKey.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawRelocate.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/DrawTiming.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Draw/IndirectDraw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/EntryPoints.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Lifecycle.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/BufferCopy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/BufferFill.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/CaptureDiagnostics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/CaptureValidation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/WriteEvidence.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/WrittenBuffers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Memory/WrittenBufferIndex.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Packets/CommandValidation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Packets/PacketExecution.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Packets/PacketFlush.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Packets/PacketHistory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Packets/PacketMemory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Packets/PacketTiming.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Presentation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Queues/QueueCensus.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Queues/QueueWorker.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Queues/Submission.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Queues/StallPrompt.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Queues/SubmissionRing.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Queues/WorkerAffinity.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Shaders/OffsetLift.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Shaders/OffsetTwins.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Shaders/ShaderDiagnostics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Shaders/ShaderRegistry.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/DeferredLabels.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/LabelHistory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/LabelLedger.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/LabelWriters.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/SynchronizationStatistics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/WaitMemory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Synchronization/WaitStatistics.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/WorkerSampler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HostAllocator.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PerformanceTrace.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ProfileOutput.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PerformanceTraceThread.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/TraceFile.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ThreadPriority.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/GuestMemory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/MemoryTypes.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ShaderMemory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/AliasWrites.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/BdaFeatures.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/SubgroupClock.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HostReport.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HostReportSources.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HostMemorySplit.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/HostReportVulkan.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Profiles.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ProfilesApply.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ShaderDeviceProfile.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Pm4.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/NanSpeculationCounters.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ResultWarnings.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/SubmissionCapture.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/FrameCapture.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/FrameRecorder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/VulkanDevice.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PipelineVariantTraceFile.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/OpenXr.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Float16NanProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Float16FmaProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/FloatFlushProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/FragmentBarycentricProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/FloatProbeTolerance.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Float16ConversionProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/ImageViewMinLodProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/LaneOperationProbe.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/StartupProbeCache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/FirstPipeline.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/AspectFit.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PresentationScaler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PresentationPass.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PresentationUpscaler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PerformanceOverlay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/KeyboardOverlay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/PadStatusOverlay.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Screenshot.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/BarycentricGeometryCache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/Draw.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/DepthSurface.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/DeviceImageKeys.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/DescriptorHeap.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/BindlessTable.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/TextureService.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/BindlessResolvers.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MultisampleTarget.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/FirstSampleCopy.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ColorTargetLayout.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ColorTargetTransfer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/Pipeline.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/RenderOverride.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PipelineLibrary.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PipelineCache.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PipelineJournal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ShaderRequestJournal.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/RuntimeSwitches.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PipelineInputs.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PipelineInputRecording.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/Resources.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/CommandCheckpoints.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/DeferredDestruction.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MemoryAccounting.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MemoryBudget.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PlaceholderImages.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/Recorder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/LabelDemand.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/QueueSubmitter.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ParallelCompare.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ShaderInputState.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ShaderResources.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ShaderAddressResources.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/SpirvStoreReach.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/GuestBufferMemory.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MapImportGate.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ResidentMirror.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ReferenceStorage.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/BdaResources.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/BufferAddress.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/ShaderValidation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/DescriptorValidation.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/State.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/GuestTextureResource.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/GuestSamplerResource.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/TextureFormat.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/DccMetadata.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/TextureTiling.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MultisampleTextureLayout.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/TextureDetiler.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/TextureDetilerDepthLookup.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/TextureDetilerStartup.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MultisampleReadback.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/MultisampleUpload.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/Texture.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/PassHazards.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/RecordingPool.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/SampleOrder.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/SampleZeroColor.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/StagedMerge.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/BarrierBatch.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/UnitShadow.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Graphics/src/Sampler.cpp
        ${agcSampleOrderShaderHeaders}
        ${agcSampleZeroColorShaderHeaders}
        ${agcBarycentricProbeShaderHeaders}
        ${agcTextureDetileShaderHeader}
        ${agcReadbackHeaders}
        ${agcMultisampleUploadHeader}
        ${agcMultisampleUploadFragHeader}
        ${agcCmaskClearShaderHeader}
        ${agcPackedMergeShaderHeader}
        ${agcMeshArgumentsShaderHeader}
        ${agcFirstPipelineShaderHeader}
        ${agcStagingCopyBackShaderHeader}
        ${agcTextureDetileImageShaderHeader}
        ${agcTextureRepackShaderHeader}
        ${agcDispatchArgumentsShaderHeader}
        ${agcSplitSelectShaderHeader}
        ${agcStorePageGatherShaderHeader}
        ${agcTextureDetileWordsShaderHeader}
        ${agcTextureDetileImageWordsShaderHeader}
        ${agcSampleCounterShaderHeader}
        ${agcSampleDumpsShaderHeader}
        ${agcPresentationShaderHeaders}
        ${agcDepthTransferShaderHeaders}
        ${agcStagingCopyBackBoundShaderHeaders}
        ${agcBc1DecodeShaderHeader}
        ${CMAKE_CURRENT_SOURCE_DIR}/Eq/src/Event.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Eq/src/Query.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Resource/src/Lifecycle.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Resource/src/Registration.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/State/src/Configuration.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/State/src/Status.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Submit/src/Acb.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Submit/src/CommandBuffer.cpp
        ${CMAKE_CURRENT_SOURCE_DIR}/Submit/src/Dcb.cpp
)

find_package(Git QUIET)
set(agcEnvironmentReference ${CMAKE_SOURCE_DIR}/docs/dev/ENVIRONMENT.md)
set(agcBootFeatureSwitchesHeader ${agcTextureDetileGeneratedRoot}/prx/libSceAgcDriver/BootFeatureSwitches.hpp)
add_custom_command(
        OUTPUT ${agcBootFeatureSwitchesHeader}
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcEnvironmentReference} -DOUTPUT=${agcBootFeatureSwitchesHeader}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/boot_feature_switches.cmake
        DEPENDS ${agcEnvironmentReference} ${CMAKE_CURRENT_SOURCE_DIR}/boot_feature_switches.cmake
        VERBATIM
)
list(APPEND agcDriverSources ${agcBootFeatureSwitchesHeader})
set(agcTraceRevisionHeader ${agcTextureDetileGeneratedRoot}/prx/libSceAgcDriver/TraceRevision.hpp)
add_custom_target(agc_trace_revision
        COMMAND ${CMAKE_COMMAND} -DGIT=${GIT_EXECUTABLE} -DSOURCE=${CMAKE_SOURCE_DIR} -DOUTPUT=${agcTraceRevisionHeader} -P ${CMAKE_CURRENT_SOURCE_DIR}/trace_revision.cmake
        BYPRODUCTS ${agcTraceRevisionHeader}
        VERBATIM
)
set(agcZlibIncludeDir ${CMAKE_SOURCE_DIR}/3rdparty/libjpeg-turbo/src/spng/zlib)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/TraceFile.cpp PROPERTIES
        INCLUDE_DIRECTORIES ${agcZlibIncludeDir}
)
set_property(SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/VulkanDevice.cpp APPEND PROPERTY COMPILE_DEFINITIONS VK_ENABLE_BETA_EXTENSIONS)

set(agcStartupProbeVersionInputs
        Execution/include/Float16ConversionProbe.hpp
        Execution/src/Float16ConversionProbe.cpp
        Execution/include/Float16FmaProbe.hpp
        Execution/src/Float16FmaProbe.cpp
        Execution/include/Float16NanProbe.hpp
        Execution/src/Float16NanProbe.cpp
        Execution/include/Float32FlushControl.hpp
        Execution/include/FloatFlushProbe.hpp
        Execution/src/FloatFlushProbe.cpp
        Execution/include/FloatProbeTolerance.hpp
        Execution/src/FloatProbeTolerance.cpp
        Execution/include/FragmentBarycentricProbe.hpp
        Execution/src/FragmentBarycentricProbe.cpp
        Execution/include/ImageViewMinLodProbe.hpp
        Execution/src/ImageViewMinLodProbe.cpp
        Execution/include/LaneOperationProbe.hpp
        Execution/src/LaneOperationProbe.cpp
        Execution/include/StartupProbeCache.hpp
        Execution/src/StartupProbeCache.cpp
        Graphics/shaders/BarycentricProbe.vert
        Graphics/shaders/BarycentricProbe.frag
)
set(agcStartupProbeVersionDeps)
foreach(agcProbeInput IN LISTS agcStartupProbeVersionInputs)
    list(APPEND agcStartupProbeVersionDeps "${CMAKE_CURRENT_SOURCE_DIR}/${agcProbeInput}")
endforeach()
string(JOIN " " agcStartupProbeVersionInputArg ${agcStartupProbeVersionInputs})
set(agcStartupProbeVersionSource "${CMAKE_CURRENT_BINARY_DIR}/generated/StartupProbeSourceVersion.cpp")
add_custom_command(
        OUTPUT "${agcStartupProbeVersionSource}"
        COMMAND ${CMAKE_COMMAND}
                "-DROOT=${CMAKE_CURRENT_SOURCE_DIR}"
                "-DOUTPUT=${agcStartupProbeVersionSource}"
                "-DINPUTS=${agcStartupProbeVersionInputArg}"
                -P "${CMAKE_CURRENT_SOURCE_DIR}/StartupProbeVersion.cmake"
        DEPENDS ${agcStartupProbeVersionDeps} "${CMAKE_CURRENT_SOURCE_DIR}/StartupProbeVersion.cmake"
        VERBATIM
)

add_library(libSceAgcDriver SHARED EXCLUDE_FROM_ALL
        ${agcDriverSources}
        "${agcStartupProbeVersionSource}"
)
add_dependencies(libSceAgcDriver agc_trace_revision)

target_include_directories(libSceAgcDriver PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${agcTextureDetileGeneratedRoot}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler/RdnaDecoder/include
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_OPENXR_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)

file(GLOB_RECURSE agcShaderCacheGuardSources CONFIGURE_DEPENDS RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}"
        "${CMAKE_CURRENT_SOURCE_DIR}/*.cpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/*.hpp"
        "${CMAKE_CURRENT_SOURCE_DIR}/*.h"
)
list(FILTER agcShaderCacheGuardSources EXCLUDE REGEX "^(tests|tools)/")
add_shader_recompiler(shader_recompiler_agc_driver libc
        GUARD_SOURCES
        ${agcShaderCacheGuardSources}
)

target_include_directories(libSceAgcDriver INTERFACE
        $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
)

target_link_libraries(libSceAgcDriver PRIVATE
        shader_recompiler_agc_driver
        decoder_png
        SDL2-static
        libc
        libkernel
        anyps5_thermal_reader
        jpeg_turbo
        libzstd_static
        mbedcrypto
        ${CMAKE_DL_LIBS}
)
if(WIN32)
    target_link_libraries(libSceAgcDriver PRIVATE pdh)
endif()
set(APS5_AGC_PROFILE "" CACHE STRING "Profile-guided build of the AGC driver: generate or use")
if(APS5_AGC_PROFILE STREQUAL "generate")
    foreach(agcProfileTarget libSceAgcDriver shader_recompiler_agc_driver)
        target_compile_options(${agcProfileTarget} PRIVATE -fprofile-generate -fprofile-update=atomic)
    endforeach()
    target_compile_definitions(libSceAgcDriver PRIVATE APS5_PROFILE_GENERATE)
    target_link_options(libSceAgcDriver PRIVATE -fprofile-generate)
elseif(APS5_AGC_PROFILE STREQUAL "use")
    foreach(agcProfileTarget libSceAgcDriver shader_recompiler_agc_driver)
        target_compile_options(${agcProfileTarget} PRIVATE -fprofile-use -fprofile-correction -Wno-missing-profile -Wno-coverage-mismatch)
    endforeach()
endif()
target_include_directories(libSceAgcDriver SYSTEM PRIVATE ${CMAKE_SOURCE_DIR}/3rdparty/zstd/lib)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libSceAgcDriver PRIVATE LINKER:--exclude-libs,libzstd.a)
endif()
if(APS5_ENABLE_TRACY)
    target_link_libraries(libSceAgcDriver PUBLIC TracyClient)
endif()
if(MINGW OR CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_link_options(libSceAgcDriver PRIVATE LINKER:--exclude-libs,$<TARGET_FILE_NAME:decoder_png>)
endif()

set_target_properties(libSceAgcDriver PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(libSceAgcDriver)
if(WIN32)
    target_link_options(libSceAgcDriver PRIVATE LINKER:--exclude-symbols=_Znwy:_Znay:_ZnwyRKSt9nothrow_t:_ZnayRKSt9nothrow_t:_ZdlPv:_ZdaPv:_ZdlPvy:_ZdaPvy:_ZdlPvRKSt9nothrow_t:_ZdaPvRKSt9nothrow_t)
endif()
if(MINGW AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
    set(agcStdExportScript "${CMAKE_CURRENT_BINARY_DIR}/libSceAgcDriverStdExports.ver")
    file(CONFIGURE OUTPUT "${agcStdExportScript}" CONTENT "{\n  local:\n    _ZSt*;\n    _ZNSt*;\n    _ZNKSt*;\n    _ZNRSt*;\n    _ZNKRSt*;\n    _ZNOSt*;\n    _ZNKOSt*;\n    _ZNSa*;\n    _ZNKSa*;\n};\n")
    target_link_options(libSceAgcDriver PRIVATE "LINKER:--version-script=${agcStdExportScript}")
    set_property(TARGET libSceAgcDriver APPEND PROPERTY LINK_DEPENDS "${agcStdExportScript}")
endif()

if(WIN32)
    set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/GuestMemory.cpp ${CMAKE_CURRENT_SOURCE_DIR}/Execution/src/Driver/Lifecycle.cpp PROPERTIES COMPILE_DEFINITIONS _WIN32_WINNT=0x0602)
endif()

foreach(runtimeLinkFlag IN ITEMS -static-libgcc -static-libstdc++ -static)
    string(REPLACE "${runtimeLinkFlag}" "" CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS}")
endforeach()

set(agcSampleLodShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/SampleLod.comp)
set(agcTestShaderGeneratedRoot ${CMAKE_CURRENT_BINARY_DIR}/generated-tests)
set(agcBindlessLookupSource ${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/BindlessLookup.comp)
set(agcBindlessLookupSpv ${agcTestShaderGeneratedRoot}/BindlessLookup.spv)
set(agcBindlessLookupHeader ${agcTestShaderGeneratedRoot}/BindlessLookup_spv.h)
add_custom_command(
        OUTPUT "${agcBindlessLookupHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.2 -o "${agcBindlessLookupSpv}" "${agcBindlessLookupSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcBindlessLookupSpv} -DOUTPUT=${agcBindlessLookupHeader}
        -DSYMBOL=BINDLESS_LOOKUP_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcBindlessLookupSource}" "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake" glslang-standalone
        VERBATIM
)
add_custom_target(agc_bindless_lookup_shader DEPENDS "${agcBindlessLookupHeader}")

set(agcSampleLodShaderSpv ${agcTestShaderGeneratedRoot}/SampleLod.spv)
set(agcSampleLodShaderHeader ${agcTestShaderGeneratedRoot}/SampleLod_spv.h)
add_custom_command(
        OUTPUT "${agcSampleLodShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcSampleLodShaderSpv}" "${agcSampleLodShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSampleLodShaderSpv} -DOUTPUT=${agcSampleLodShaderHeader}
        -DSYMBOL=SAMPLE_LOD_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcSampleLodShaderSource}" glslang-standalone
        VERBATIM
)

set(agcSampleArrayShaderSource ${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/SampleArray.comp)
set(agcSampleArrayShaderSpv ${agcTestShaderGeneratedRoot}/SampleArray.spv)
set(agcSampleArrayShaderHeader ${agcTestShaderGeneratedRoot}/SampleArray_spv.h)
add_custom_command(
        OUTPUT "${agcSampleArrayShaderHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcSampleArrayShaderSpv}" "${agcSampleArrayShaderSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcSampleArrayShaderSpv} -DOUTPUT=${agcSampleArrayShaderHeader}
        -DSYMBOL=SAMPLE_ARRAY_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcSampleArrayShaderSource}" glslang-standalone
        VERBATIM
)

foreach(agcTriangleStage IN ITEMS vert frag)
    set(agcTriangleSource ${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/Triangle.${agcTriangleStage})
    set(agcTriangleSpv ${agcTestShaderGeneratedRoot}/Triangle_${agcTriangleStage}.spv)
    set(agcTriangleHeader ${agcTestShaderGeneratedRoot}/Triangle_${agcTriangleStage}_spv.h)
    add_custom_command(
            OUTPUT "${agcTriangleHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcTriangleSpv}" "${agcTriangleSource}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcTriangleSpv} -DOUTPUT=${agcTriangleHeader}
            -DSYMBOL=TRIANGLE_${agcTriangleStage}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${agcTriangleSource}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcTriangleHeaders "${agcTriangleHeader}")
endforeach()

foreach(agcCoverStage IN ITEMS vert frag)
    string(TOUPPER "${agcCoverStage}" agcCoverSymbol)
    set(agcCoverShaderSpv ${agcTestShaderGeneratedRoot}/Cover_${agcCoverStage}.spv)
    set(agcCoverShaderHeader ${agcTestShaderGeneratedRoot}/Cover_${agcCoverStage}_spv.h)
    add_custom_command(
            OUTPUT "${agcCoverShaderHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcCoverShaderSpv}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/Cover.${agcCoverStage}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcCoverShaderSpv} -DOUTPUT=${agcCoverShaderHeader}
            -DSYMBOL=COVER_${agcCoverSymbol}_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/Cover.${agcCoverStage}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcCoverShaderHeaders ${agcCoverShaderHeader})
endforeach()

set(agcBufferUpdateSource ${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/BufferUpdate.comp)
set(agcBufferUpdateSpv ${agcTestShaderGeneratedRoot}/BufferUpdate.spv)
set(agcBufferUpdateHeader ${agcTestShaderGeneratedRoot}/BufferUpdate_spv.h)
add_custom_command(
        OUTPUT "${agcBufferUpdateHeader}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
        COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcBufferUpdateSpv}" "${agcBufferUpdateSource}"
        COMMAND ${CMAKE_COMMAND} -DINPUT=${agcBufferUpdateSpv} -DOUTPUT=${agcBufferUpdateHeader}
        -DSYMBOL=BUFFER_UPDATE_SPV -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
        DEPENDS "${agcBufferUpdateSource}" glslang-standalone
        VERBATIM
)

foreach(agcVertexRangeShader IN ITEMS VertexRange.vert VertexRangeProducer.frag)
    string(REPLACE "." "_" agcVertexRangeName "${agcVertexRangeShader}")
    string(TOUPPER "${agcVertexRangeName}_SPV" agcVertexRangeSymbol)
    set(agcVertexRangeSpv ${agcTestShaderGeneratedRoot}/${agcVertexRangeName}.spv)
    set(agcVertexRangeHeader ${agcTestShaderGeneratedRoot}/${agcVertexRangeName}_spv.h)
    add_custom_command(
            OUTPUT "${agcVertexRangeHeader}"
            COMMAND ${CMAKE_COMMAND} -E make_directory "${agcTestShaderGeneratedRoot}"
            COMMAND "$<TARGET_FILE:glslang-standalone>" -V --target-env vulkan1.1 -o "${agcVertexRangeSpv}" "${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/${agcVertexRangeShader}"
            COMMAND ${CMAKE_COMMAND} -DINPUT=${agcVertexRangeSpv} -DOUTPUT=${agcVertexRangeHeader}
            -DSYMBOL=${agcVertexRangeSymbol} -P "${CMAKE_CURRENT_SOURCE_DIR}/embed_spirv.cmake"
            DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/${agcVertexRangeShader}" glslang-standalone
            VERBATIM
    )
    list(APPEND agcVertexRangeHeaders ${agcVertexRangeHeader})
endforeach()

set(ANYPS5_AGC_EXECUTION_TESTS "" CACHE STRING "tests/execution sources to build, by file name without extension; the others build a stub that reports a skip. Empty builds all")

if(ANYPS5_AGC_EXECUTION_TESTS)
    add_subdirectory(tests)
    set_source_files_properties(tests/ExecutionTestNotBuilt.cpp PROPERTIES HEADER_FILE_ONLY ON)
endif()
set(agcExecutionPchTarget)
file(GLOB agcExecutionTestSources CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/execution/*.cpp)
set(agcExecutionTests)
set(agcExecutionTestNames)
foreach(agcExecutionTestSource IN LISTS agcExecutionTestSources)
    get_filename_component(agcExecutionTestName ${agcExecutionTestSource} NAME_WE)
    list(APPEND agcExecutionTestNames "${agcExecutionTestName}")
    if(NOT WIN32 AND (agcExecutionTestName STREQUAL "CommittedReadMapping"
            OR agcExecutionTestName STREQUAL "DepthComparedShared"
            OR agcExecutionTestName STREQUAL "GuestStoreImportRace"
            OR agcExecutionTestName STREQUAL "LabelDemandIdle"
            OR agcExecutionTestName STREQUAL "LabelDemandTexturePage"
            OR agcExecutionTestName STREQUAL "UploadCacheUnreadablePiece"
            OR agcExecutionTestName STREQUAL "TransferBytesSummary"
            OR agcExecutionTestName STREQUAL "LabelReadTrapStores"
            OR agcExecutionTestName STREQUAL "MemoryTypes"))
        continue()
    endif()
    if(NOT APPLE AND agcExecutionTestName STREQUAL "ImportOverReadTrap")
        continue()
    endif()
    if(NOT APPLE AND agcExecutionTestName STREQUAL "ImportReadTrap")
        continue()
    endif()
    if(ANYPS5_AGC_EXECUTION_TESTS AND NOT agcExecutionTestName IN_LIST ANYPS5_AGC_EXECUTION_TESTS)
        set(agcExecutionTestSource ${CMAKE_CURRENT_SOURCE_DIR}/tests/ExecutionTestNotBuilt.cpp)
        set(agcExecutionTestObjects $<TARGET_OBJECTS:agc_execution_test_not_built>)
    else()
        set(agcExecutionTestObjects)
    endif()
    string(REGEX REPLACE "([a-z0-9])([A-Z])" "\\1_\\2" agcExecutionTestName "${agcExecutionTestName}")
    string(TOLOWER "agc_driver_${agcExecutionTestName}_tests" agcExecutionTest)
    add_test_executable(${agcExecutionTest} EXCLUDE_FROM_ALL ${agcExecutionTestSource} ${agcExecutionTestObjects})
    target_include_directories(${agcExecutionTest} PRIVATE
            ${LIBS_INCLUDE_DIR}
            $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )
    set_target_properties(${agcExecutionTest} PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(${agcExecutionTest})
    target_compile_definitions(${agcExecutionTest} PRIVATE VK_ENABLE_BETA_EXTENSIONS)
    set(agcExecutionTestEnvironment)
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        set(agcExecutionTestEnvironment ${CMAKE_CURRENT_SOURCE_DIR}/tests/execution/TestEnvironment.hpp)
        if(agcExecutionTestObjects OR CMAKE_DISABLE_PRECOMPILE_HEADERS)
            target_compile_options(${agcExecutionTest} PRIVATE -include ${agcExecutionTestEnvironment})
        endif()
    endif()
    if(NOT agcExecutionTestObjects)
        target_link_libraries(${agcExecutionTest} PRIVATE libSceAgcDriver SDL2-static libc)
        if(agcExecutionPchTarget)
            target_precompile_headers(${agcExecutionTest} REUSE_FROM ${agcExecutionPchTarget})
        else()
            set(agcExecutionPchTarget ${agcExecutionTest})
            target_precompile_headers(${agcExecutionTest} PRIVATE
                    ${agcExecutionTestEnvironment}
                    ${CMAKE_CURRENT_SOURCE_DIR}/tests/execution/VulkanTestDevice.hpp
                    <array> <iostream> <span> <string> <vector>)
        endif()
    endif()
    if(CMAKE_CXX_COMPILER_LAUNCHER MATCHES "ccache")
        set_target_properties(${agcExecutionTest} PROPERTIES CXX_COMPILER_LAUNCHER
                "${CMAKE_COMMAND};-E;env;CCACHE_SLOPPINESS=pch_defines,time_macros;${CMAKE_CXX_COMPILER_LAUNCHER}")
    endif()
    list(APPEND agcExecutionTests ${agcExecutionTest})
endforeach()

add_test_executable(agc_read_lane_elimination_tests EXCLUDE_FROM_ALL tests/ReadLaneElimination.cpp)
target_include_directories(agc_read_lane_elimination_tests PRIVATE ${CMAKE_SOURCE_DIR}/core/shader/recompiler)
target_link_libraries(agc_read_lane_elimination_tests PRIVATE shader_recompiler_agc_driver libc)
set_target_properties(agc_read_lane_elimination_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_read_lane_elimination_tests)
if(BUILD_TESTING)
    set_target_properties(agc_read_lane_elimination_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_read_lane_elimination COMMAND agc_read_lane_elimination_tests)
    if(WIN32)
        set_tests_properties(agc_read_lane_elimination PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

function(agc_add_default_test agcTest)
    string(REGEX REPLACE "_tests$" "" agcTestName "${agcTest}")
    set_target_properties(${agcTest} PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME ${agcTestName} COMMAND ${agcTest})
    set_tests_properties(${agcTestName} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(${agcTestName} PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endfunction()

function(agc_add_draw_pipeline_test agcTestName)
    add_test(NAME ${agcTestName}_draw_pipeline COMMAND ${agcTestName}_tests)
    set_tests_properties(${agcTestName}_draw_pipeline PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(${agcTestName}_draw_pipeline PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME ${agcTestName}_plan_verify COMMAND ${agcTestName}_tests)
    set_tests_properties(${agcTestName}_plan_verify PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_DRAW_PIPELINE=1;APS5_PIPELINED_DRAWS=32;APS5_PIPELINE_DISPATCH=1;APS5_VERIFY_DRAW_PLAN=1" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(${agcTestName}_plan_verify PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endfunction()

function(agc_add_spirv_mode_tests agcTest)
    if(NOT TARGET ${agcTest})
        return()
    endif()
    set_target_properties(${agcTest} PROPERTIES EXCLUDE_FROM_ALL OFF)
    string(REGEX REPLACE "_tests$" "" agcTestBaseName "${agcTest}")
    foreach(agcSpirvMode IN ITEMS default full none)
        if(agcSpirvMode STREQUAL "default")
            set(agcTestName "${agcTestBaseName}")
            set(agcSpirvEnvironment "--unset=APS5_SPIRV_OPT")
        else()
            set(agcTestName "${agcTestBaseName}_${agcSpirvMode}")
            set(agcSpirvEnvironment "APS5_SPIRV_OPT=${agcSpirvMode}")
        endif()
        add_test(NAME ${agcTestName} COMMAND ${CMAKE_COMMAND} -E env
                ${agcSpirvEnvironment} "$<TARGET_FILE:${agcTest}>")
        set_tests_properties(${agcTestName} PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 60 SKIP_RETURN_CODE 77)
        if(agcTest STREQUAL "agc_spirv13_image_tests")
            set_tests_properties(${agcTestName} PROPERTIES TIMEOUT 30)
        endif()
        if(WIN32)
            set_tests_properties(${agcTestName} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
endfunction()

if(BUILD_TESTING)
    foreach(agcTest IN LISTS agcExecutionTests)
        if(agcTest STREQUAL "agc_driver_buffer_descriptor_differential_tests" OR agcTest STREQUAL "agc_driver_formatted_store_dst_sel_tests" OR agcTest STREQUAL "agc_driver_runtime_buffer_spans_tests" OR agcTest STREQUAL "agc_driver_constant_store_tests" OR agcTest STREQUAL "agc_driver_flat_apertures_tests" OR agcTest STREQUAL "agc_driver_image_packed_signed_tests" OR agcTest STREQUAL "agc_driver_pipeline_optimized_readback_tests" OR agcTest STREQUAL "agc_driver_rcp_hardware_tests" OR agcTest STREQUAL "agc_driver_root_hardware_tests" OR agcTest STREQUAL "agc_driver_transcendental_hardware_tests" OR (NOT WIN32 AND agcTest STREQUAL "agc_driver_submit_cause_summary_tests"))
            continue()
        endif()
        agc_add_default_test(${agcTest})
    endforeach()
endif()

foreach(agcExecutionTestName IN LISTS ANYPS5_AGC_EXECUTION_TESTS)
    if(NOT agcExecutionTestName IN_LIST agcExecutionTestNames)
        message(FATAL_ERROR "ANYPS5_AGC_EXECUTION_TESTS names ${agcExecutionTestName}, which does not match a tests/execution source name")
    endif()
endforeach()
option(ANYPS5_REQUIRE_CPU_LEAD_TEST "Register agc_driver_sparse_dma_buf_cpu_lead, which fails instead of skipping when the nonzero-lead dma-buf CPU publish cannot run (bench only)" OFF)

add_library(agc_allocation_failure_test_objects OBJECT EXCLUDE_FROM_ALL
        tests/AllocationFailure.cpp
)
target_include_directories(agc_allocation_failure_test_objects PRIVATE ${LIBS_INCLUDE_DIR})
set_target_properties(agc_allocation_failure_test_objects PROPERTIES CXX_EXTENSIONS OFF)

if(BUILD_TESTING)
    if(MINGW)
        target_sources(libSceAgcDriver PRIVATE tests/AllocationCounter.cpp)
        target_link_options(libSceAgcDriver PRIVATE LINKER:--wrap=_Znwy LINKER:--exclude-symbols=__wrap__Znwy)
    endif()
    add_library(agc_guest_memory_test_objects OBJECT
            Execution/src/GuestMemory.cpp
            Execution/src/ProfileOutput.cpp
            Graphics/src/RuntimeSwitches.cpp
            Execution/src/PerformanceTraceThread.cpp
    )
    target_include_directories(agc_guest_memory_test_objects PRIVATE ${LIBS_INCLUDE_DIR})
    target_link_libraries(agc_guest_memory_test_objects PRIVATE shader_recompiler_agc_driver libc)
    set_target_properties(agc_guest_memory_test_objects PROPERTIES CXX_EXTENSIONS OFF)

    file(GLOB agcTestFragments CONFIGURE_DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/tests/cmake/*.cmake)
    list(SORT agcTestFragments)
    foreach(agcTestFragment IN LISTS agcTestFragments)
        include(${agcTestFragment})
    endforeach()
    target_include_directories(agc_driver_gcn_compare_exec_writes_tests PRIVATE $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>)
endif()

if(BUILD_TESTING)
    set_tests_properties(agc_driver_msaa_dcc_state ${multisampledDccClearTests} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(${multisampledDccClearTests} PROPERTIES SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_driver_dithered_alpha_to_coverage agc_driver_two_sample_dithered_alpha_to_coverage agc_driver_alpha_to_coverage_sample_mask_export agc_driver_two_sample_alpha_to_coverage_sample_mask_export ${multisampledDccClearTests} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    if(Python3_Interpreter_FOUND)
        set(prebuiltDiscoveryModes plain relative plain-long)
        if(WIN32)
            list(APPEND prebuiltDiscoveryModes extended extended-forward device extended-long)
        endif()
        foreach(prebuiltDiscoveryMode IN LISTS prebuiltDiscoveryModes)
            set(prebuiltDiscoveryTest agc_shader_prebuilt_discovery_${prebuiltDiscoveryMode})
            add_test(NAME ${prebuiltDiscoveryTest} COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_shader_cache_prebuilt_discovery.py
                $<TARGET_FILE:agc_shader_disk_cache_tests> ${prebuiltDiscoveryMode})
            set_tests_properties(${prebuiltDiscoveryTest} PROPERTIES TIMEOUT 20)
            if(WIN32)
                set_tests_properties(${prebuiltDiscoveryTest} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
    endif()

    set_tests_properties(${agcGuestMemoryLifetimeTests} PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIN_WAIT_MS=1000;APS5_HEAP_CACHE_MIB=4"
            SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_tests_properties(agc_driver_guest_memory_lifetime_heap_uncached PROPERTIES
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIN_WAIT_MS=1000;APS5_HEAP_CACHE_MIB=0")
    if(WIN32)
        set_tests_properties(${agcGuestMemoryLifetimeTests} PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_PROCESSOR STREQUAL "x86_64" AND Python3_Interpreter_FOUND AND ANYPS5_RELINKER_CLI)
        add_library(agc_guest_memory_lifetime_fixture SHARED tests/GuestMemoryLifetimeFixture.cpp)
        target_include_directories(agc_guest_memory_lifetime_fixture PRIVATE
                ${LIBS_INCLUDE_DIR}
                ${CMAKE_SOURCE_DIR}/core/shader/recompiler
                ${CMAKE_SOURCE_DIR}/3rdparty/Vulkan-Headers/include
                ${CMAKE_SOURCE_DIR}/3rdparty/SPIRV-Headers/include)
        target_link_libraries(agc_guest_memory_lifetime_fixture PRIVATE libSceAgcDriver SDL2-static libc)
        add_dependencies(agc_guest_memory_lifetime_fixture relinker libkernel)
        set_target_properties(agc_guest_memory_lifetime_fixture PROPERTIES
                OUTPUT_NAME GuestMemoryFixture SUFFIX ".prx" CXX_EXTENSIONS OFF
                BUILD_WITH_INSTALL_RPATH TRUE INSTALL_RPATH "$ORIGIN")
    endif()
    add_test(NAME agc_driver_depth_expand_out_of_place_inline COMMAND agc_driver_depth_expand_out_of_place_tests)
    set_tests_properties(agc_driver_depth_expand_out_of_place_inline PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINED_DRAWS=0" SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    if(WIN32)
        set_tests_properties(agc_driver_depth_expand_out_of_place_inline PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test(NAME agc_driver_split_table_call_driver_gpu_rounds COMMAND agc_driver_split_table_call_driver_tests)
    add_test(NAME agc_driver_split_table_call_driver_cpu_rounds COMMAND agc_driver_split_table_call_driver_tests --cpu-rounds)
    add_test(NAME agc_driver_split_table_call_driver_async COMMAND agc_driver_split_table_call_driver_tests --async)
    set_tests_properties(agc_driver_split_table_call_driver_gpu_rounds agc_driver_split_table_call_driver_cpu_rounds agc_driver_split_table_call_driver_async PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 60 SKIP_RETURN_CODE 77)
    set_tests_properties(agc_driver_split_table_call_driver_gpu_rounds PROPERTIES PASS_REGULAR_EXPRESSION "a batch of [0-9]+ rounds ran [1-9][0-9]*.*split table call driver test passed")
    set_tests_properties(agc_driver_split_table_call_driver_cpu_rounds PROPERTIES FAIL_REGULAR_EXPRESSION "rounds selected on the GPU")
    add_test(NAME agc_driver_split_table_call_driver_wide_table COMMAND agc_driver_split_table_call_driver_tests --wide-table)
    add_test(NAME agc_driver_split_table_call_driver_wide_table_cpu_rounds COMMAND agc_driver_split_table_call_driver_tests --wide-table --cpu-rounds)
    add_test(NAME agc_driver_split_table_call_driver_straight_over COMMAND agc_driver_split_table_call_driver_tests --straight-over)
    add_test(NAME agc_driver_split_table_call_driver_straight_at COMMAND agc_driver_split_table_call_driver_tests --straight-at)
    add_test(NAME agc_driver_split_table_call_driver_misaligned_callee COMMAND agc_driver_split_table_call_driver_tests --misaligned-callee)
    add_test(NAME agc_driver_split_table_call_driver_straight_over_skipped COMMAND agc_driver_split_table_call_driver_tests --straight-over)
    add_test(NAME agc_driver_split_table_call_driver_long_callees COMMAND agc_driver_split_table_call_driver_tests --long-callees)
    add_test(NAME agc_driver_split_table_call_driver_table_sequence COMMAND agc_driver_split_table_call_driver_tests --table-sequence)
    add_test(NAME agc_driver_split_table_call_driver_table_sequence_cpu_rounds COMMAND agc_driver_split_table_call_driver_tests --table-sequence --cpu-rounds)
    add_test(NAME agc_driver_split_table_call_driver_many_targets COMMAND agc_driver_split_table_call_driver_tests --many-targets)
    add_test(NAME agc_driver_split_table_call_driver_written_before_skipped COMMAND agc_driver_split_table_call_driver_tests --written-before)
    add_test(NAME agc_driver_split_table_call_driver_two_sites COMMAND agc_driver_split_table_call_driver_tests --two-sites)
    add_test(NAME agc_driver_split_table_call_driver_two_sites_cpu_rounds COMMAND agc_driver_split_table_call_driver_tests --two-sites --cpu-rounds)
    add_test(NAME agc_driver_split_table_call_driver_two_sites_far COMMAND agc_driver_split_table_call_driver_tests --two-sites-far)
    add_test(NAME agc_driver_split_table_call_driver_two_sites_scc COMMAND agc_driver_split_table_call_driver_tests --two-sites-scc)
    set(splitTableCallDriverModes agc_driver_split_table_call_driver_wide_table agc_driver_split_table_call_driver_wide_table_cpu_rounds agc_driver_split_table_call_driver_straight_over agc_driver_split_table_call_driver_straight_at agc_driver_split_table_call_driver_misaligned_callee agc_driver_split_table_call_driver_straight_over_skipped agc_driver_split_table_call_driver_long_callees agc_driver_split_table_call_driver_table_sequence agc_driver_split_table_call_driver_table_sequence_cpu_rounds agc_driver_split_table_call_driver_many_targets agc_driver_split_table_call_driver_written_before_skipped agc_driver_split_table_call_driver_two_sites agc_driver_split_table_call_driver_two_sites_cpu_rounds agc_driver_split_table_call_driver_two_sites_far agc_driver_split_table_call_driver_two_sites_scc)
    set_tests_properties(${splitTableCallDriverModes} PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1" TIMEOUT 120 SKIP_RETURN_CODE 77)
    set_tests_properties(agc_driver_split_table_call_driver_straight_over_skipped PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DISPATCHES=1" PASS_REGULAR_EXPRESSION "APS5_SKIP_REFUSED_DISPATCHES: skipping the dispatches that use shader 0x[0-9a-f]+: AGC driver: compute shader 0x[0-9a-f]+ calls a target loaded from a table at program counter 0x4c, but its call table holds 65 distinct targets, more than the 64 that are linked")
    set_tests_properties(agc_driver_split_table_call_driver_wide_table agc_driver_split_table_call_driver_wide_table_cpu_rounds agc_driver_split_table_call_driver_straight_at agc_driver_split_table_call_driver_many_targets PROPERTIES PASS_REGULAR_EXPRESSION "split table call driver test passed")
    set_tests_properties(agc_driver_split_table_call_driver_written_before_skipped PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DISPATCHES=1;APS5_GROUP_CAPTURE_ALL_QUEUES=1" PASS_REGULAR_EXPRESSION "split table call driver test passed" FAIL_REGULAR_EXPRESSION "APS5_SKIP_REFUSED_DISPATCHES: skipping")
    set_tests_properties(agc_driver_split_table_call_driver_two_sites_scc PROPERTIES PASS_REGULAR_EXPRESSION "split table call driver test passed" FAIL_REGULAR_EXPRESSION "merged into one")
    set_tests_properties(agc_driver_split_table_call_driver_two_sites_far PROPERTIES PASS_REGULAR_EXPRESSION "driver failure: compute shader 0x[0-9a-f]+: the table callees of the call at program counter 0x00000044 lands out of the 16-bit branch range" FAIL_REGULAR_EXPRESSION "merged into one|continuation branch")
    set_tests_properties(agc_driver_split_table_call_driver_two_sites agc_driver_split_table_call_driver_two_sites_cpu_rounds PROPERTIES PASS_REGULAR_EXPRESSION "2 table call sites merged into one at pc 0x[0-9a-f]+, selecting the site in s[0-9]+.*split table call driver test passed")
    set_tests_properties(agc_driver_split_table_call_driver_wide_table_cpu_rounds agc_driver_split_table_call_driver_table_sequence_cpu_rounds agc_driver_split_table_call_driver_two_sites_cpu_rounds PROPERTIES FAIL_REGULAR_EXPRESSION "rounds selected on the GPU")
    set_tests_properties(agc_driver_split_table_call_driver_table_sequence agc_driver_split_table_call_driver_table_sequence_cpu_rounds PROPERTIES PASS_REGULAR_EXPRESSION "1100 callees, [0-9]+ state slots.*60 callees, [0-9]+ state slots.*split table call driver test passed")
    set_tests_properties(agc_driver_split_table_call_driver_straight_over PROPERTIES PASS_REGULAR_EXPRESSION "driver failure: compute shader 0x[0-9a-f]+: AGC driver: compute shader 0x[0-9a-f]+ calls a target loaded from a table at program counter 0x4c, but its call table holds 65 distinct targets, more than the 64 that are linked, and the call neither splits")
    set_tests_properties(agc_driver_split_table_call_driver_misaligned_callee PROPERTIES PASS_REGULAR_EXPRESSION "driver failure: compute shader 0x[0-9a-f]+: AGC driver: compute shader 0x[0-9a-f]+ splits the call to a target loaded from a table at program counter 0x4c, but its callee address 0x[0-9a-f]+ is not dword aligned")
    set_tests_properties(agc_driver_split_table_call_driver_long_callees PROPERTIES PASS_REGULAR_EXPRESSION "driver failure: compute shader 0x[0-9a-f]+: AGC driver: compute shader 0x[0-9a-f]+ splits the call to a target loaded from a table at program counter 0x4c, but its call table's 68 distinct targets hold more than 67108864 bytes of callee code. at most 67108864 are split")
    set_tests_properties(agc_driver_split_table_call_driver_async PROPERTIES PASS_REGULAR_EXPRESSION "table 1: [1-9][0-9]* dispatches skipped while the part pipelines built.*table 2: [1-9][0-9]* dispatches skipped while the part pipelines built.*table 3: 0 dispatches skipped while the part pipelines built.*split table call driver test passed")
    if(WIN32)
        set_tests_properties(agc_driver_split_table_call_driver_gpu_rounds agc_driver_split_table_call_driver_cpu_rounds agc_driver_split_table_call_driver_async ${splitTableCallDriverModes} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    add_test(NAME agc_driver_lookahead_recompile_refusal_skipped COMMAND agc_driver_lookahead_recompile_refusal_tests)
    set_tests_properties(agc_driver_lookahead_recompile_refusal_skipped PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DISPATCHES=1;APS5_GROUP_CAPTURE_ALL_QUEUES=1" TIMEOUT 60 SKIP_RETURN_CODE 77 PASS_REGULAR_EXPRESSION "lookahead recompile refusal test passed" FAIL_REGULAR_EXPRESSION "APS5_SKIP_REFUSED_DISPATCHES: skipping")
    if(WIN32)
        set_tests_properties(agc_driver_lookahead_recompile_refusal_skipped PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
    add_test(NAME agc_driver_lookahead_recompile_refusal_miss_items COMMAND agc_driver_lookahead_recompile_refusal_tests)
    set_tests_properties(agc_driver_lookahead_recompile_refusal_miss_items PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_PIPELINE_DISPATCH=1;APS5_PIPELINE_DISPATCH_MISSES=1" TIMEOUT 60 SKIP_RETURN_CODE 77 PASS_REGULAR_EXPRESSION "lookahead recompile refusal test passed")
    add_test(NAME agc_driver_lookahead_recompile_refusal_skipped_miss_items COMMAND agc_driver_lookahead_recompile_refusal_tests)
    set_tests_properties(agc_driver_lookahead_recompile_refusal_skipped_miss_items PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DISPATCHES=1;APS5_GROUP_CAPTURE_ALL_QUEUES=1;APS5_PIPELINE_DISPATCH=1;APS5_PIPELINE_DISPATCH_MISSES=1" TIMEOUT 60 SKIP_RETURN_CODE 77 PASS_REGULAR_EXPRESSION "lookahead recompile refusal test passed" FAIL_REGULAR_EXPRESSION "APS5_SKIP_REFUSED_DISPATCHES: skipping")
    add_test(NAME agc_driver_split_table_call_driver_written_before_skipped_items COMMAND agc_driver_split_table_call_driver_tests --written-before)
    set_tests_properties(agc_driver_split_table_call_driver_written_before_skipped_items PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_SKIP_REFUSED_DISPATCHES=1;APS5_GROUP_CAPTURE_ALL_QUEUES=1;APS5_PIPELINE_DISPATCH=1" TIMEOUT 120 SKIP_RETURN_CODE 77 PASS_REGULAR_EXPRESSION "split table call driver test passed" FAIL_REGULAR_EXPRESSION "APS5_SKIP_REFUSED_DISPATCHES: skipping")
    if(WIN32)
        set_tests_properties(agc_driver_lookahead_recompile_refusal_miss_items agc_driver_lookahead_recompile_refusal_skipped_miss_items agc_driver_split_table_call_driver_written_before_skipped_items PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()

    foreach(partialStoreTest agc_driver_depth_plane_partial_store_unimported agc_driver_depth_plane_partial_store_image_copy agc_driver_depth_plane_partial_store_buffer_copy agc_driver_depth_plane_partial_store_upload_image)
        set_tests_properties(${partialStoreTest} PROPERTIES
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_HOST_IMPORT=1" TIMEOUT 30 SKIP_RETURN_CODE 77 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
        if(WIN32)
            set_tests_properties(${partialStoreTest} PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endforeach()
    set_tests_properties(agc_driver_prepared_shaders
        agc_driver_prepared_shaders_indirect agc_driver_prepared_shaders_uncached
        agc_driver_prepared_shaders_debug agc_driver_prepared_shaders_debug_failure
        PROPERTIES RESOURCE_LOCK shader_failure_capture)
    set_property(TEST agc_driver_prepared_shaders APPEND PROPERTY ENVIRONMENT "APS5_NO_MASKED_RESULT_MEMO=1")
endif()

option(AGC_BUILD_VISUAL_TEST "Enable the standalone AGC SPIR-V visual test" OFF)

if(AGC_BUILD_VISUAL_TEST)
    ensure_agc_glslang()

    set(visualShaders)

    foreach(stage IN ITEMS vert frag)
        set(shaderOutput "${ANYPS5_TEST_OUTPUT_DIRECTORY}/Triangle.${stage}.spv")

        add_custom_command(
                OUTPUT "${shaderOutput}"
                COMMAND ${CMAKE_COMMAND} -E make_directory "${ANYPS5_TEST_OUTPUT_DIRECTORY}"
                COMMAND "$<TARGET_FILE:glslang-standalone>"
                -V
                --target-env vulkan1.1
                -o "${shaderOutput}"
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/Triangle.${stage}"
                DEPENDS
                glslang-standalone
                "${CMAKE_CURRENT_SOURCE_DIR}/tests/shaders/Triangle.${stage}"
                VERBATIM
        )

        list(APPEND visualShaders "${shaderOutput}")
    endforeach()

    add_test_executable(agc_driver_visual_test EXCLUDE_FROM_ALL
            tests/Visual.cpp
            ${agcDriverSources}
            ${visualShaders}
    )

    target_include_directories(agc_driver_visual_test PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${agcTextureDetileGeneratedRoot}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler/IntermediateRepresentation/include
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler/ControlFlow/include
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler/RdnaDecoder/include
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_OPENXR_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
    )

    target_link_libraries(agc_driver_visual_test PRIVATE
            shader_recompiler_agc_driver
            decoder_png
            SDL2-static
            libc
            libkernel
            jpeg_turbo
            mbedcrypto
    )
    add_dependencies(agc_driver_visual_test agc_trace_revision)

    set_target_properties(agc_driver_visual_test PROPERTIES CXX_EXTENSIONS OFF)
    configure_windows_unwind(agc_driver_visual_test)

    if(WIN32)
        set(visualRuntimeFiles "$<TARGET_FILE:libc>" "$<TARGET_FILE:libkernel>")

        if(MINGW)
            get_filename_component(visualCompilerDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)

            foreach(runtimeName IN ITEMS
                    libgcc_s_seh-1.dll
                    libstdc++-6.dll
                    libwinpthread-1.dll
            )
                set(runtimePath "${visualCompilerDirectory}/${runtimeName}")

                if(NOT EXISTS "${runtimePath}")
                    message(FATAL_ERROR "Cannot locate MinGW runtime: ${runtimeName}")
                endif()

                list(APPEND visualRuntimeFiles "${runtimePath}")
            endforeach()
        endif()

        add_custom_target(agc_driver_visual_runtime
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                ${visualRuntimeFiles}
                "$<TARGET_FILE_DIR:agc_driver_visual_test>"
                DEPENDS libc libkernel
                COMMAND_EXPAND_LISTS
                VERBATIM
        )

        add_dependencies(agc_driver_visual_test agc_driver_visual_runtime)
    endif()
endif()

include(PostCompile.cmake)
# Replays shader_*.req files the driver writes when a compute dispatch cannot be recompiled.
add_executable(agc_shader_replay EXCLUDE_FROM_ALL
        tools/ShaderReplay.cpp
)
target_include_directories(agc_shader_replay PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_shader_replay PRIVATE shader_recompiler_agc_driver libc)
if(ANYPS5_ENABLE_SPIRV_TOOLS)
    target_link_libraries(agc_shader_replay PRIVATE SPIRV-Tools-static)
endif()
set_target_properties(agc_shader_replay PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_shader_replay)

add_executable(agc_frame_replay EXCLUDE_FROM_ALL
        tools/FrameReplay.cpp
        tools/PassRecorder.cpp
        tools/PassStream.cpp
        tools/WordCloseness.cpp
        Execution/src/FrameCapture.cpp
)
target_include_directories(agc_frame_replay PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_frame_replay PRIVATE libSceAgcDriver libkernel libc libzstd_static)
if(WIN32)
    target_link_options(agc_frame_replay PRIVATE LINKER:--image-base=0x500000000000)
elseif(APPLE)
    target_link_options(agc_frame_replay PRIVATE LINKER:-no_pie LINKER:-image_base,0x500000000000)
endif()
set_target_properties(agc_frame_replay PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_frame_replay)

add_executable(agc_pm4_replay EXCLUDE_FROM_ALL
        tools/Pm4Replay.cpp
        tools/Pm4Analysis.cpp
)
target_include_directories(agc_pm4_replay PRIVATE ${LIBS_INCLUDE_DIR})
target_link_libraries(agc_pm4_replay PRIVATE libSceAgcDriver libc)
set_target_properties(agc_pm4_replay PROPERTIES CXX_EXTENSIONS OFF)
if(MINGW)
    target_link_options(agc_pm4_replay PRIVATE -municode)
endif()
configure_windows_unwind(agc_pm4_replay)

if(MINGW)
    get_filename_component(replayCompilerDirectory "${CMAKE_CXX_COMPILER}" DIRECTORY)
    foreach(replayTool IN ITEMS agc_shader_replay agc_pm4_replay)
        add_custom_command(TARGET ${replayTool} POST_BUILD
                COMMAND "${CMAKE_COMMAND}" -E copy_if_different
                "${replayCompilerDirectory}/libgcc_s_seh-1.dll"
                "${replayCompilerDirectory}/libstdc++-6.dll"
                "${replayCompilerDirectory}/libwinpthread-1.dll"
                "$<TARGET_FILE_DIR:${replayTool}>"
                VERBATIM
        )
    endforeach()
endif()

add_executable(agc_pipeline_journal_replay EXCLUDE_FROM_ALL tools/PipelineJournalReplay.cpp)
target_include_directories(agc_pipeline_journal_replay PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_pipeline_journal_replay PRIVATE libSceAgcDriver libc)
set_target_properties(agc_pipeline_journal_replay PROPERTIES CXX_EXTENSIONS OFF)
if(MINGW)
    target_link_options(agc_pipeline_journal_replay PRIVATE -municode)
endif()
configure_windows_unwind(agc_pipeline_journal_replay)

if(BUILD_TESTING AND Python3_Interpreter_FOUND)
    add_test_executable(agc_pipeline_journal_replay_fixture tests/PipelineJournalReplayFixture.cpp)
    target_include_directories(agc_pipeline_journal_replay_fixture PRIVATE
            ${LIBS_INCLUDE_DIR}
            ${CMAKE_SOURCE_DIR}/core/shader/recompiler
            ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR})
    target_link_libraries(agc_pipeline_journal_replay_fixture PRIVATE libSceAgcDriver libc)
    configure_windows_unwind(agc_pipeline_journal_replay_fixture)
    add_dependencies(agc_pipeline_journal_replay_fixture agc_pipeline_journal_replay)

    set(journalReplayTestScript ${CMAKE_CURRENT_SOURCE_DIR}/tests/PipelineJournalReplayCli.py)
    add_test(NAME agc_pipeline_journal_replay_existing_root
            COMMAND "${Python3_EXECUTABLE}" "${journalReplayTestScript}" existing-root --
                    $<TARGET_FILE:agc_pipeline_journal_replay_fixture> $<TARGET_FILE:agc_pipeline_journal_replay>)
    add_test(NAME agc_pipeline_journal_replay_cache_lifecycle
            COMMAND "${Python3_EXECUTABLE}" "${journalReplayTestScript}" cache-lifecycle --
                    $<TARGET_FILE:agc_pipeline_journal_replay_fixture> $<TARGET_FILE:agc_pipeline_journal_replay>)
    set_tests_properties(agc_pipeline_journal_replay_existing_root PROPERTIES TIMEOUT 30)
    set_tests_properties(agc_pipeline_journal_replay_cache_lifecycle PROPERTIES TIMEOUT 120 SKIP_RETURN_CODE 77)
    if(WIN32)
        set_tests_properties(agc_pipeline_journal_replay_existing_root agc_pipeline_journal_replay_cache_lifecycle
                PROPERTIES ENVIRONMENT_MODIFICATION
                "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>;PATH=path_list_prepend:$<TARGET_FILE_DIR:agc_pipeline_journal_replay_fixture>")
    endif()
endif()

add_executable(agc_compute_pipeline_replay EXCLUDE_FROM_ALL tools/ComputePipelineReplay.cpp)
target_include_directories(agc_compute_pipeline_replay PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_compute_pipeline_replay PRIVATE libSceAgcDriver libc)
set_target_properties(agc_compute_pipeline_replay PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_compute_pipeline_replay)

add_executable(agc_pipeline_warm EXCLUDE_FROM_ALL tools/PipelineWarm.cpp)
target_include_directories(agc_pipeline_warm PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_pipeline_warm PRIVATE libSceAgcDriver libc)
set_target_properties(agc_pipeline_warm PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_pipeline_warm)
if(WIN32)
    target_compile_definitions(agc_pipeline_warm PRIVATE _WIN32_WINNT=0x0602)
endif()

add_executable(agc_pipeline_inputs_check EXCLUDE_FROM_ALL
    tools/PipelineInputsTool.cpp tools/PipelineInputsCheck.cpp Graphics/src/PipelineInputs.cpp)
target_include_directories(agc_pipeline_inputs_check PRIVATE
    ${LIBS_INCLUDE_DIR}
    $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
    ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_pipeline_inputs_check PRIVATE libSceAgcDriver libc libzstd_static mbedcrypto)
set_target_properties(agc_pipeline_inputs_check PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_pipeline_inputs_check)
if(MINGW)
    target_link_options(agc_pipeline_inputs_check PRIVATE -municode)
endif()

add_executable(agc_journal_compute_bench EXCLUDE_FROM_ALL tools/JournalComputeBench.cpp)
target_include_directories(agc_journal_compute_bench PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_journal_compute_bench PRIVATE libSceAgcDriver libc $<$<PLATFORM_ID:Windows>:psapi>)
set_target_properties(agc_journal_compute_bench PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_journal_compute_bench)

add_executable(agc_shader_precompile EXCLUDE_FROM_ALL tools/ShaderPrecompile.cpp)
target_include_directories(agc_shader_precompile PRIVATE
        ${LIBS_INCLUDE_DIR}
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_shader_precompile PRIVATE libSceAgcDriver libc)
set_target_properties(agc_shader_precompile PROPERTIES CXX_EXTENSIONS OFF)
if(MINGW)
    target_link_options(agc_shader_precompile PRIVATE -municode)
    add_custom_command(TARGET agc_shader_precompile POST_BUILD
            COMMAND "${CMAKE_COMMAND}" -E copy_if_different
            "${replayCompilerDirectory}/libgcc_s_seh-1.dll"
            "${replayCompilerDirectory}/libstdc++-6.dll"
            "${replayCompilerDirectory}/libwinpthread-1.dll"
            "$<TARGET_FILE_DIR:agc_shader_precompile>"
            VERBATIM
    )
endif()
configure_windows_unwind(agc_shader_precompile)

add_library(agc_oracle_support STATIC tools/OracleCodeObject.cpp tools/OracleDispatch.cpp)
target_include_directories(agc_oracle_support PUBLIC
        ${LIBS_INCLUDE_DIR}
        $<TARGET_PROPERTY:shader_recompiler_agc_driver,INTERFACE_INCLUDE_DIRECTORIES>
        ${CMAKE_SOURCE_DIR}/core/shader/recompiler
        ${ANYPS5_VULKAN_HEADERS_INCLUDE_DIR}
        ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
)
target_link_libraries(agc_oracle_support PUBLIC libSceAgcDriver libc)
set_target_properties(agc_oracle_support PROPERTIES CXX_EXTENSIONS OFF)

add_executable(agc_oracle_runner EXCLUDE_FROM_ALL tools/OracleRunner.cpp)
target_link_libraries(agc_oracle_runner PRIVATE agc_oracle_support)
set_target_properties(agc_oracle_runner PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_oracle_runner)

if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS)
    add_test(NAME agc_compute_pipeline_inspection COMMAND ${CMAKE_COMMAND}
            -DREPLAY=$<TARGET_FILE:agc_compute_pipeline_replay>
            -DVULKAN_PROBE=$<TARGET_FILE:agc_compute_pipeline_replay_tests>
            -DOUTPUT_ROOT=${CMAKE_CURRENT_BINARY_DIR}/capture-tests
            -P ${CMAKE_CURRENT_SOURCE_DIR}/tests/ComputePipelineInspectRun.cmake)
    set_tests_properties(agc_compute_pipeline_inspection PROPERTIES TIMEOUT 60 SKIP_REGULAR_EXPRESSION "compute pipeline inspection: skipped")
    if(WIN32)
        set_tests_properties(agc_compute_pipeline_replay agc_compute_pipeline_capture_run agc_compute_pipeline_inspection PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    add_test(NAME agc_driver_fill_completion_labels_cpu_overlap COMMAND agc_driver_fill_completion_labels_tests --cpu-overlap)
    add_test(NAME agc_driver_fill_completion_labels_cpu_disjoint COMMAND agc_driver_fill_completion_labels_tests --cpu-disjoint)
    add_test(NAME agc_driver_fill_completion_labels_submitted COMMAND agc_driver_fill_completion_labels_tests --submitted)
    add_test(NAME agc_driver_fill_completion_labels_inline COMMAND agc_driver_fill_completion_labels_tests)
    add_test(NAME agc_driver_fill_completion_labels_chain COMMAND agc_driver_fill_completion_labels_tests)
    add_test(NAME agc_driver_fill_completion_labels_late COMMAND agc_driver_fill_completion_labels_tests)
    set(agcFillCompletionLabelTests agc_driver_fill_completion_labels agc_driver_fill_completion_labels_cpu_overlap agc_driver_fill_completion_labels_cpu_disjoint agc_driver_fill_completion_labels_submitted agc_driver_fill_completion_labels_inline agc_driver_fill_completion_labels_chain agc_driver_fill_completion_labels_late)
    set_tests_properties(${agcFillCompletionLabelTests} PROPERTIES
        ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1;APS5_NO_OPPORTUNISTIC_REAP=1" SKIP_RETURN_CODE 77 TIMEOUT 30 WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}")
    set_property(TEST agc_driver_fill_completion_labels_inline APPEND PROPERTY ENVIRONMENT "APS5_LABEL_RUNS_INLINE=1")
    set_property(TEST agc_driver_fill_completion_labels_chain APPEND PROPERTY ENVIRONMENT "APS5_FILL_CHAIN=1")
    set_property(TEST agc_driver_fill_completion_labels_late APPEND PROPERTY ENVIRONMENT "APS5_LABEL_TRUST_LATE=1")
    set_tests_properties(agc_driver_cpu_label_publish PROPERTIES TIMEOUT 30)
    if(WIN32)
        set_tests_properties(agc_driver_fill_completion_labels_cpu_overlap agc_driver_fill_completion_labels_cpu_disjoint agc_driver_fill_completion_labels_submitted agc_driver_fill_completion_labels_inline agc_driver_fill_completion_labels_chain agc_driver_fill_completion_labels_late PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

if(BUILD_TESTING)
    get_directory_property(agcRegisteredTests TESTS)
    list(FILTER agcRegisteredTests EXCLUDE REGEX "^(agc_pipeline_journal(_long_paths|_extended_paths|_private_graphics|_deleted_file)?|agc_driver_pipeline_journal(_undecodable_module|_bindless_switch)?|agc_pipeline_store_replay_growth|agc_pipeline_journal_replay_priority|agc_pipeline_library_deferred_relink_after_clear)$")
    set_property(TEST ${agcRegisteredTests} APPEND PROPERTY ENVIRONMENT "APS5_NO_PIPELINE_JOURNAL=1")
    get_directory_property(agcStartupProbeTests TESTS)
    set(agcExcludedStartupProbeTests)
    foreach(agcTest IN LISTS agcStartupProbeTests)
        if(agcTest MATCHES "^(agc_driver_float16_conversion_probe(_spirv)?|agc_driver_float16_fma_probe(_spirv)?|agc_driver_float16_nan_probe(_spirv)?|agc_driver_gcn_device_startup_probes|agc_driver_lane_operations(_startup)?|agc_startup_probe_cache)$")
            list(APPEND agcExcludedStartupProbeTests "${agcTest}")
        endif()
    endforeach()
    list(REMOVE_ITEM agcStartupProbeTests ${agcExcludedStartupProbeTests})
    set_property(TEST ${agcStartupProbeTests} APPEND PROPERTY ENVIRONMENT "APS5_STARTUP_PROBE_CACHE=${CMAKE_CURRENT_BINARY_DIR}/startup-probe-cache")
    if(agcExcludedStartupProbeTests)
        set_property(TEST ${agcExcludedStartupProbeTests} APPEND PROPERTY ENVIRONMENT "APS5_STARTUP_PROBE_CACHE=")
    endif()
endif()

add_test_executable(agc_run_report_shader_failure_tests EXCLUDE_FROM_ALL tests/RunReportShaderFailure.cpp)
target_link_libraries(agc_run_report_shader_failure_tests PRIVATE shader_recompiler_agc_driver libc)
target_include_directories(agc_run_report_shader_failure_tests PRIVATE ${LIBS_INCLUDE_DIR} ${CMAKE_SOURCE_DIR}/3rdparty/Vulkan-Headers/include)
set_target_properties(agc_run_report_shader_failure_tests PROPERTIES CXX_EXTENSIONS OFF)
configure_windows_unwind(agc_run_report_shader_failure_tests)
if(BUILD_TESTING)
    set_target_properties(agc_run_report_shader_failure_tests PROPERTIES EXCLUDE_FROM_ALL OFF)
    add_test(NAME agc_run_report_shader_failure COMMAND agc_run_report_shader_failure_tests)
    set_tests_properties(agc_run_report_shader_failure PROPERTIES ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1")
    if(WIN32)
        set_tests_properties(agc_run_report_shader_failure PROPERTIES ENVIRONMENT_MODIFICATION
            "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
    endif()
endif()

target_sources(agc_driver_scattered_runs_tests PRIVATE $<TARGET_OBJECTS:agc_allocation_failure_test_objects>)
