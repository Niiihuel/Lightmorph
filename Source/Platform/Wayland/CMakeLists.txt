# Created by niihuel on 2026/12/27.
# Copyright (c) 2026 niihuel. All rights reserved.

# What a host gives a Wayland compositor besides its frames: when to draw them (`FramePacer.h`, a header alone) and the
# videos that need no drawing (`VideoSurface.h`). And what the compositor tells of its GPU (`CompositorDrivers.h`).
# Without wayland-client and its scanner there is no target.
find_library(LIGHTMORPH_WAYLAND_CLIENT wayland-client)
find_path(LIGHTMORPH_WAYLAND_INCLUDE wayland-client.h)
find_program(LIGHTMORPH_WAYLAND_SCANNER wayland-scanner)
if(NOT LIGHTMORPH_WAYLAND_CLIENT OR NOT LIGHTMORPH_WAYLAND_INCLUDE OR NOT LIGHTMORPH_WAYLAND_SCANNER)
    message(STATUS "Lightmorph: no wayland-client or wayland-scanner, so nothing for Wayland")
    return()
endif()

enable_language(C)
set(protocol_sources)
foreach(protocol color-representation-v1 linux-dmabuf-v1 viewporter)
    set(description "${CMAKE_CURRENT_SOURCE_DIR}/Protocols/${protocol}.xml")
    foreach(kind client-header server-header private-code)
        set(output "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-protocol.c")
        if(NOT kind STREQUAL "private-code")
            string(REPLACE "header" "protocol.h" suffix "${kind}")
            set(output "${CMAKE_CURRENT_BINARY_DIR}/${protocol}-${suffix}")
        endif()
        add_custom_command(
            OUTPUT "${output}"
            COMMAND "${LIGHTMORPH_WAYLAND_SCANNER}" ${kind} "${description}" "${output}"
            DEPENDS "${description}"
            VERBATIM
        )
        list(APPEND protocol_sources "${output}")
    endforeach()
endforeach()

add_library(LightmorphWayland STATIC CompositorDrivers.cpp VideoSurface.cpp ${protocol_sources})
target_include_directories(LightmorphWayland
    PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/.." "${LIGHTMORPH_WAYLAND_INCLUDE}"
    PRIVATE "${CMAKE_CURRENT_BINARY_DIR}"
)
target_link_libraries(LightmorphWayland PUBLIC LightmorphCore LightmorphVulkan "${LIGHTMORPH_WAYLAND_CLIENT}")
set_target_properties(LightmorphWayland PROPERTIES CXX_EXTENSIONS OFF POSITION_INDEPENDENT_CODE ON)
