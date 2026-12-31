# Created by ktiays on 2026/10/3.
# Copyright (c) 2026 ktiays. All rights reserved.

# The Vulkan native resource layer (Resources.cmake) and the Vulkan backend (LightmorphVulkan) that
# executes Core's frame description on it.
include("${CMAKE_CURRENT_LIST_DIR}/Resources.cmake")

find_program(LIGHTMORPH_GLSLC NAMES glslc HINTS
    "${ANDROID_NDK}/shader-tools/${ANDROID_HOST_TAG}"
    "${CMAKE_ANDROID_NDK}/shader-tools/darwin-x86_64"
    "${CMAKE_ANDROID_NDK}/shader-tools/darwin-arm64"
    "${CMAKE_ANDROID_NDK}/shader-tools/linux-x86_64"
    "${CMAKE_ANDROID_NDK}/shader-tools/windows-x86_64"
    REQUIRED
)

set(LIGHTMORPH_VULKAN_SHADER_DIR "${CMAKE_CURRENT_LIST_DIR}/Shaders")
set(LIGHTMORPH_VULKAN_SHADER_INCLUDES
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/AnalyticImage.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/ColorOperation.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/Common.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/CompositeCommon.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/CompositeQuad.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/RoundedClipCoverage.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/Sampling.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/SDFEffect.glsl"
    "${LIGHTMORPH_VULKAN_SHADER_DIR}/SDFElement.glsl"
)
set(LIGHTMORPH_VULKAN_GENERATED_SHADERS)

function(lightmorph_compile_vulkan_shader output_name source_name)
    set(output_path "${CMAKE_CURRENT_BINARY_DIR}/Shaders/${output_name}")
    set(source_path "${LIGHTMORPH_VULKAN_SHADER_DIR}/${source_name}")
    add_custom_command(
        OUTPUT "${output_path}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/Shaders"
        COMMAND "${LIGHTMORPH_GLSLC}" --target-env=vulkan1.0 -O -mfmt=c
            "-I${LIGHTMORPH_VULKAN_SHADER_DIR}"
            ${ARGN}
            "${source_path}"
            -o "${output_path}"
        DEPENDS "${source_path}" ${LIGHTMORPH_VULKAN_SHADER_INCLUDES}
        VERBATIM
    )
    set(LIGHTMORPH_VULKAN_GENERATED_SHADERS ${LIGHTMORPH_VULKAN_GENERATED_SHADERS} "${output_path}" PARENT_SCOPE)
endfunction()

