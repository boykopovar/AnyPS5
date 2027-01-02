include("${CMAKE_CURRENT_LIST_DIR}/SpirvOptimizer.cmake")

function(add_shader_recompiler target runtimeTarget)
    cmake_parse_arguments(PARSE_ARGV 2 shaderCache "" "" "GUARD_SOURCES")
    if(NOT TARGET "${runtimeTarget}")
        message(FATAL_ERROR "Shader recompiler requires an existing runtime target: ${runtimeTarget}")
    endif()

    add_spirv_tools()

    if(NOT TARGET glslang)
        set(BUILD_SHARED_LIBS OFF)
        set(BUILD_EXTERNAL OFF)
        set(GLSLANG_TESTS OFF)
        set(GLSLANG_ENABLE_INSTALL OFF)
        set(ENABLE_GLSLANG_BINARIES OFF)
        set(ENABLE_SPIRV ON)
        set(ENABLE_SPVREMAPPER OFF)
        set(ENABLE_HLSL OFF)
        set(ENABLE_OPT OFF)
        set(ALLOW_EXTERNAL_SPIRV_TOOLS OFF)

        add_subdirectory(
                "${PROJECT_SOURCE_DIR}/3rdparty/glslang"
                "${CMAKE_BINARY_DIR}/3rdparty/glslang"
                EXCLUDE_FROM_ALL
        )
    endif()

    add_library(${target} STATIC EXCLUDE_FROM_ALL
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Recompiler.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/StencilReplay.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderDiskCache.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderCachePack.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/HostMemory.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/RectListShaders.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/BarycentricGeometryShader.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/StereoGeometryShader.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/TessellationCaptureShader.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaOpcode.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaProgram.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaInstructionDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/GcnInstructionDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaScalarOpDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaVectorOpDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaMemoryOpDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaImageOpDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaExportOpDecoder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/src/RdnaDescriptorFormat.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/src/ControlFlowGraph.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/src/GraphBuilder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/src/Structurizer.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/src/RequestSerializer.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrType.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/GuestRegister.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrOpcode.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrValue.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBlock.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrProgram.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderInternal.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderCore.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderConstants.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderRegisters.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderControlFlow.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderExtendedRegisters.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderConversions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderArithmetic.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrBuilder/IrBuilderLogic.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/EmbeddedVertexFetch.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/InstructionTranslator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/ShaderInputInfoBuilder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/TranslationContext/OperandAccess.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/TranslationContext/SubwordPacking.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/TranslationContext/ExecMask.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/ScalarInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/RoundingMode.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/VectorInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/FloatInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/Float64Instructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/IntegerInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/CompareInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/ControlFlowInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/ConvertInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/MemoryResourceHelpers.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/ScalarBufferInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/BufferInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/FlatInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/ImageInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/SharedMemoryInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/MemoryInstructions/MemoryInstructionDispatch.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/AttributeInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/DispatchInstructions.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SsaBuilder/SsaBuilder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SsaBuilder/SsaVariable.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SsaBuilder/SsaDefTable.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SsaBuilder/SsaPass.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SsaBuilder/SsaInstructionVisitor.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SsaBuilder/SsaRegisterStateCleanup.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/ConstantFolder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/DeadCodeEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/UnobservedPhiEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/GotoPhiRefiner.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/HostInterpolationChecker.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/ReadLaneEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/MaskedSelectEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/TessellationLowering.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/QuadHelperProof.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/ImageOverwriteProof.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/ResourceTracker.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/ResourceMaterializer.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/BindingAllocator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/RequestMemoryView.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/DescriptorBindingBuilder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/ShaderInfoCollector.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/DenormalFlushEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/VectorWindowIndexNarrower.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/NanPayloadEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/NanFlagPruner.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/VectorWindowStoreEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/RedundantValueEliminator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtAddressArithmetic.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtDescriptorEvaluation.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtDiagnostics.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtEvaluator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtFlatSlotClasses.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtInstructionPredicates.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtPlanBuilder.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtRuntimeValidator.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtTape.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/src/SrtWalker/SrtWalker.cpp

            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvModule.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvAnalysis.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvAlu/SpirvAluEmitterMath.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvAlu/SpirvAluEmitterFloat64.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvAlu/SpirvAluEmitterReciprocal.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvAlu/SpirvAluEmitterTranscendental.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvAlu/SpirvAluEmitterRegisters.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvFlowEmitter.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvImageEmitter.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvOutline.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvModuleEmitter.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvBdaLookup.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvBdaFault.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvBdaRead.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvEmitter.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvBufferFormat.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvRuntimeBuffer.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvSpecialization.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvSpannedUniformity.cpp

            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvBufferAccess.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvScratchPool.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvConstants.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvDescriptors.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvFormatConvert.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvInputOutput.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvModuleSetup.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvSubgroup.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvTypes.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvEmitterHelpers.cpp
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvMemory/SpirvMemoryInstructions.cpp

            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/DummyShaders.cpp
    )

    set_source_files_properties(
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/src/VectorInstructions.cpp
            TARGET_DIRECTORY ${target}
            PROPERTIES COMPILE_OPTIONS
            "$<$<AND:$<CXX_COMPILER_ID:GNU>,$<VERSION_GREATER_EQUAL:$<CXX_COMPILER_VERSION>,14>,$<VERSION_LESS:$<CXX_COMPILER_VERSION>,15>>:-fno-tree-pre>"
    )

    target_include_directories(${target} PUBLIC
            ${PROJECT_SOURCE_DIR}/core/libs
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/include
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/include
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/include
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Optimization/include
            ${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/include
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR}
            ${ANYPS5_GLSLANG_INCLUDE_DIRS}
    )

    target_compile_features(${target} PUBLIC cxx_std_20)
    if(WIN32)
        target_compile_options(${target} PRIVATE "SHELL:-include \"${PROJECT_SOURCE_DIR}/core/libs/prx/libc/include/HostStandardStreams.hpp\"")
    endif()

    add_spirv_optimizer(${target})

    set(shaderCacheGeneratedDir "${CMAKE_CURRENT_BINARY_DIR}/${target}_generated")
    set(shaderCacheVersionSource "${shaderCacheGeneratedDir}/ShaderCacheVersion.cpp")
    file(GLOB_RECURSE shaderCacheRecompilerSources CONFIGURE_DEPENDS
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/*.hpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/*.h"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/*.cmake"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/CMakeLists.txt"
    )
    include("${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/RequestFields.cmake")
    add_request_fields(${target} "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ControlFlow/src/RequestFields")
    get_target_property(shaderCacheCompiledSources ${target} SOURCES)
    list(REMOVE_ITEM shaderCacheCompiledSources "${CMAKE_CURRENT_BINARY_DIR}/${target}_generated/RequestFieldTable.cpp")
    list(APPEND shaderCacheRecompilerSources ${shaderCacheCompiledSources})
    list(REMOVE_DUPLICATES shaderCacheRecompilerSources)
    set(shaderCacheKeySources
            "${PROJECT_SOURCE_DIR}/core/libs/prx/libc/include/HostThread.hpp"
            "${PROJECT_SOURCE_DIR}/core/libs/prx/libc/include/HostThreadLocal.hpp"
            "${PROJECT_SOURCE_DIR}/core/libs/prx/libc/include/RemoveTree.hpp"
            "${PROJECT_SOURCE_DIR}/core/libs/prx/libc/include/HostThreadSlot.hpp"
            "${PROJECT_SOURCE_DIR}/core/libs/prx/libc/include/general/AtomicSharedPtr.hpp")
    foreach(source IN LISTS shaderCacheKeySources)
        if(NOT EXISTS "${source}")
            message(FATAL_ERROR "Shader disk cache key source does not exist: ${source}")
        endif()
        list(APPEND shaderCacheRecompilerSources "${source}")
    endforeach()
    set(shaderCacheGuardSources)
    foreach(source IN LISTS shaderCache_GUARD_SOURCES)
        get_filename_component(source "${source}" ABSOLUTE BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
        list(APPEND shaderCacheGuardSources "${source}")
    endforeach()
    list(REMOVE_ITEM shaderCacheGuardSources ${shaderCacheRecompilerSources})

    shader_cache_final_step_sources(shaderCacheFinalStepSources)

    find_package(Git QUIET)
    set(shaderCacheSubmoduleStamps)
    set(shaderCacheSubmodules)
    set(shaderCacheFinalStepSubmodules)
    if(NOT ANYPS5_USE_SYSTEM_DEPS)
        set(shaderCacheSubmodules "${ANYPS5_SPIRV_HEADERS_SOURCE_DIR}" "${ANYPS5_GLSLANG_SOURCE_DIR}")
        set(shaderCacheFinalStepSubmodules "${ANYPS5_SPIRV_HEADERS_SOURCE_DIR}")
        list(APPEND shaderCacheSubmodules "${PROJECT_SOURCE_DIR}/3rdparty/SPIRV-Tools")
        if(ANYPS5_ENABLE_SPIRV_TOOLS)
            list(APPEND shaderCacheFinalStepSubmodules "${PROJECT_SOURCE_DIR}/3rdparty/SPIRV-Tools")
        endif()
        foreach(submodule IN LISTS shaderCacheSubmodules)
            list(APPEND shaderCacheSubmoduleStamps "${submodule}/CMakeLists.txt")
            if(NOT GIT_FOUND)
                continue()
            endif()
            foreach(ref IN ITEMS HEAD refs/heads)
                execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${submodule}" rev-parse --path-format=absolute --git-path ${ref}
                        OUTPUT_VARIABLE stamp OUTPUT_STRIP_TRAILING_WHITESPACE RESULT_VARIABLE status ERROR_QUIET)
                if(status EQUAL 0 AND EXISTS "${stamp}" AND NOT IS_DIRECTORY "${stamp}")
                    list(APPEND shaderCacheSubmoduleStamps "${stamp}")
                endif()
            endforeach()
        endforeach()
    endif()

    get_target_property(shaderCacheTargetIncludeDirectories ${target} INCLUDE_DIRECTORIES)
    set(shaderCacheIncludeDirectories)
    foreach(directory IN LISTS shaderCacheTargetIncludeDirectories)
        cmake_path(IS_PREFIX PROJECT_SOURCE_DIR "${directory}" NORMALIZE shaderCacheInSource)
        cmake_path(IS_PREFIX PROJECT_BINARY_DIR "${directory}" NORMALIZE shaderCacheInBinary)
        if(shaderCacheInSource OR shaderCacheInBinary)
            list(APPEND shaderCacheIncludeDirectories "${directory}")
        endif()
    endforeach()
    string(TOUPPER "${CMAKE_BUILD_TYPE}" shaderCacheBuildType)
    set(shaderCacheExtra "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION} ${CMAKE_BUILD_TYPE} spirv-tools=${ANYPS5_ENABLE_SPIRV_TOOLS} ${CMAKE_SYSTEM_PROCESSOR} flags=${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_${shaderCacheBuildType}}")
    if(ANYPS5_MARCH)
        string(APPEND shaderCacheExtra " march=${ANYPS5_MARCH}")
    endif()
    if(ANYPS5_USE_SYSTEM_DEPS)
        string(APPEND shaderCacheExtra " system-deps=${ANYPS5_SYSTEM_DEPS_STAMP}")
    endif()
    get_property(shaderCacheMultiConfig GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    if(shaderCacheMultiConfig)
        set(shaderCacheVersionSource "${shaderCacheGeneratedDir}/$<CONFIG>/ShaderCacheVersion.cpp")
        set(shaderCacheConfigFlagsHash)
        foreach(configuration IN LISTS CMAKE_CONFIGURATION_TYPES)
            string(TOUPPER "${configuration}" configUpper)
            string(SHA256 configFlagsHash "${CMAKE_CXX_FLAGS_${configUpper}}")
            string(APPEND shaderCacheConfigFlagsHash "$<$<CONFIG:${configuration}>:${configFlagsHash}>")
        endforeach()
        string(APPEND shaderCacheExtra " config=$<CONFIG> config-flags-sha256=${shaderCacheConfigFlagsHash}")
    endif()
    set(shaderCacheReviewedNames
            BdaAbi::AssignWrittenBlocks
            BdaAbi::DecodeWrittenBlock
            BdaAbi::OtherFaults
            BdaAbi::RangesOrdered
            BdaAbi::WrittenBufferBytes
            BdaAbi::WrittenPageCount
            BuildBarycentricGeometryShader
            TryBuildBarycentricGeometryShader
            BuildStereoGeometryShader
            StereoGeometryRoute
            SharedStereoGeometryShader
            SharedStereoGeometryShaderCount
            BuildBarycentricTessellationShaders
            BuildPreparedShaderKey
            BuildRectListShaders
            BuildTessellationCaptureGeometryShader
            CaptureResources
            DebugProbeActive
            DecodeRdnaInstruction
            DepthBitsTextureWidth
            ExactF32Arithmetic
            HashBytes
            ImageOverwriteCovers
            LayoutBarycentricEmulation
            MeshBarycentricLayoutOf
            NanSpeculation
            NanSpeculationFallbacks
            NanSpeculationRetryScope
            NoteNanSpeculationFallback
            RestoreNanSpeculation
            InjectNanSpeculationFailures
            InjectSpecializedModuleFault
            NanSpeculationRetry
            NanSpeculationStageCount
            NanSpeculationStats
            NativeCachePath_nid_no_patch
            ImageTableAbi::OwnExtentCode
            ImageTableAbi::PoisonCode
            ImageTableAbi::PoisonReasonName
            ImageTableAbi::TableHeader
            FindVertexLayerOutput
            FmaskLayoutOf
            IsFmaskTextureFormat
            PipelineSpecialization::IsAtomicLockTable
            PipelineSpecialization::IsPipelineAddress
            PipelineSpecialization::IsSampleCounter
            PipelineSpecialization::IsWorkgroupOffset
            PipelineSpecialization::RuntimeGraphicsFields
            PipelineSpecialization::RuntimeGraphicsFieldsValue
            PipelineSpecialization::WorkgroupOffsetBase
            PipelineSpecialization::WorkgroupOffsetWords
            PixelInput
            BorderKeepingSamplerWord
            PointFilteredSamplerWord
            SamplerUsesBorderColorTable
            PixelInputBit
            RayTracingStrict
            RayTracingMiss
            ReadWholeFile
            RelocateVertexOutputs
            RetargetTableCallPointer
            SamplerMaxLod
            SamplerMinLod
            SetDiagnosticSink
            Recompile
            RecompileCacheKey::ContextHash
            RecompileCacheKey::SealFeatureDigest
            RecompileResult
            MetadataBytes
            PrepareShader
            GetPreparedCode
            PreparedShaderInvocation::TryCreate
            MatchesPreparedShader
            GetPreparedArtifact
            MaterializeShader
            RegistrationResult
            ResolveSource
            RethrowWithText
            ResourceMaterializer::EvaluateNanoseconds
            ResourceMaterializer::FindBindlessInterface
            ResourceMaterializer::MaterializeNanoseconds
            ReleaseUndrawnResourcePlan
            ResourceMaterializer::SpecializationNanoseconds
            RuntimeAbi::RequireVersion
            GcnGuestShaders
            SetGcnGuestShaders
            ExchangeThreadGcnGuestShadersOverride
            GcnImageArrayDepth
            GcnImageTilingIndex
            GcnImagePitch
            GcnImagePow2Pad
            GcnImageWords
            RuntimeAbi::HeapCapacity
            RuntimeAbi::UintStorageImageBinding
            SampledTextureNumericClass
            IsConvertedSignedTextureFormat
            IsConvertedScaledTextureFormat
            SetDebugProbeActive
            SrtEvaluatingBranch
            ShaderCacheDirectory
            ShaderDiskCache::Shutdown
            ShaderStage
            SpecializationConstantName
            HashSpirvWords
            ShaderDiskCache::DecodeResult
            ShaderDiskCache::Enabled
            ShaderDiskCache::EncodeResult
            ShaderDiskCache::EntryDirectory
            ShaderDiskCache::MappedBytes
            ShaderDiskCache::PipelineJournalName
            ShaderDiskCache::PipelineCacheFileName
            ShaderDiskCache::ReadScope
            ShaderDiskCache::ReleaseRead
            ShaderDiskCache::SeedMarker
            ShaderDiskCache::SourceVersion
            ShaderDiskCache::BuildVersion
            ShaderDiskCache::SwitchKey
            RecompileCacheKey::Build
            PipelineSpecialization::RuntimeDescriptorFields
            ShaderDiskCache::ValidateCachedSpirv
            SrgbDecodeBit
            SrgbUnormFormat
            FindUserDataTail
            LinkUserDataTail
            ThreadOwned
            ProgramRole
            UnresolvableSwappcTarget
            ValidateAndOptimizeSpirv
            FindUserDataCalls
            UserDataCalleeLength
            LinkUserDataCalls
            FindTableCalls
            LinkCalls
            SplitTableCall
            BuildSplitTableCallPrograms
            ContinueTableCall
            MergeTableCalls
            TableCallSitesMergeable
            BuildTableCallContinuation
            PrepareTableCallContinuation
            BuildTableCallContinuationCallee
            SplitStateAbi::TotalSlots
            SplitStateAbi::TargetSlot
            SplitStateAbi::SlotCount
            LoadStamp
            StoreStamp
            WriteFileAtomically
    )
    set(shaderCacheManifest)
    foreach(section IN ITEMS sources final guard submodules finalsubmodules includes reviewed)
        if(section STREQUAL "sources")
            set(entries ${shaderCacheRecompilerSources})
        elseif(section STREQUAL "final")
            set(entries ${shaderCacheFinalStepSources})
        elseif(section STREQUAL "finalsubmodules")
            set(entries ${shaderCacheFinalStepSubmodules})
        elseif(section STREQUAL "guard")
            set(entries ${shaderCacheGuardSources})
        elseif(section STREQUAL "submodules")
            set(entries ${shaderCacheSubmodules})
        elseif(section STREQUAL "includes")
            set(entries ${shaderCacheIncludeDirectories})
        else()
            set(entries ${shaderCacheReviewedNames})
        endif()
        foreach(entry IN LISTS entries)
            string(APPEND shaderCacheManifest "${section} ${entry}\n")
        endforeach()
    endforeach()
    set(shaderCacheListFile "${shaderCacheGeneratedDir}/sources.txt")
    file(CONFIGURE OUTPUT "${shaderCacheListFile}" CONTENT "${shaderCacheManifest}" @ONLY)
    add_custom_command(
            OUTPUT "${shaderCacheVersionSource}"
            COMMAND ${CMAKE_COMMAND}
            -DSHADER_CACHE_STEP=version
            "-DROOT=${PROJECT_SOURCE_DIR}"
            "-DLIST_FILE=${shaderCacheListFile}"
            "-DRECOMPILER_DIR=${CMAKE_CURRENT_FUNCTION_LIST_DIR}"
            "-DGIT=${GIT_EXECUTABLE}"
            "-DEXTRA=${shaderCacheExtra}"
            "-DOUTPUT=${shaderCacheVersionSource}"
            -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderCacheVersion.cmake"
            DEPENDS ${shaderCacheRecompilerSources} ${shaderCacheSubmoduleStamps} "${shaderCacheListFile}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderCacheVersion.cmake"
            COMMENT "Hashing the shader recompiler sources for the shader disk cache"
            VERBATIM
    )
    target_sources(${target} PRIVATE "${shaderCacheVersionSource}")
    if(shaderCacheGuardSources)
        set(shaderCacheGuardStamp "${shaderCacheGeneratedDir}/guard.stamp")
        add_custom_command(
                OUTPUT "${shaderCacheGuardStamp}"
                COMMAND ${CMAKE_COMMAND}
                -DSHADER_CACHE_STEP=guard
                "-DROOT=${PROJECT_SOURCE_DIR}"
                "-DLIST_FILE=${shaderCacheListFile}"
                "-DOUTPUT=${shaderCacheGuardStamp}"
                -P "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderCacheVersion.cmake"
                DEPENDS ${shaderCacheGuardSources} "${shaderCacheListFile}" "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/ShaderCacheVersion.cmake"
                COMMENT "Checking driver calls against the shader disk cache key"
                VERBATIM
        )
        add_custom_target(${target}_cache_guard DEPENDS "${shaderCacheGuardStamp}")
        add_dependencies(${target} ${target}_cache_guard)
    endif()

    set_target_properties(${target} PROPERTIES
            POSITION_INDEPENDENT_CODE ON
            CXX_EXTENSIONS OFF
    )

    target_link_libraries(${target} PRIVATE
            ${runtimeTarget}
            glslang
            SPIRV
            SPIRV-Tools-static
    )
    target_link_libraries(${target} PRIVATE libzstd_static)
    target_include_directories(${target} SYSTEM PRIVATE "${PROJECT_SOURCE_DIR}/3rdparty/zstd/lib")

    if(ANYPS5_ENABLE_SPIRV_TOOLS)
        target_link_libraries(${target} PRIVATE SPIRV-Tools-opt)
    endif()
    target_compile_definitions(${target} PUBLIC ANYPS5_ENABLE_SPIRV_TOOLS=$<BOOL:${ANYPS5_ENABLE_SPIRV_TOOLS}>)
    if(BUILD_TESTING AND NOT TARGET spanned_uniformity_tests)
        add_test_executable(spanned_uniformity_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/SpannedUniformityTests.cpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/src/SpirvSpannedUniformity.cpp")
        target_include_directories(spanned_uniformity_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/include"
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR})
        set_target_properties(spanned_uniformity_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(spanned_uniformity_tests)
        add_test(NAME spanned_uniformity COMMAND spanned_uniformity_tests)
        set_tests_properties(spanned_uniformity PROPERTIES TIMEOUT 20)
        if(MINGW)
            target_link_libraries(spanned_uniformity_tests PRIVATE libc)
            set_tests_properties(spanned_uniformity PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND NOT TARGET ir_opcode_traits_tests)
        add_test_executable(ir_opcode_traits_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/tests/IrOpcodeTraits.cpp"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/src/IrOpcode.cpp")
        target_include_directories(ir_opcode_traits_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include")
        set_target_properties(ir_opcode_traits_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(ir_opcode_traits_tests)
        add_test(NAME ir_opcode_traits COMMAND ir_opcode_traits_tests)
        set_tests_properties(ir_opcode_traits PROPERTIES TIMEOUT 20)
        if(MINGW)
            target_link_libraries(ir_opcode_traits_tests PRIVATE libc)
            set_tests_properties(ir_opcode_traits PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()

    if(BUILD_TESTING AND NOT TARGET shader_memory_decoder_tolerance_tests)
        add_test_executable(shader_memory_decoder_tolerance_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/ShaderMemoryDecoderToleranceTests.cpp")
        target_link_libraries(shader_memory_decoder_tolerance_tests PRIVATE ${target} ${runtimeTarget})
        target_include_directories(shader_memory_decoder_tolerance_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/include")
        set_target_properties(shader_memory_decoder_tolerance_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(shader_memory_decoder_tolerance_tests)
        add_test(NAME shader_memory_decoder_tolerance COMMAND shader_memory_decoder_tolerance_tests)
        set_tests_properties(shader_memory_decoder_tolerance PROPERTIES TIMEOUT 20)
        if(MINGW)
            target_link_libraries(shader_memory_decoder_tolerance_tests PRIVATE libc)
            set_tests_properties(shader_memory_decoder_tolerance PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND NOT TARGET shader_special_registers_tests)
        add_test_executable(shader_special_registers_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/ShaderSpecialRegistersTests.cpp")
        target_link_libraries(shader_special_registers_tests PRIVATE ${target} ${runtimeTarget})
        target_include_directories(shader_special_registers_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/include")
        set_target_properties(shader_special_registers_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(shader_special_registers_tests)
        add_test(NAME shader_special_registers COMMAND shader_special_registers_tests)
        set_tests_properties(shader_special_registers PROPERTIES TIMEOUT 20)
        if(MINGW)
            target_link_libraries(shader_special_registers_tests PRIVATE libc)
            set_tests_properties(shader_special_registers PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND NOT TARGET shader_f16_min_max_key_domain_tests)
        add_test_executable(shader_f16_min_max_key_domain_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/F16MinMaxKeyDomainTests.cpp")
        target_link_libraries(shader_f16_min_max_key_domain_tests PRIVATE ${target} ${runtimeTarget})
        target_include_directories(shader_f16_min_max_key_domain_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/include")
        set_target_properties(shader_f16_min_max_key_domain_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(shader_f16_min_max_key_domain_tests)
        add_test(NAME shader_f16_min_max_key_domain COMMAND shader_f16_min_max_key_domain_tests)
        set_tests_properties(shader_f16_min_max_key_domain PROPERTIES TIMEOUT 20)
        if(MINGW)
            target_link_libraries(shader_f16_min_max_key_domain_tests PRIVATE libc)
            set_tests_properties(shader_f16_min_max_key_domain PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS AND NOT ANYPS5_USE_SYSTEM_DEPS AND NOT TARGET spirv_specialization_timing_tests)
        add_test_executable(spirv_specialization_timing_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/SpirvSpecializationTiming.cpp")
        target_link_libraries(spirv_specialization_timing_tests PRIVATE ${target} ${runtimeTarget} SPIRV-Tools-static)
        target_include_directories(spirv_specialization_timing_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/include")
        set_target_properties(spirv_specialization_timing_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(spirv_specialization_timing_tests)
        add_test(NAME spirv_specialization_timing COMMAND spirv_specialization_timing_tests)
        set_tests_properties(spirv_specialization_timing PROPERTIES TIMEOUT 30
            ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1")
        if(MINGW)
            target_link_libraries(spirv_specialization_timing_tests PRIVATE libc)
            set_tests_properties(spirv_specialization_timing PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS AND NOT ANYPS5_USE_SYSTEM_DEPS AND NOT TARGET spirv_specialization_integration_tests)
        add_test_executable(spirv_specialization_integration_tests
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/SpirvSpecializationIntegration.cpp")
        target_link_libraries(spirv_specialization_integration_tests PRIVATE ${target} ${runtimeTarget} SPIRV-Tools-static)
        target_include_directories(spirv_specialization_integration_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/Translation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/IntermediateRepresentation/include"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/RdnaDecoder/include")
        set_target_properties(spirv_specialization_integration_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(spirv_specialization_integration_tests)
        if(MINGW)
            target_link_libraries(spirv_specialization_integration_tests PRIVATE libc)
        endif()
        foreach(spirvMode IN ITEMS default full none)
            if(spirvMode STREQUAL "default")
                set(spirvTestName "spirv_specialization_integration")
                set(spirvModeEnvironment "--unset=APS5_SPIRV_OPT")
            else()
                set(spirvTestName "spirv_specialization_integration_${spirvMode}")
                set(spirvModeEnvironment "APS5_SPIRV_OPT=${spirvMode}")
            endif()
            add_test(NAME ${spirvTestName} COMMAND ${CMAKE_COMMAND} -E env
                    ${spirvModeEnvironment} "$<TARGET_FILE:spirv_specialization_integration_tests>")
            set_tests_properties(${spirvTestName} PROPERTIES TIMEOUT 30
                ENVIRONMENT "ANYPS5_NO_SHADER_CACHE=1")
            if(MINGW)
                set_tests_properties(${spirvTestName} PROPERTIES ENVIRONMENT_MODIFICATION
                        "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
            endif()
        endforeach()
    endif()
    if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS AND NOT ANYPS5_USE_SYSTEM_DEPS AND NOT TARGET spirv_validator_exit_tests)
        add_test_executable(spirv_validator_exit_tests "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/SpirvValidatorExit.cpp")
        target_link_libraries(spirv_validator_exit_tests PRIVATE SPIRV-Tools-static)
        set_target_properties(spirv_validator_exit_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(spirv_validator_exit_tests)
        add_test(NAME spirv_validator_exit COMMAND spirv_validator_exit_tests)
        set_tests_properties(spirv_validator_exit PROPERTIES TIMEOUT 30)
        if(MINGW)
            target_link_libraries(spirv_validator_exit_tests PRIVATE libc)
            set_tests_properties(spirv_validator_exit PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS AND NOT ANYPS5_USE_SYSTEM_DEPS AND NOT TARGET shader_cache_final_step_closure_tests)
        set(shaderCacheFinalStepCompiled ${shaderCacheFinalStepSources})
        list(FILTER shaderCacheFinalStepCompiled INCLUDE REGEX "\\.cpp$")
        add_test_executable(shader_cache_final_step_closure_tests "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/FinalStepClosure.cpp" ${shaderCacheFinalStepCompiled})
        target_include_directories(shader_cache_final_step_closure_tests PRIVATE
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}"
            "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/SpirvBackend/include"
            ${ANYPS5_SPIRV_HEADERS_INCLUDE_DIR})
        target_link_libraries(shader_cache_final_step_closure_tests PRIVATE SPIRV-Tools-opt SPIRV-Tools-static)
        target_compile_definitions(shader_cache_final_step_closure_tests PRIVATE ANYPS5_ENABLE_SPIRV_TOOLS=1)
        if(WIN32)
            set_source_files_properties(${shaderCacheFinalStepCompiled} TARGET_DIRECTORY shader_cache_final_step_closure_tests PROPERTIES COMPILE_DEFINITIONS _WIN32_WINNT=0x0602)
        endif()
        set_target_properties(shader_cache_final_step_closure_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(shader_cache_final_step_closure_tests)
        add_test(NAME shader_cache_final_step_closure COMMAND shader_cache_final_step_closure_tests)
        set_tests_properties(shader_cache_final_step_closure PROPERTIES TIMEOUT 30 ENVIRONMENT_MODIFICATION "APS5_SPIRV_OPT=unset:")
        if(MINGW)
            target_link_libraries(shader_cache_final_step_closure_tests PRIVATE libc)
            set_property(TEST shader_cache_final_step_closure APPEND PROPERTY ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
    if(BUILD_TESTING AND ANYPS5_ENABLE_SPIRV_TOOLS AND NOT ANYPS5_USE_SYSTEM_DEPS AND NOT TARGET spirv_literal_float_tests)
        add_test_executable(spirv_literal_float_tests "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/tests/SpirvLiteralFloat.cpp")
        target_include_directories(spirv_literal_float_tests PRIVATE "${ANYPS5_SPIRV_HEADERS_SOURCE_DIR}/include")
        target_link_libraries(spirv_literal_float_tests PRIVATE SPIRV-Tools-static)
        set_target_properties(spirv_literal_float_tests PROPERTIES CXX_EXTENSIONS OFF)
        configure_windows_unwind(spirv_literal_float_tests)
        add_test(NAME spirv_literal_float COMMAND spirv_literal_float_tests)
        set_tests_properties(spirv_literal_float PROPERTIES TIMEOUT 30)
        if(MINGW)
            target_link_libraries(spirv_literal_float_tests PRIVATE libc)
            set_tests_properties(spirv_literal_float PROPERTIES ENVIRONMENT_MODIFICATION
                    "PATH=path_list_prepend:$<TARGET_FILE_DIR:libc>")
        endif()
    endif()
endfunction()
