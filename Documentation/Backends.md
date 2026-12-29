# Backends and Building

Lightmorph shares `LightmorphCore` across four GPU backends. Each backend executes the pass schedule produced by `FrameBuilder`, selecting specialized GPU paths (such as tile shaders or programmable blending) when the hardware supports them and falling back to general multi-pass forms otherwise.

## Metal (iOS and macOS)

- **Targets**: `LightmorphCore`, `LightmorphPlatform`, `Lightmorph` (defined in [Package.swift](../Package.swift)).
- **Requirements**: Swift 6.0, C++20, Xcode with the Metal Toolchain, iOS 15+ or macOS 12+.
- **Capabilities**: Uses Metal render, compute, and blit encoders, imageblock/SIMD-accelerated separable blurs on Apple Silicon GPUs, IOSurface triple-buffered presentation (`SurfaceOutput`), and `HostView` (`UIView` / `NSView`).

```sh
swift build
swift test                           # set MTL_DEBUG_LAYER=1 to enable Metal validation
```

See [Example/Apple/README.md](../Example/Apple/README.md) for the interactive macOS lab app.

## Portable Core (CMake)

- **Targets**: `LightmorphCore`, `LightmorphClipper2`, and portable CTest suites (`Tests/Native`).
- **Requirements**: CMake 3.20+ and a C++20 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

## Vulkan (Android and Linux)

- **Targets**: `LightmorphVulkanResources` (standalone Vulkan resource wrappers), `LightmorphVulkan` (executor and SPIR-V shader pipelines), `LightmorphAndroid` (Android logging and `Bitmap` interop).
- **Requirements**: Android NDK 29+, CMake 3.22+, JDK 17+, Gradle 8.14+, Android SDK platform 36.
- **Execution model**: Synthesizes `VkImageMemoryBarrier` layout and access transitions directly from `FrameSchedule::transitions`, rasterizes vector paths on compute queues into shared atlases, handles `ANativeWindow` swapchain pre-rotation for 90°/180°/270° display transforms, and retires transient resources after submission fences signal.
- **Pipelines**: `LayerRenderer::prepare` returns at once. `PipelinePreparation` compiles on up to four threads, first what the first frame of most applications draws with and, once a frame has been drawn, the rest at a low priority: where pipelines compile one at a time, as in Android's emulator, they would hold up the frame. A frame drawn meanwhile compiles the pipelines that it lacks, or waits for the one that is being compiled (`PipelineTable`), so what it shows is always right. The cache file is written after the first ones and at the end, for an application that is closed on its first launch. Suspending the `RenderThread` also ends a frame that lacks a pipeline (`PipelineInterruption`): a window goes away without waiting for the others. A new pipeline belongs in its class's `prepare`; one that is not there works, and the first frame that uses it is late.
- **Memory of images** (`ImageMemoryAllocator`): images of up to 4 MB share slabs of 8 to 16 MB, larger ones have memory of their own. What becomes empty stays for a second, so that a transition does not allocate at every frame, unless an image that does not fit needs the room. Images of the pool do not alias each other: `TexturePool` already reuses them within a frame, and sharing memory between those that are never alive at once would save 2.4 MB of the 250 MB of a phone's screen (`VulkanFrameBenchmark phone`), for a barrier at each change of hands.
- **Memory of images** (`ImageMemoryAllocator`): images of up to 4 MB share slabs of 8 to 16 MB, larger ones have memory of their own. What becomes empty stays for a second, so that a transition does not allocate at every frame, unless an image that does not fit needs the room; one takes the memory that another left only if it fills half of it. Images of the pool do not alias each other: `TexturePool` already reuses them within a frame, and sharing memory between those that are never alive at once would save 2.4 MB of the 250 MB of a phone's screen (`VulkanFrameBenchmark phone`), for a barrier at each change of hands.
- **When memory runs short**: with `VK_EXT_memory_budget`, `Device::isShortOfMemory` reads what the process uses and may use, ten times a second at most. From nine tenths on, and until eight, frames keep nothing that is only there for speed: no idle images in the pool, no empty slabs, no contents that the window does not show. An image or an upload that finds no memory waits for the frames on their way (`Device::releaseUnusedMemory`), then takes the system's memory if the GPU has a kind of its own, and if that is not enough either the frame is drawn once more with everything released. Drivers without the extension only get the second part. Android tells an application in the foreground nothing since version 14, whose `onTrimMemory` only reports that it was hidden; the host answers that with `releaseTransientResources`.