lightmorph_compile_vulkan_shader(Mipmap.vert.inc Mipmap.vert)
lightmorph_compile_vulkan_shader(Mipmap.frag.inc Mipmap.frag)
lightmorph_compile_vulkan_shader(VideoFrame.frag.inc VideoFrame.frag)
lightmorph_compile_vulkan_shader(PresentRotate.vert.inc PresentRotate.vert)
lightmorph_compile_vulkan_shader(PresentRotate.frag.inc PresentRotate.frag)
lightmorph_compile_vulkan_shader(Composite.vert.inc Composite.vert)
lightmorph_compile_vulkan_shader(Composite.frag.inc Composite.frag)
lightmorph_compile_vulkan_shader(ShadowMesh.vert.inc ShadowMesh.vert)
lightmorph_compile_vulkan_shader(ShadowComposite.frag.inc ShadowComposite.frag)
lightmorph_compile_vulkan_shader(ShadowMeshComposite.frag.inc ShadowMeshComposite.frag)
lightmorph_compile_vulkan_shader(CompositeColorMatrix.frag.inc CompositeColorMatrix.frag)
lightmorph_compile_vulkan_shader(CompositeGradient.frag.inc CompositeGradient.frag)
lightmorph_compile_vulkan_shader(CompositeMask.frag.inc CompositeMask.frag)
lightmorph_compile_vulkan_shader(CompositeSDFEffect0.frag.inc CompositeSDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=0)
lightmorph_compile_vulkan_shader(CompositeSDFEffect1.frag.inc CompositeSDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=1)
lightmorph_compile_vulkan_shader(CompositeSDFEffect2.frag.inc CompositeSDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=2)
lightmorph_compile_vulkan_shader(CompositeSDFEffect3.frag.inc CompositeSDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=3)
lightmorph_compile_vulkan_shader(SDFElement.vert.inc SDFElement.vert)
lightmorph_compile_vulkan_shader(SDFElementWrite.frag.inc SDFElement.frag -DLIGHTMORPH_SDF_READS_DESTINATION=0)
lightmorph_compile_vulkan_shader(SDFElementBlend.frag.inc SDFElement.frag -DLIGHTMORPH_SDF_READS_DESTINATION=1)
lightmorph_compile_vulkan_shader(SDFElementInput.frag.inc SDFElement.frag -DLIGHTMORPH_SDF_READS_DESTINATION=2)
lightmorph_compile_vulkan_shader(SDFEffect.vert.inc SDFEffect.vert)
lightmorph_compile_vulkan_shader(SDFEffect0.frag.inc SDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=0)
lightmorph_compile_vulkan_shader(SDFEffect1.frag.inc SDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=1)
lightmorph_compile_vulkan_shader(SDFEffect2.frag.inc SDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=2)
lightmorph_compile_vulkan_shader(SDFEffect3.frag.inc SDFEffect.frag -DLIGHTMORPH_SDF_EFFECT_KIND=3)
lightmorph_compile_vulkan_shader(PathField.comp.inc PathField.comp)
lightmorph_compile_vulkan_shader(Projection.vert.inc Projection.vert)
lightmorph_compile_vulkan_shader(Projection.frag.inc Projection.frag)
lightmorph_compile_vulkan_shader(MeshDraw.vert.inc MeshDraw.vert)
lightmorph_compile_vulkan_shader(MeshDraw.frag.inc MeshDraw.frag)
lightmorph_compile_vulkan_shader(CornerMaskSave.vert.inc CornerMaskSave.vert)
lightmorph_compile_vulkan_shader(CornerMaskSave.frag.inc CornerMaskSave.frag)
lightmorph_compile_vulkan_shader(CornerMask.vert.inc CornerMask.vert)
lightmorph_compile_vulkan_shader(CornerMaskMultiply.frag.inc CornerMaskMultiply.frag)
lightmorph_compile_vulkan_shader(CornerMaskAdd.frag.inc CornerMaskAdd.frag)
lightmorph_compile_vulkan_shader(CornerMaskCopy.frag.inc CornerMaskCopy.frag)
lightmorph_compile_vulkan_shader(CornerMaskAttachment.frag.inc CornerMaskAttachment.frag)
lightmorph_compile_vulkan_shader(CornerMaskTexture.frag.inc CornerMaskTexture.frag)
lightmorph_compile_vulkan_shader(BackdropCopy.vert.inc BackdropCopy.vert)
lightmorph_compile_vulkan_shader(BackdropCopy.frag.inc BackdropCopy.frag)
lightmorph_compile_vulkan_shader(BackdropLumaAverage.comp.inc BackdropLuma.comp -DLIGHTMORPH_LUMA_PASS=0)
lightmorph_compile_vulkan_shader(BackdropLumaSum.comp.inc BackdropLuma.comp -DLIGHTMORPH_LUMA_PASS=1)
lightmorph_compile_vulkan_shader(Filter.vert.inc Filter.vert)
lightmorph_compile_vulkan_shader(Filter0.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=0)
lightmorph_compile_vulkan_shader(Filter1.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=1)
lightmorph_compile_vulkan_shader(Filter2.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=2)
lightmorph_compile_vulkan_shader(Filter3.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=3)
lightmorph_compile_vulkan_shader(Filter4.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=4)
lightmorph_compile_vulkan_shader(Filter5.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=5)
lightmorph_compile_vulkan_shader(Filter6.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=6)
lightmorph_compile_vulkan_shader(Filter7.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=7)
lightmorph_compile_vulkan_shader(Filter8.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=8)
lightmorph_compile_vulkan_shader(Filter9.frag.inc Filter.frag -DLIGHTMORPH_FILTER_KIND=9)
lightmorph_compile_vulkan_shader(VibrantComposite.frag.inc VibrantComposite.frag)
lightmorph_compile_vulkan_shader(BlurPass.vert.inc BlurPass.vert)
lightmorph_compile_vulkan_shader(BlurPass.frag.inc BlurPass.frag)
lightmorph_compile_vulkan_shader(BlurSource.vert.inc BlurSource.vert)
lightmorph_compile_vulkan_shader(BlurSource.frag.inc BlurSource.frag)
lightmorph_compile_vulkan_shader(VariableBlurCopy8.comp.inc VariableBlurCopy.comp -DLIGHTMORPH_STORAGE_FORMAT=rgba8 -DLIGHTMORPH_MIRROR_COPY=0)
lightmorph_compile_vulkan_shader(VariableBlurCopy16F.comp.inc VariableBlurCopy.comp -DLIGHTMORPH_STORAGE_FORMAT=rgba16f -DLIGHTMORPH_MIRROR_COPY=0)
lightmorph_compile_vulkan_shader(VariableBlurMirrorCopy8.comp.inc VariableBlurCopy.comp -DLIGHTMORPH_STORAGE_FORMAT=rgba8 -DLIGHTMORPH_MIRROR_COPY=1)
lightmorph_compile_vulkan_shader(VariableBlurMirrorCopy16F.comp.inc VariableBlurCopy.comp -DLIGHTMORPH_STORAGE_FORMAT=rgba16f -DLIGHTMORPH_MIRROR_COPY=1)
lightmorph_compile_vulkan_shader(VariableBlurDownsample8.comp.inc VariableBlurDownsample.comp -DLIGHTMORPH_STORAGE_FORMAT=rgba8)
lightmorph_compile_vulkan_shader(VariableBlurDownsample16F.comp.inc VariableBlurDownsample.comp -DLIGHTMORPH_STORAGE_FORMAT=rgba16f)
lightmorph_compile_vulkan_shader(VariableBlur.vert.inc VariableBlur.vert)
lightmorph_compile_vulkan_shader(VariableBlur.frag.inc VariableBlur.frag)
lightmorph_compile_vulkan_shader(Glass.vert.inc Glass.vert)
lightmorph_compile_vulkan_shader(GlassBackground.frag.inc Glass.frag -DLIGHTMORPH_GLASS_KIND=0)
lightmorph_compile_vulkan_shader(GlassBackgroundSDF.frag.inc Glass.frag -DLIGHTMORPH_GLASS_KIND=1)
lightmorph_compile_vulkan_shader(GlassForeground.frag.inc Glass.frag -DLIGHTMORPH_GLASS_KIND=2)
lightmorph_compile_vulkan_shader(GlassForegroundSDF.frag.inc Glass.frag -DLIGHTMORPH_GLASS_KIND=3)

