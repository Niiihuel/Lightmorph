cmake_minimum_required(VERSION 3.20)
project(LightmorphCore LANGUAGES CXX)

# The portable core has no Apple SDK or graphics backend dependency.
# SwiftPM builds the Apple platform layer (Metal execution and the Objective-C API) as LightmorphPlatform.
add_library(LightmorphClipper2 STATIC
    Source/Clipper2/src/clipper.engine.cpp
    Source/Clipper2/src/clipper.offset.cpp
    Source/Clipper2/src/clipper.rectclip.cpp
    Source/Clipper2/src/clipper.triangulation.cpp
)
target_include_directories(LightmorphClipper2 PUBLIC Source/Clipper2/include)
target_compile_features(LightmorphClipper2 PUBLIC cxx_std_20)

add_library(LightmorphCore STATIC
    Source/Core/Diagnostics/Diagnostics.cpp
    Source/Core/Rendering/FrameMetrics.cpp
    Source/Core/Rendering/AttachmentAccessLog.cpp
    Source/Core/Rendering/AtlasPolicy.cpp
    Source/Core/Rendering/CompositeVariant.cpp
    Source/Core/Rendering/Occlusion.cpp
    Source/Core/Rendering/RenderDependencies.cpp
    Source/Core/Rendering/ResourceBudget.cpp
    Source/Core/Rendering/SceneCommit.cpp
    Source/Core/Rendering/SceneComposition.cpp
    Source/Core/Rendering/BackdropGroup.cpp
    Source/Core/Rendering/BackdropUpdate.cpp
    Source/Core/Rendering/BackdropCapture.cpp
    Source/Core/Rendering/PortalReplay.cpp
    Source/Core/Rendering/SceneSnapshot.cpp
    Source/Core/Rendering/DamageRegion.cpp
    Source/Core/Rendering/CompositeBatcher.cpp
    Source/Core/Rendering/BlurKernel.cpp
    Source/Core/Rendering/BlurPassSequence.cpp
    Source/Core/Rendering/GaussianBlurRender.cpp
    Source/Core/Rendering/VariableBlurRender.cpp
    Source/Core/Rendering/RenderContentRegion.cpp
    Source/Core/Rendering/GlassDraw.cpp
    Source/Core/Rendering/GradientDraw.cpp
    Source/Core/Rendering/PointwiseFilterRender.cpp
    Source/Core/Rendering/SDFDraw.cpp
    Source/Core/Rendering/SurfaceRegistry.cpp
    Source/Core/Rendering/FrameBuilder.cpp
    Source/Core/Rendering/FrameTraversal.cpp
    Source/Core/Rendering/DrawList.cpp
    Source/Core/Rendering/FrameBuild.cpp
    Source/Core/Rendering/FrameMove.cpp
    Source/Core/Rendering/DirectVideo.cpp
    Source/Core/Rendering/FrameFilters.cpp
    Source/Core/Rendering/FrameRasterCache.cpp
    Source/Core/Rendering/FrameShadows.cpp
    Source/Core/Rendering/FrameGradients.cpp
    Source/Core/Rendering/FrameCornerMasks.cpp
    Source/Core/Rendering/FrameSDF.cpp
    Source/Core/Rendering/FrameBackdrops.cpp
    Source/Core/Rendering/FrameMesh.cpp
    Source/Core/Rendering/FrameMasks.cpp
    Source/Core/Rendering/LayerMask.cpp
    Source/Core/Rendering/FrameProjection.cpp
    Source/Core/Rendering/FrameContents.cpp
    Source/Core/Rendering/EncodedContentDraw.cpp
    Source/Core/Rendering/ContentAtlases.cpp
    Source/Core/Rendering/FrameDescription.cpp
    Source/Core/Rendering/FrameSchedule.cpp
    Source/Core/Rendering/LayerGeometry.cpp
    Source/Core/Rendering/MeshDraw.cpp
    Source/Core/Rendering/SDFField.cpp
    Source/Core/Rendering/SDFState.cpp
    Source/Core/Rendering/Shadow/PathShadow.cpp
    Source/Core/Rendering/Shadow/PathShadowMask.cpp
    Source/Core/Rendering/Shadow/ShadowPart.cpp
    Source/Core/Rendering/Shadow/ShadowCache.cpp
    Source/Core/Rendering/Shadow/ShadowGeometry.cpp
    Source/Core/Rendering/CornerMask/MaskCorners.cpp
    Source/Core/Rendering/FilterChain.cpp
    Source/Core/Rendering/FilterNode.cpp
    Source/Core/Rendering/GlassBackgroundRender.cpp
    Source/Core/Rendering/GlassForegroundRender.cpp
    Source/Core/Rendering/RenderContext.cpp
    Source/Core/Rendering/LayerRenderer.cpp
    Source/Core/Scene/Layer.cpp
    Source/Core/Scene/Transform3D.cpp
    Source/Core/Scene/LayerPropertyMatching.cpp
    Source/Core/Scene/AlphaSmoothThresholdFilter.cpp
    Source/Core/Scene/BackdropLayer.cpp
    Source/Core/Scene/AlphaThresholdFilter.cpp
    Source/Core/Scene/BlurFilter.cpp
    Source/Core/Scene/ColorAddFilter.cpp
    Source/Core/Scene/ColorBrightnessFilter.cpp
    Source/Core/Scene/ColorMatrix.cpp
    Source/Core/Scene/ChromaticAberrationFilter.cpp
    Source/Core/Scene/ColorMatrixFilter.cpp
    Source/Core/Scene/DisplacementMapFilter.cpp
    Source/Core/Scene/GlassBackgroundFilter.cpp
    Source/Core/Scene/GradientLayer.cpp
    Source/Core/Scene/LuminanceColorMapFilter.cpp
    Source/Core/Scene/LuminanceCurveMapFilter.cpp
    Source/Core/Scene/MeshTransform.cpp
    Source/Core/Scene/MultiplyColorFilter.cpp
    Source/Core/Scene/OpacityPairFilter.cpp
    Source/Core/Scene/VariableBlurFilter.cpp
    Source/Core/Scene/VibrantColorMatrixFilter.cpp
    Source/Core/Scene/LayerContent.cpp
    Source/Core/Scene/EncodedContent.cpp
    Source/Core/Scene/InterpolatedContent.cpp
    Source/Core/Scene/VideoFrame.cpp
    Source/Core/Path/Path.cpp
    Source/Core/Path/PathGeometry.cpp
    Source/Core/Path/PathStroke.cpp
    Source/Core/Path/PathTopology.cpp
    Source/Core/Path/PathValidity.cpp
    Source/Core/Path/PathCache.cpp
    Source/Core/MaxRects/MaxRectsBinPack.cc
    Source/Core/MaxRects/Rect.cc
)
# One include root: headers are spelled "Scene/Layer.h", "Rendering/RenderContext.h", ...
target_include_directories(LightmorphCore PUBLIC Source/Core)
# Debug configurations compile misuse reports, tracing and assertions in; release builds keep only error reports.
target_compile_definitions(LightmorphCore PUBLIC $<$<CONFIG:Debug>:LIGHTMORPH_DEBUG=1>)
target_link_libraries(LightmorphCore PUBLIC LightmorphClipper2)
target_compile_features(LightmorphCore PUBLIC cxx_std_20)
if(EMSCRIPTEN)
    set(LIGHTMORPH_POSITION_INDEPENDENT_CODE OFF)
