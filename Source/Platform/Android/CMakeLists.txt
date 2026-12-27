# Created by ktiays on 2026/11/9.
# Copyright (c) 2026 ktiays. All rights reserved.

# Android platform services for the engine: the diagnostic sink, bitmap image sources and the layer of a video.
add_library(LightmorphAndroid STATIC
    Diagnostics.cpp
    BitmapImageSource.cpp
    VideoSurface.cpp
)
target_include_directories(LightmorphAndroid PUBLIC "${PROJECT_SOURCE_DIR}/Source/Platform")
target_compile_features(LightmorphAndroid PUBLIC cxx_std_20)
target_link_libraries(LightmorphAndroid PUBLIC LightmorphCore android log jnigraphics)
set_target_properties(LightmorphAndroid PROPERTIES POSITION_INDEPENDENT_CODE ON CXX_EXTENSIONS OFF)
