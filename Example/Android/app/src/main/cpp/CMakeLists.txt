# Created by ktiays on 2026/10/3.
# Copyright (c) 2026 ktiays. All rights reserved.
cmake_minimum_required(VERSION 3.22)
project(LightmorphAndroidExample LANGUAGES CXX)
get_filename_component(LIGHTMORPH_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../../../../.." ABSOLUTE)
add_subdirectory("${LIGHTMORPH_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/Lightmorph")
add_library(LightmorphExample SHARED Example.cpp ExternalImageContent.cpp)
target_link_libraries(LightmorphExample PRIVATE LightmorphVulkan LightmorphAndroid)