else()
    set(LIGHTMORPH_POSITION_INDEPENDENT_CODE ON)
endif()
set_target_properties(LightmorphCore LightmorphClipper2 PROPERTIES
    CXX_EXTENSIONS OFF
    POSITION_INDEPENDENT_CODE ${LIGHTMORPH_POSITION_INDEPENDENT_CODE}
)
if(EMSCRIPTEN)
    # Core recovers from failures it signals with exceptions (path stroking's `StrokeFailure`), which
    # Emscripten does not catch by default. WebAssembly's native exceptions and 128-bit SIMD are in every
    # browser with WebGPU, at compilation and at the final link. Non-Debug builds compile and link with LTO,
    # hidden symbol visibility and stripped Wasm symbol metadata so dead methods and metadata are pruned.
    target_compile_options(LightmorphClipper2 PUBLIC -fwasm-exceptions -msimd128
        $<$<NOT:$<CONFIG:Debug>>:-flto>
        $<$<NOT:$<CONFIG:Debug>>:-fvisibility=hidden>)
    target_compile_options(LightmorphCore PUBLIC -fwasm-exceptions -msimd128
        $<$<NOT:$<CONFIG:Debug>>:-flto>
        $<$<NOT:$<CONFIG:Debug>>:-fvisibility=hidden>)
    target_link_options(LightmorphCore PUBLIC -fwasm-exceptions
        $<$<NOT:$<CONFIG:Debug>>:-flto>
        $<$<NOT:$<CONFIG:Debug>>:-Wl,--strip-all>)