add_library(LightmorphVulkan STATIC
    "${CMAKE_CURRENT_LIST_DIR}/Device.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/ImageMemoryAllocator.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/PixelFormat.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Image.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/SurfaceTable.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/TexturePool.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/UploadArena.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/DescriptorArena.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/StagingUploads.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/MipmapGenerator.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Readback.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/FrameEncoder.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/RenderOutput.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Composite.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/PathField.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/PipelinePreparation.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Projection.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/MeshDraw.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/CornerMask.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/BackdropCopy.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/VideoDecoding.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/VideoFramePass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/BackdropLuma.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/SDF/SDFFieldPass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Filters/FilterPipelines.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Filters/FilterRegistry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Filters/BlurPassEncoder.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Filters/VariableBlur.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Filters/Glass.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Contents/ContentEncoder.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Contents/EncodedContent.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/Contents/ContentRegistry.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/LayerRenderer.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/RenderThread.cpp"
    "${CMAKE_CURRENT_LIST_DIR}/SystemDrivers.cpp"
    ${LIGHTMORPH_VULKAN_GENERATED_SHADERS}
)
target_include_directories(LightmorphVulkan
    PUBLIC "${LIGHTMORPH_VULKAN_PLATFORM_ROOT}"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
)
find_package(Threads REQUIRED)
target_link_libraries(LightmorphVulkan PUBLIC LightmorphCore LightmorphVulkanResources Threads::Threads)
if(ANDROID)
    target_link_libraries(LightmorphVulkan PRIVATE android)
    target_compile_definitions(LightmorphVulkan PRIVATE VK_USE_PLATFORM_ANDROID_KHR=1)
elseif(WIN32)
    target_link_libraries(LightmorphVulkan PRIVATE dxgi)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # Only the headers: the libraries are looked for as it runs.
    find_path(LIGHTMORPH_XCB_INCLUDE xcb/dri3.h)
    if(LIGHTMORPH_XCB_INCLUDE)
        target_include_directories(LightmorphVulkan PRIVATE "${LIGHTMORPH_XCB_INCLUDE}")
        target_compile_definitions(LightmorphVulkan PRIVATE LIGHTMORPH_XCB=1)
        target_link_libraries(LightmorphVulkan PRIVATE ${CMAKE_DL_LIBS})
    else()
        message(STATUS "Lightmorph: no xcb/dri3.h, so on X11 every Vulkan driver is loaded")
    endif()
endif()
target_compile_features(LightmorphVulkan PUBLIC cxx_std_20)
target_compile_definitions(LightmorphVulkan PRIVATE $<$<CONFIG:Debug>:LIGHTMORPH_DEBUG=1>)
set_target_properties(LightmorphVulkan PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
