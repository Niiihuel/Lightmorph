<div align="center">

# Lightmorph

**A layer-tree rendering engine in the style of Core Animation, in C++20.**

[![C++20](https://img.shields.io/badge/C%2B%2B-20-0088ff?logo=cplusplus&logoColor=white)](CMakeLists.txt)
[![Backends](https://img.shields.io/badge/backends-Metal%20%7C%20Vulkan%20%7C%20WebGPU%20%7C%20WebGL%202-6155f5)](Documentation/Backends.md)
[![MIT License](https://img.shields.io/github/license/Niiihuel/Lightmorph?color=34c759)](LICENSE)
[![Stars](https://img.shields.io/github/stars/Niiihuel/Lightmorph?style=flat&logo=github&color=ffcc00)](https://github.com/Niiihuel/Lightmorph/stargazers)
[![Sponsor](https://img.shields.io/badge/sponsor-%E2%9D%A4-ff2d55?logo=githubsponsors&logoColor=white)](https://github.com/sponsors/Niiihuel)

![Six scenes drawn by Lightmorph: Liquid Glass, a signed distance field, a backdrop blur, a 3D transform, shadows, and shape paths](Documentation/Images/Lightmorph.webp)

</div>

> [!WARNING]
> **Lightmorph is not stable until version 1.0.0.** It is under active development: until then any commit may change or remove parts of the API, and change how things are drawn, without a period of deprecation. Stay on one commit, as [Morphglass](https://github.com/Niiihuel/Morphglass) does, and try the next one before moving to it.

**Lightmorph** is a **Core Animation-style** cross-platform C++20 layer-tree rendering engine, bringing Core Animation's retained layer model, compositing semantics, filters, backdrops, portals, and shadows to **iOS, macOS, Android, Linux, and the Web**.

It draws every view of [Morphglass](https://github.com/Niiihuel/Morphglass), and works as well on its own in any GPU-rendered application:

- **A layer tree you already know**: transforms with perspective, continuous corners, masks, group opacity, compositing modes, portals, gradients, and shadows, with Core Animation's semantics.
- **Liquid Glass, blurs & vibrancy**: backdrops that capture what is behind them, variable blurs, refraction, color filters, and signed distance fields that melt into each other.
- **Only what changed is drawn**: damage-bounded redraw, shared content atlases, cached subtrees, and an optional render thread. Composition happens inside the application's process, with no display server in between.
- **One core, four backends**: `LightmorphCore` is a portable C++20 library with no OS or graphics API dependencies. It decides what each frame draws, and a backend executes it on **Metal** (iOS and macOS), **Vulkan** (Android and Linux), **WebGPU** (browsers and native Dawn), or **WebGL 2.0** (browsers).

## Getting started

### Apple platforms (Swift Package Manager)

Requirements: Swift 6.0, C++20, iOS 15+ or macOS 12+, and a Metal-capable device.

Add the package to `Package.swift`:

```swift
dependencies: [
    .package(url: "https://github.com/Niiihuel/Lightmorph.git", branch: "main"),
]
```

Depend on `Lightmorph` for the Swift host types (`HostView`, `SurfaceOutput`) and re-exported Apple API, `LightmorphPlatform` for the Objective-C API alone, or `LightmorphCore` for the portable C++ library without Apple framework dependencies:

```swift
.product(name: "Lightmorph", package: "Lightmorph")
```

Basic usage with `HostView`:

```swift
import Lightmorph

let root = Lightmorph.Layer()

let image = Lightmorph.Layer()
image.frame = CGRect(x: 24, y: 24, width: 240, height: 160)
image.content = LayerImageContent(cgImage: cgImage)
image.contentGravity = .resizeAspect
image.cornerRadius = 16
image.cornerCurve = .continuous
image.clipToBounds = true
root.addSublayer(image)

let blur = BlurFilter()
blur.radius = 12

let overlay = BackdropLayer()
overlay.frame = CGRect(x: 48, y: 96, width: 192, height: 72)
overlay.cornerRadius = 14
overlay.clipToBounds = true
overlay.filters = [blur]
root.addSublayer(overlay)

let host = HostView(layer: root)
host.frame = canvasBounds
```

`HostView` sizes the root layer to its bounds, tracks the display backing scale (or `overrideRenderScale`), and presents frames via `SurfaceOutput`. For headless or custom targets, attach a `LayerRenderer` to a custom `RenderOutput` and call `renderIfNeeded()`.

All Objective-C/Swift layer mutations run on the main thread; `LayerRenderer` coalesces property updates into one frame per run-loop turn.

### Portable C++ core (CMake)

Requirements: CMake 3.20+ and a C++20 compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
```

This builds `LightmorphCore` and runs the portable native test suite (`Tests/Native`) with no graphics SDK dependency.

#### An app to release

An app that draws one frame and sleeps until the next runs mostly code that has left the caches, so where that code lies in the program counts for more than how many instructions it takes. Build the app and Lightmorph together with Clang, link-time optimization and a profile of the app in use:

```sh
# 1. A build that records which code runs. Use it for a while, and quit it: it writes its profile on exit.
cmake -S . -B build-record -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS="-fprofile-generate" -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld"
LLVM_PROFILE_FILE="$PWD/app-%p.profraw" ./build-record/YourApp
llvm-profdata merge -o app.profdata app-*.profraw
# 2. The build to release. Start from an empty folder when the profile changes.
cmake -S . -B build-release -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=clang++ \
    -DCMAKE_CXX_FLAGS="-fprofile-use=$PWD/app.profdata -flto=thin -ffunction-sections -fdata-sections" \
    -DCMAKE_EXE_LINKER_FLAGS="-fuse-ld=lld -flto=thin -Wl,--gc-sections -Wl,--icf=safe -Wl,-z,keep-text-section-prefix"
```

### Android (Vulkan)

The Android build compiles `LightmorphCore`, `LightmorphVulkan`, `LightmorphAndroid`, the native/GPU CTest suites, and the Android example app using CMake and the Android NDK (29+). See [Example/Android/README.md](Example/Android/README.md) and [Documentation/Backends.md](Documentation/Backends.md) for toolchain versions, Gradle commands, and Android test execution.

### Web (WebGPU and WebGL 2.0)

Browser builds use pinned Emscripten (and Dawn / `emdawnwebgpu` for WebGPU) fetched locally into `External/`:

```sh
python3 Scripts/fetch-emsdk.py
python3 Scripts/fetch-dawn.py        # required for WebGPU only
python3 Scripts/build-browser.py     # builds WebGPU and WebGL 2 (--backend webgl for WebGL 2 only)
```

For native WebGPU builds and GPU tests via Dawn, configure CMake with `-DLIGHTMORPH_WEBGPU=ON`. See [Example/Web/README.md](Example/Web/README.md) and [Documentation/Backends.md](Documentation/Backends.md) for details.

## Capabilities

### Layer tree and geometry

`Layer` is the scene graph node and supports:

- Geometry and transforms: `frame`, `bounds`, `position`, `anchorPoint`, 3D `transform` (planar flattening with perspective projection), `MeshTransform`, and `flipsHorizontalAxis`.
- Appearance and clipping: `backgroundColor`, group `opacity`, circular and continuous `cornerRadii` (uniform or per-corner), fractional `clipToBounds`, `contentGravity`, `minificationFilter` / `magnificationFilter`, and per-edge antialiasing (`allowsEdgeAntialiasing`, `edgeAntialiasingMask`).
- Composition and masking: `compositingMode` (`sourceOver`, `destinationOut`, `destinationIn`, `multiply`), `allowsGroupBlending`, `isolatesCompositing`, and `mask` / `invertsMask`.
- Weak-source property synchronization via `match(_:from:)` without introducing animation state.

### Specialized layers and contents

- `ShapeLayer` and `Path`: Engine-owned vector paths (lines, quadratic and cubic Bézier curves) with exact pixel-area coverage fills and strokes, plus polygonal boolean operations (`union`, `intersection`, `difference`, `symmetricDifference`, `simplified`, `strokedOutline`).
- `GradientLayer`: Axial, radial, and conic gradients with stop locations, cubic Bézier segment curves, premultiplied interpolation, and dithering.
- `BackdropLayer`: Captures rendered content beneath the layer, with named capture groups (`groupName`), downscaled captures (`scale`), `marginWidth`, rate-limited recaptures, and optional average-luminance tracking (`tracksLuma`).
- `PortalLayer` and `LayerOutput`: `PortalLayer` replays a source subtree in destination coordinates (including destination backdrop capture); `LayerOutput` and `LayerOutputContent` share live or manually captured layer rasters across consumers.
- `SDFLayer` and `SDFElementLayer`: Bounds-based rounded-rectangle signed distance fields with smooth union, subtraction, Gaussian field blur, and field effects (`SDFOutputEffect`, `SDFVisualizationEffect`, `SDFGlassDisplacementEffect`, `SDFKeyFillHighlightEffect`).
- Content sources: `ImageContent` (`LayerImageContent` on Apple platforms, for scale-aware image rasters), `InterpolatedContent` (blending two images at a caller-supplied fraction), `EncodedContent` (`LayerEncodedContent`, for direct client GPU drawing integrated into Lightmorph's pass schedule), and custom `LayerContent` implementations.

### Shadows and filters

- Ordinary layer shadows (`shadowColor`, `shadowOpacity`, `shadowOffset`, `shadowRadius`, `shadowPath`, `shadowPathIsBounds`, `invertsShadow`, `punchoutShadow`) covering analytic rounded-rectangle shadows, path-mask shadows, and layer-alpha image shadows.
- Built-in filters:
  - Blur: `BlurFilter`, `VariableBlurFilter`
  - Color and alpha: `ColorMatrixFilter`, `VibrantColorMatrixFilter`, `ColorAddFilter`, `ColorBrightnessFilter`, `MultiplyColorFilter`, `LuminanceCurveMapFilter`, `OpacityPairFilter`, `AlphaThresholdFilter`, `AlphaSmoothThresholdFilter`
  - Distortion and optical effects: `DisplacementMapFilter`, `ChromaticAberrationFilter`, `LuminanceColorMapFilter`, `GlassBackgroundFilter`, `GlassForegroundFilter`
- Custom filters via the `Filter` protocol on Apple platforms or runtime-registered backend pass factories.

### Frame execution

- Scene commits and an optional dedicated render thread alongside synchronous main-thread rendering.
- Damage-bounded incremental redraw against a retained frame target and retained backdrop group buffers.
- Shared content atlases with incremental MaxRects placement, pooled transient surfaces with mid-frame recycling, and static-subtree raster caching.

## Architecture

| Target | Location | Responsibility |
| --- | --- | --- |
| `LightmorphCore` | `Source/Core` | Scene graph, vector paths, geometry, content-atlas layout, surface/cache policy, damage tracking, and frame pass scheduling |
| `LightmorphPlatform` | `Source/Platform/Metal`, `Bridge`, `include` | Metal backend and Objective-C API for iOS and macOS |
| `Lightmorph` | `Source/Lightmorph` | Swift re-export of `LightmorphPlatform`, `HostView` (`UIView` / `NSView`), and triple-buffered `IOSurface` presentation (`SurfaceOutput`) |
| `LightmorphVulkan` / `LightmorphAndroid` | `Source/Platform/Vulkan`, `Source/Platform/Android` | Vulkan 1.0 backend (`LightmorphVulkanResources` + executor) and Android swapchain, pre-rotation, and bitmap services |
| `LightmorphWebGPU` | `Source/Platform/WebGPU` | WebGPU backend coded against `webgpu.h` (Emscripten `emdawnwebgpu` in the browser, Dawn natively) |
| `LightmorphWebGL` | `Source/Platform/WebGL` | WebGL 2.0 (`#version 300 es`) browser backend via Emscripten for environments without WebGPU |

Core owns all rendering policy and produces a backend-neutral frame description and pass schedule. Each backend executes those passes using the capabilities available on its target GPU, falling back to general multi-pass forms when features such as programmable blending or image blocks are unavailable.

Lightmorph intentionally omits an implicit animation engine and presentation-tree layer. Every layer renders the exact values committed to it, leaving animation timing and interpolation to the host framework.

## Examples and verification

- [Example/Apple](Example/Apple/README.md): Interactive macOS AppKit rendering lab exercising layers, filters, SDFs, glass materials, portals, outputs, and custom extensions.
- [Example/Android](Example/Android/README.md): Android Vulkan gallery application and native/GPU CTest runner.
- [Example/Web](Example/Web/README.md): Browser demo supporting both WebGPU and WebGL 2.0 backends.

Repository checks:

```sh
python3 Scripts/check-layout.py
swift test                           # requires a Metal-capable Mac; set MTL_DEBUG_LAYER=1 for GPU validation
```

## Documentation

- [Architecture](Documentation/Architecture.md): module boundaries, scene commit and threading, frame construction, pass scheduling, caching, and glass/SDF pipeline
- [Backends and building](Documentation/Backends.md): Metal, CMake core, Android Vulkan, WebGPU (browser and native Dawn), and WebGL 2 setup

## Third-party components

- [Clipper2](https://github.com/AngusJohnson/Clipper2) (`Source/Clipper2`), Boost Software License 1.0
- [RTree](https://github.com/nushoin/RTree) (`Source/Core/RTree`), Public Domain / MIT License
- MaxRects bin packing by Jukka Jylänki (`Source/Core/MaxRects`), Public Domain

See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for full license texts.

## Support

If Lightmorph is useful to you, a star helps others find it, and [a sponsorship](https://github.com/sponsors/Niiihuel) helps me keep working on it.

## Star history

<a href="https://www.star-history.com/?repos=Niiihuel%2FLightmorph&type=date&legend=top-left">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/chart?repos=Niiihuel%2FLightmorph&type=date&legend=top-left&theme=dark">
    <img alt="Lightmorph's stars over time" src="https://api.star-history.com/chart?repos=Niiihuel%2FLightmorph&type=date&legend=top-left" width="640">
  </picture>
</a>

## License

Lightmorph is released under the [MIT License](LICENSE). [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) credits the work it builds on.