endif()

include(CTest)
if(BUILD_TESTING)
    add_library(LightmorphTestSupport STATIC Tests/Support/PolygonReference.cpp Tests/Support/StrokeReference.cpp Tests/Support/ImageComparison.cpp)
    target_include_directories(LightmorphTestSupport PUBLIC Tests)
    target_link_libraries(LightmorphTestSupport PUBLIC LightmorphCore)

    function(lightmorph_add_native_test name source)
        add_executable(${name} ${source})
        target_link_libraries(${name} PRIVATE LightmorphTestSupport)
        add_test(NAME ${name} COMMAND ${name})
    endfunction()

    lightmorph_add_native_test(EngineTests Tests/Native/Scene/EngineTests.cpp)
    lightmorph_add_native_test(LayerPropertyMatchingTests Tests/Native/Scene/LayerPropertyMatchingTests.cpp)
    lightmorph_add_native_test(LayerTests Tests/Native/Scene/LayerTests.cpp)
    lightmorph_add_native_test(GlassBackgroundFilterTests Tests/Native/Scene/GlassBackgroundFilterTests.cpp)
    lightmorph_add_native_test(BackdropLayerTests Tests/Native/Scene/BackdropLayerTests.cpp)
    lightmorph_add_native_test(FilterInputTests Tests/Native/Scene/FilterInputTests.cpp)
    lightmorph_add_native_test(BackdropGroupTests Tests/Native/Rendering/BackdropGroupTests.cpp)
    lightmorph_add_native_test(BackdropUpdateTests Tests/Native/Rendering/BackdropUpdateTests.cpp)
    lightmorph_add_native_test(BackdropCaptureTests Tests/Native/Rendering/BackdropCaptureTests.cpp)
    lightmorph_add_native_test(SDFFieldTests Tests/Native/Scene/SDFFieldTests.cpp)
    lightmorph_add_native_test(InterpolatedContentTests Tests/Native/Scene/InterpolatedContentTests.cpp)
    lightmorph_add_native_test(VideoFrameTests Tests/Native/Scene/VideoFrameTests.cpp)
    lightmorph_add_native_test(MeshTransformTests Tests/Native/Scene/MeshTransformTests.cpp)
    lightmorph_add_native_test(MeshSubdivisionTests Tests/Native/Scene/MeshSubdivisionTests.cpp)
    lightmorph_add_native_test(SceneCompositionTests Tests/Native/Rendering/SceneCompositionTests.cpp)
    lightmorph_add_native_test(MeshDrawTests Tests/Native/Rendering/MeshDrawTests.cpp)
    lightmorph_add_native_test(GradientDrawTests Tests/Native/Rendering/GradientDrawTests.cpp)
    lightmorph_add_native_test(LayerMaskTests Tests/Native/Rendering/LayerMaskTests.cpp)
    lightmorph_add_native_test(FrameGradientsTests Tests/Native/Rendering/FrameGradientsTests.cpp)
    lightmorph_add_native_test(FrameEncodedContentTests Tests/Native/Rendering/FrameEncodedContentTests.cpp)
    lightmorph_add_native_test(TexturePoolStorageTests Tests/Native/Rendering/TexturePoolStorageTests.cpp)
    lightmorph_add_native_test(NotificationTests Tests/Native/Scene/NotificationTests.cpp)
    lightmorph_add_native_test(AtlasPolicyTests Tests/Native/Rendering/AtlasPolicyTests.cpp)
    lightmorph_add_native_test(DrawBatcherTests Tests/Native/Rendering/DrawBatcherTests.cpp)
    lightmorph_add_native_test(CompositeVariantTests Tests/Native/Rendering/CompositeVariantTests.cpp)
    lightmorph_add_native_test(BlurKernelTests Tests/Native/Rendering/BlurKernelTests.cpp)
    lightmorph_add_native_test(BlurPassSequenceTests Tests/Native/Rendering/BlurPassSequenceTests.cpp)
    lightmorph_add_native_test(GaussianBlurRenderTests Tests/Native/Rendering/GaussianBlurRenderTests.cpp)
    lightmorph_add_native_test(ContentAtlasesTests Tests/Native/Rendering/ContentAtlasesTests.cpp)
    lightmorph_add_native_test(SurfaceRegistryTests Tests/Native/Rendering/SurfaceRegistryTests.cpp)
    lightmorph_add_native_test(FrameBuilderTests Tests/Native/Rendering/FrameBuilderTests.cpp)
    lightmorph_add_native_test(FrameTraversalTests Tests/Native/Rendering/FrameTraversalTests.cpp)
    lightmorph_add_native_test(FrameBuildTests Tests/Native/Rendering/FrameBuildTests.cpp)
    lightmorph_add_native_test(FrameFiltersTests Tests/Native/Rendering/FrameFiltersTests.cpp)
    lightmorph_add_native_test(RenderContentTests Tests/Native/Rendering/RenderContentTests.cpp)
    lightmorph_add_native_test(FrameDescriptionTests Tests/Native/Rendering/FrameDescriptionTests.cpp)
    lightmorph_add_native_test(FrameScheduleTests Tests/Native/Rendering/FrameScheduleTests.cpp)
    lightmorph_add_native_test(CompositeBatcherTests Tests/Native/Rendering/CompositeBatcherTests.cpp)
    lightmorph_add_native_test(SDFStateTests Tests/Native/Rendering/SDFStateTests.cpp)
    lightmorph_add_native_test(AttachmentAccessLogTests Tests/Native/Rendering/AttachmentAccessLogTests.cpp)
    lightmorph_add_native_test(OcclusionTests Tests/Native/Rendering/OcclusionTests.cpp)
    lightmorph_add_native_test(PointerSetTests Tests/Native/Rendering/PointerSetTests.cpp)
    lightmorph_add_native_test(FilterBindingsTests Tests/Native/Rendering/FilterBindingsTests.cpp)
    lightmorph_add_native_test(FilterChainTests Tests/Native/Rendering/FilterChainTests.cpp)
    lightmorph_add_native_test(SceneIncrementalTests Tests/Native/Rendering/SceneIncrementalTests.cpp)
    lightmorph_add_native_test(DirectVideoTests Tests/Native/Rendering/DirectVideoTests.cpp)
    lightmorph_add_native_test(PortalReplayTests Tests/Native/Rendering/PortalReplayTests.cpp)
    lightmorph_add_native_test(DamageTests Tests/Native/Rendering/DamageTests.cpp)
    lightmorph_add_native_test(SceneCommitTests Tests/Native/Rendering/SceneCommitTests.cpp)
    lightmorph_add_native_test(ResourceBudgetTests Tests/Native/Rendering/ResourceBudgetTests.cpp)
    lightmorph_add_native_test(RenderContentGeometryTests Tests/Native/Rendering/RenderContentGeometryTests.cpp)
    lightmorph_add_native_test(RasterGeometryTests Tests/Native/Rendering/RasterGeometryTests.cpp)
    lightmorph_add_native_test(SourceSurfaceTests Tests/Native/Rendering/SourceSurfaceTests.cpp)
    lightmorph_add_native_test(ContentRegionTests Tests/Native/Rendering/ContentRegionTests.cpp)
    lightmorph_add_native_test(FrameSubmissionStorageTests Tests/Native/Rendering/FrameSubmissionStorageTests.cpp)
    lightmorph_add_native_test(ImageComparisonTests Tests/Native/Support/ImageComparisonTests.cpp)
    lightmorph_add_native_test(HalfPrecisionTests Tests/Native/Rendering/HalfPrecisionTests.cpp)
    foreach(topic Geometry Stroke Topology Validity)
        lightmorph_add_native_test(Path${topic}Tests Tests/Native/Path/${topic}Tests.cpp)
    endforeach()
