# Created by ktiays on 2026/11/9.
# Copyright (c) 2026 ktiays. All rights reserved.

# Browser demo host for Lightmorph's WebGPU and WebGL 2 backends (`Example/Web/README.md`).
# Each backend builds its own separate `.js` + `.wasm` artifact (`LightmorphWebGPUDemo` or `LightmorphWebGLDemo`)
# so WebGL 2 clients never download WebGPU bindings, and `LightmorphWebDemo.html` probes `navigator.gpu`
# and `requestAdapter()` to load the appropriate artifact (`?backend=webgl` or `?backend=webgpu`
# overrides selection).

if(LIGHTMORPH_WEBGL)
    set(lightmorph_web_demo_target LightmorphWebGLDemo)
    set(LIGHTMORPH_HAS_WEBGPU_ARTIFACT "false")
    set(LIGHTMORPH_HAS_WEBGL_ARTIFACT "true")
else()
    set(lightmorph_web_demo_target LightmorphWebGPUDemo)
    set(LIGHTMORPH_HAS_WEBGPU_ARTIFACT "true")
    set(LIGHTMORPH_HAS_WEBGL_ARTIFACT "false")
endif()

add_executable(${lightmorph_web_demo_target} main.cpp)
set_target_properties(${lightmorph_web_demo_target} PROPERTIES SUFFIX ".js" CXX_EXTENSIONS OFF)

if(LIGHTMORPH_WEBGL)
    target_compile_definitions(${lightmorph_web_demo_target} PRIVATE LIGHTMORPH_DEMO_WEBGL=1)
    target_link_libraries(${lightmorph_web_demo_target} PRIVATE LightmorphWebGL)
    target_link_options(${lightmorph_web_demo_target} PRIVATE
        -sENVIRONMENT=web
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=1048576
    )
else()
    target_link_libraries(${lightmorph_web_demo_target} PRIVATE LightmorphWebGPU)
    target_link_options(${lightmorph_web_demo_target} PRIVATE
        -sENVIRONMENT=web
        -sALLOW_MEMORY_GROWTH=1
        -sSTACK_SIZE=1048576
        # The port's guidance for release links: Closure shrinks the WebGPU bindings.
        $<$<CONFIG:Release>:--closure=1>
    )
endif()

configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/shell.html"
    "${CMAKE_CURRENT_BINARY_DIR}/LightmorphWebDemo.html"
    @ONLY
)