Cross-compile and run the native and Vulkan GPU CTest suites on an Android device:

```sh
cmake -S . -B .build/android-arm64-debug \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_HOME/ndk/29.0.14206865/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 -DANDROID_STL=c++_static \
  -DBUILD_TESTING=ON -DCMAKE_BUILD_TYPE=Debug
cmake --build .build/android-arm64-debug -j 8
python3 Scripts/Android/run-native-tests.py .build/android-arm64-debug \
  --adb "$ANDROID_HOME/platform-tools/adb" --serial DEVICE_SERIAL
```

Elsewhere the backend builds with `-DLIGHTMORPH_VULKAN=ON` against the system's Vulkan headers, loader, and `glslc`, or the Vulkan SDK's. The host creates its window's `VkSurfaceKHR`: it passes the window system's extensions in `Device::Options::surfaceInstanceExtensions` and the surface to `WindowOutput::attachSurface`. Where the graphics card decodes videos, `Device` also asks for queues for that, and `Vulkan/VideoDecoding.h` hands the device to a decoder such as FFmpeg's, whose pictures a `VideoFrame` then gives back as a `DecodedPicture`. The GPU suites run from the build tree:

```sh
cmake -S . -B build/vulkan -DLIGHTMORPH_VULKAN=ON -DBUILD_TESTING=ON
cmake --build build/vulkan
ctest --test-dir build/vulkan --output-on-failure
```

See [Example/Android/README.md](../Example/Android/README.md) and [Tests/Vulkan/README.md](../Tests/Vulkan/README.md) for APK builds, validation layers, and standalone resource tests.

## WebGPU (Browser and Native Dawn)

- **Target**: `LightmorphWebGPU` (`Source/Platform/WebGPU`), coded against `webgpu.h` with embedded WGSL shaders generated by `Scripts/embed-shaders.py`.
- **Execution model**: Runs Core's general pass forms over explicit render/compute/copy encoders, a ring-buffered upload arena for uniforms and dynamic vertices, and lazy pipeline creation.
- **Browser build**: Uses Emscripten (`Scripts/fetch-emsdk.py`) with Dawn's `emdawnwebgpu` port (`Scripts/fetch-dawn.py`).
- **Native build (Dawn)**: Configure with `-DLIGHTMORPH_WEBGPU=ON` to build `LightmorphWebGPU` and its headless GPU test suite (`Tests/WebGPU`) against local Dawn binaries fetched into `External/`.

```sh
python3 Scripts/fetch-dawn.py
cmake -S . -B .build/webgpu-release -DCMAKE_BUILD_TYPE=Release -DLIGHTMORPH_WEBGPU=ON
cmake --build .build/webgpu-release
ctest --test-dir .build/webgpu-release --output-on-failure
```

## WebGL 2.0 (Browser Fallback)

- **Target**: `LightmorphWebGL` (`Source/Platform/WebGL`), using GLSL ES 3.00 (`#version 300 es`) shaders embedded by `Scripts/embed-shaders.py`.
- **Execution model**: Provides broad browser fallback when `navigator.gpu` is unavailable. Compute passes used by other backends (such as SDF generation, path rasterization, luminance reduction, and separable blur) execute as full-screen fragment passes over offscreen framebuffers with UBO-backed uniforms.

Build both WebGPU and WebGL 2 browser artifacts (pass `--backend webgl` to build WebGL 2 only):

```sh
python3 Scripts/fetch-emsdk.py
python3 Scripts/fetch-dawn.py        # required for WebGPU only
python3 Scripts/build-browser.py
```

See [Example/Web/README.md](../Example/Web/README.md) for serving and running the browser demo.