endif()

# The Vulkan native resource layer and the backend built on it (Documentation/Backends.md), without adding
# dependencies to LightmorphCore. Android always builds them, with its platform services.
set(LIGHTMORPH_VULKAN_DEFAULT OFF)
if(ANDROID)
    set(LIGHTMORPH_VULKAN_DEFAULT ON)
endif()
option(LIGHTMORPH_VULKAN "Build the Vulkan backend" ${LIGHTMORPH_VULKAN_DEFAULT})
if(ANDROID)
    add_subdirectory(Source/Platform/Android)
endif()
if(LIGHTMORPH_VULKAN)
    add_subdirectory(Source/Platform/Vulkan)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        add_subdirectory(Source/Platform/Wayland)
    endif()
    if(BUILD_TESTING)
        find_program(LIGHTMORPH_GLSLC NAMES glslc HINTS
            "${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}"
            "${CMAKE_ANDROID_NDK}/shader-tools/darwin-x86_64"
            "${CMAKE_ANDROID_NDK}/shader-tools/darwin-arm64"
            "${CMAKE_ANDROID_NDK}/shader-tools/linux-x86_64"
            "${CMAKE_ANDROID_NDK}/shader-tools/windows-x86_64"
            REQUIRED
        )
        set(LIGHTMORPH_VULKAN_TEST_SHADER_OUT "${CMAKE_CURRENT_BINARY_DIR}/VulkanTestShaders")
        add_custom_command(
            OUTPUT
                "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}/EncodedContentTest.vert.inc"
                "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}/EncodedContentTest.frag.inc"
            COMMAND "${CMAKE_COMMAND}" -E make_directory "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}"
            COMMAND "${LIGHTMORPH_GLSLC}" --target-env=vulkan1.0 -mfmt=c
                "${CMAKE_CURRENT_SOURCE_DIR}/Tests/VulkanGPU/Shaders/EncodedContentTest.vert"
                -o "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}/EncodedContentTest.vert.inc"
            COMMAND "${LIGHTMORPH_GLSLC}" --target-env=vulkan1.0 -mfmt=c
                "${CMAKE_CURRENT_SOURCE_DIR}/Tests/VulkanGPU/Shaders/EncodedContentTest.frag"
                -o "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}/EncodedContentTest.frag.inc"
            DEPENDS
                "${CMAKE_CURRENT_SOURCE_DIR}/Tests/VulkanGPU/Shaders/EncodedContentTest.vert"
                "${CMAKE_CURRENT_SOURCE_DIR}/Tests/VulkanGPU/Shaders/EncodedContentTest.frag"
            VERBATIM
        )
        set(LIGHTMORPH_VULKAN_TEST_TOPICS Device TexturePool FrameEncoder DeclarationAudit Renderer EncodedContent VideoFrame Damage PipelinePreparation RenderThread VariableBlur)
        if(NOT ANDROID)
            # Its windows are headless surfaces, and Android's output takes an ANativeWindow.
            list(APPEND LIGHTMORPH_VULKAN_TEST_TOPICS Window)
        endif()
        if(NOT WIN32)
            # It takes the place of some of the loader's functions, and calls them with `dlsym`.
            list(APPEND LIGHTMORPH_VULKAN_TEST_TOPICS LostDevice ImageMemory)
        endif()
        foreach(topic ${LIGHTMORPH_VULKAN_TEST_TOPICS})
            add_executable(Vulkan${topic}Tests Tests/VulkanGPU/${topic}Tests.cpp)
            target_link_libraries(Vulkan${topic}Tests PRIVATE LightmorphVulkan LightmorphTestSupport ${CMAKE_DL_LIBS})
            add_test(NAME Vulkan${topic}Tests COMMAND Vulkan${topic}Tests)
        endforeach()
        find_library(LIGHTMORPH_WAYLAND_SERVER wayland-server)
        if(TARGET LightmorphWayland AND LIGHTMORPH_WAYLAND_SERVER)
            foreach(topic FramePacer VideoSurface)
                add_executable(Wayland${topic}Tests Tests/Wayland/${topic}Tests.cpp)
                target_link_libraries(Wayland${topic}Tests PRIVATE
                    LightmorphVulkan LightmorphWayland LightmorphTestSupport ${LIGHTMORPH_WAYLAND_SERVER})
                add_test(NAME Wayland${topic}Tests COMMAND Wayland${topic}Tests)
            endforeach()
            target_sources(WaylandVideoSurfaceTests PRIVATE Tests/Wayland/TestCompositor.cpp)
            target_include_directories(WaylandVideoSurfaceTests PRIVATE "$<TARGET_PROPERTY:LightmorphWayland,BINARY_DIR>")
        endif()
        # Not a test: it prints what frames cost, and a machine's load would make it fail at random.
        add_executable(VulkanFrameBenchmark Tests/Benchmark/FrameBenchmark.cpp)
        target_link_libraries(VulkanFrameBenchmark PRIVATE LightmorphVulkan)
        target_sources(VulkanEncodedContentTests PRIVATE
            "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}/EncodedContentTest.vert.inc"
            "${LIGHTMORPH_VULKAN_TEST_SHADER_OUT}/EncodedContentTest.frag.inc"
        )
        target_include_directories(VulkanEncodedContentTests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
endif()

# The WebGPU executor (Documentation/Backends.md) builds against `webgpu.h`: in the browser
# (Emscripten, the backend's main target) through Dawn's emdawnwebgpu port, natively through Dawn. Fetch
# both, pinned to one Dawn release, with `python3 Scripts/fetch-dawn.py`; Dawn_DIR and
# LIGHTMORPH_EMDAWNWEBGPU_PORT select others.
option(LIGHTMORPH_WEBGPU "Build the WebGPU backend" OFF)
if(LIGHTMORPH_WEBGPU AND EMSCRIPTEN)
    set(LIGHTMORPH_EMDAWNWEBGPU_PORT "${CMAKE_CURRENT_SOURCE_DIR}/External/emdawnwebgpu/emdawnwebgpu_pkg/emdawnwebgpu.port.py"
        CACHE FILEPATH "The emdawnwebgpu port file the browser build uses")
    if(NOT EXISTS "${LIGHTMORPH_EMDAWNWEBGPU_PORT}")
        message(FATAL_ERROR "No emdawnwebgpu port at ${LIGHTMORPH_EMDAWNWEBGPU_PORT}; run `python3 Scripts/fetch-dawn.py`")
    endif()
    add_subdirectory(Source/Platform/WebGPU)
    add_subdirectory(Example/Web)
elseif(LIGHTMORPH_WEBGPU)
    find_package(Threads REQUIRED)
    # Some Linux distributions install to lib64.
    find_package(Dawn CONFIG REQUIRED HINTS
        "${CMAKE_CURRENT_SOURCE_DIR}/External/Dawn/lib/cmake/Dawn"
        "${CMAKE_CURRENT_SOURCE_DIR}/External/Dawn/lib64/cmake/Dawn")
    add_subdirectory(Source/Platform/WebGPU)
    if(BUILD_TESTING)
        # These tests run on the GPU: they need an adapter (Dawn's Metal, Vulkan or D3D12 backend).
        foreach(topic Device TexturePool FrameEncoder Composite Renderer EncodedContent VariableBlur)
            add_executable(WebGPU${topic}Tests Tests/WebGPU/${topic}Tests.cpp)
            target_link_libraries(WebGPU${topic}Tests PRIVATE LightmorphWebGPU LightmorphTestSupport)
            add_test(NAME WebGPU${topic}Tests COMMAND WebGPU${topic}Tests)
        endforeach()
    endif()
endif()

# The WebGL 2.0 executor (Documentation/Backends.md) builds with Emscripten against `<GLES3/gl3.h>`
# and `<emscripten/html5_webgl.h>`, with no Dawn or emdawnwebgpu dependency. Each browser backend builds
# its own Wasm artifact.
option(LIGHTMORPH_WEBGL "Build the WebGL 2 backend" OFF)
if(LIGHTMORPH_WEBGPU AND LIGHTMORPH_WEBGL)
    message(FATAL_ERROR "LIGHTMORPH_WEBGPU and LIGHTMORPH_WEBGL build separate Wasm artifacts; configure one per build directory")
endif()
if(LIGHTMORPH_WEBGL)
    if(NOT EMSCRIPTEN)
        message(FATAL_ERROR "LIGHTMORPH_WEBGL builds for Emscripten; run `python3 Scripts/build-browser.py --backend webgl`")
    endif()
    add_subdirectory(Source/Platform/WebGL)
    add_subdirectory(Example/Web)
    if(BUILD_TESTING)
        add_executable(LightmorphWebGLTests
            Tests/WebGL/WebGLTestRunner.cpp
            Tests/WebGL/DeviceAndStateCacheTests.cpp
            Tests/WebGL/TextureAndPoolTests.cpp
            Tests/WebGL/FrameEncoderTests.cpp
            Tests/WebGL/DeclarationAuditTests.cpp
            Tests/WebGL/RendererTests.cpp
            Tests/WebGL/EncodedContentTests.cpp
            Tests/WebGL/VideoFrameTests.cpp
            Tests/WebGL/VariableBlurTests.cpp
        )
        target_link_libraries(LightmorphWebGLTests PRIVATE LightmorphWebGL LightmorphTestSupport)
        set_target_properties(LightmorphWebGLTests PROPERTIES SUFFIX ".html" CXX_EXTENSIONS OFF)
        target_link_options(LightmorphWebGLTests PRIVATE
            "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/Tests/WebGL/shell.html"
            -sENVIRONMENT=web
            -sALLOW_MEMORY_GROWTH=1
            -sSTACK_SIZE=1048576
        )
        set_property(TARGET LightmorphWebGLTests APPEND PROPERTY LINK_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/Tests/WebGL/shell.html")
    endif()
endif()
