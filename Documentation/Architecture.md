# Architecture

Lightmorph separates rendering policy from GPU execution so the same scene semantics, pass scheduling, and resource policies run across Metal, Vulkan, WebGPU, and WebGL 2.

## Module Boundaries

- **`LightmorphCore` (`Source/Core`)**: Portable C++20 engine with no OS or graphics API dependencies. Owns the retained layer tree (`Layer`, `ShapeLayer`, `GradientLayer`, `BackdropLayer`, `PortalLayer`, `LayerOutput`, `SDFLayer`, `SDFElementLayer`), vector paths and boolean operations (`Path`), filter/content models, incremental scene snapshots (`SceneSnapshot`), damage tracking, content-atlas allocation (`ContentAtlases`), raster/SDF/shadow caching, and backend-neutral frame construction (`FrameBuilder`, `FrameRecorder`, `FrameSchedule`).
- **`LightmorphPlatform` (`Source/Platform/Metal`, `Bridge`, `include`)**: Metal backend and Objective-C API for iOS and macOS.
- **`Lightmorph` (`Source/Lightmorph`)**: Swift module re-exporting `LightmorphPlatform` with `HostView` (`UIView` / `NSView`) and triple-buffered `IOSurface` presentation (`SurfaceOutput`).
- **`LightmorphVulkan` / `LightmorphAndroid` (`Source/Platform/Vulkan`, `Source/Platform/Android`)**: Vulkan 1.0 backend (`LightmorphVulkanResources` + executor) and Android swapchain, pre-rotation, and bitmap integration.
- **`LightmorphWebGPU` (`Source/Platform/WebGPU`)**: WebGPU backend targeting `webgpu.h` (Emscripten `emdawnwebgpu` in browsers and Dawn natively).
- **`LightmorphWebGL` (`Source/Platform/WebGL`)**: WebGL 2.0 (`#version 300 es`) browser backend via Emscripten.

Lightmorph does not implement an implicit animation engine or presentation tree. Each frame renders the exact committed values on every layer; higher-level frameworks (such as Morphglass) drive animation and commit per-frame values.

## Scene Commit and Threading

All Objective-C/Swift and C++ layer mutations happen on the owning main thread. `LayerRenderer` supports two threading modes:

- **Main-thread rendering**: `FrameBuilder` inspects the live layer tree directly on the owning thread and encodes the GPU frame inline.
- **Dedicated render thread**: On commit, the owning thread publishes an immutable `SceneCommit` delta carrying changed layer state, immutable image pixels, and copyable filter/content snapshots. A background render thread applies commits to its render-side scene and encodes frames asynchronously without blocking input or layout. `metal::RenderThread` and `vulkan::RenderThread` share one contract: the thread owns the renderer, its output and the device; commits that it has not taken yet are merged; and what it learns (preparation states, measured backdrops) goes back to the owning thread through `processNotifications`. Vulkan's waits for the window's image before it takes the commit, so a frame always shows the newest one.
- **Frame pacing (Vulkan)**: Where the host knows the refresh that a frame is for (Android), `RenderThread::commitIfNeeded` carries it to `WindowOutput::present`, and `VK_GOOGLE_display_timing` holds an image that is drawn early until that refresh. Android drops a timed image that comes late, so `PresentationPacer` gives them all one more refresh after a late one, by the system's deadline or by what the display reports, and takes it back in a pause once they no longer need it. It limits no frame rate.
- **Pacing by the host (Wayland)**: `wayland::FramePacer` hears from the compositor when the next frame is due. With its `due` callback the answers arrive on the display's own queue, so the thread that receives the window's input learns of them in the same wait, while the render thread draws and calls everything else of the pacer. Each answer names its frame, so a host can see that one took two refreshes and begin the next without waiting. A window that changes size does so on the owning thread before the render thread knows: `WindowOutput::announceSize`, from any thread, keeps frames of the old size from being presented until `resize` runs.

Custom contents or filters that cannot produce an immutable snapshot stay confined to main-thread rendering.

An image's source is rasterized by the thread that renders, when a frame first draws it. A source that only its own thread may rasterize (`ImageSource::rasterizesOnOwningThread`) is rasterized whole into the commit instead, in sight or not: that time belongs to the main thread, its pixels stay in memory, and an image too large for one raster is not drawn. Morphglass's text draws on any thread for this reason.

A photo is often shown much smaller than it is, and its raster takes most of a page's memory. A source that says so (`ImageSource::drawsHalved`) is drawn from a raster whose sides are halved while a pixel is left for each one it is shown over, and each of its pixels is the mean of those it stands for. The default makes it from the whole raster; a decoder that can skip pixels overrides `rasterizeHalved`. The raster depends only on the size the photo is shown at, not on what was drawn before, so that a partial redraw matches the pixels around it.

Making those pixels can take longer than a frame, so each frame tells the source of every image that no atlas holds yet, and that shows or is less than a window away from showing, how many times it will be halved (`ImageSource::willRasterizeHalved`). The renderer knows the size because it has the transform of every layer, hidden or outside the window too; one that is turned is not announced. The source may decode it on a thread of its own. An image is announced once for each size until an atlas has it.

## Frame Construction and Scheduling

Each frame moves through four stages owned by `LightmorphCore`:

1. **Incremental scene preparation (`SceneSnapshot`)**: Updates only modified subtrees, resolves weak-source property matching (`match(_:from:)`), portal replays, layer-output dependencies, backdrop group membership, occlusion culling, and subtree raster-cache eligibility.
2. **Resource preparation (`FrameBuilder`, `ContentAtlases`, caches)**: Admits small, stable contents (such as rasterized `ShapeLayer` paths) into shared MaxRects-packed atlases; routes large or standalone textures separately; gives a texture only to what the frame draws, and keeps at most two windows' worth of pixels of what has left the window; maintains bounded transient texture pools and LRU raster/SDF/shadow caches under `ResourceBudget`.
3. **Pass recording (`FrameRecorder`)**: Walks the scene in painter's order, recording composite draws, rounded-corner masks, 3D planar projections, mesh transforms, backdrop captures, filter chains (separable Gaussian and variable blurs, color matrices, vibrancy, alpha thresholds, displacement, glass refraction/dispersion), SDF evaluation, and shadows into a backend-neutral `FrameDescription`.
4. **Scheduling (`FrameSchedule`)**: Resolves resource lifetimes, read/write dependencies, pass ordering, and per-pass resource transitions (such as Vulkan image layout/access barriers or WebGPU usage transitions) before presenting the final frame target.

## Offscreen Surfaces

A group that is drawn offscreen takes a texture for the part of it that can reach the window, not for the whole layer (`FrameBuilder::offscreenRaster`): what its target shows, and as far around it as its filters read. A layer that filters read, such as a displacement map or the mask of a variable blur, is cut to where its readers draw, so it is decided after them even where it comes before them in the tree. The window and the clips that hold it together with its readers do not cut it (`FrameBuilder::sourceClip`): they cut what the readers draw at the end, and a filter that follows takes in pixels from beyond them. One that takes less than half of the raster cache stays whole, since it is then drawn once and not at every step of a scroll. An axial gradient that only variable blurs read, straight along an axis, is drawn as a strip of one pixel across it, which they stretch back (`FrameBuilder::stripOfMask`). A cut texture keeps the pixel grid of the whole one, and starts and ends on steps of it, so that coordinates, dither and texture sizes stay while a layer scrolls.

The raster cache may hold two windows' worth of pixels, and 32 MiB at least (`RasterCache::setFrameBytes`), so that a group as large as the window is drawn once while it is still. What a filter has read goes back to the pool at once, for the passes that follow.

Drawn whole are what a `LayerOutput` publishes, a group that holds a backdrop, a projected or meshed layer, and the sources of a filter that does not promise to read them in place (`Filter::readsSourcesInPlace`).

A variable blur's levels fill a part of a surface that may be larger (`VariableBlurChain::fillsPart`), so that the pool gives the same one again while the blur's region grows or moves. Every level repeats its edge for two texels past the part, which is as far as the next one reads, so nothing that the surface held before enters. The first level is half of the blurred image, not a copy of it: the pixels that are blurred by less read the image itself (`VariableBlurChain::skipsBaseLevel`). Metal still copies it, and so does an image with an odd side, which does not halve exactly. The levels after the one whose sides no longer halve exactly go in a small surface of their own size. `VulkanVariableBlurTests`, `WebGPUVariableBlurTests` and the WebGL tests compare it with a surface of the blur's own size. Other mipmapped surfaces, whose levels the hardware makes or the glass mirrors at the edge, have their exact size.

## Damage and Retention

When a backend supplies a retained frame target, `FrameBuilder` tracks dirty regions across frames and restricts redraws to the damaged area expanded by filter/backdrop reach. Backdrop groups similarly retain their captured and filtered buffers across frames when nothing beneath them changed.

A partial redraw has to give the pixels of a whole one, and the shaders take the width of an antialiased edge from `fwidth`, whose value belongs to a quad of 2 x 2 pixels of the target. A gradient's dither is a tile of 32 x 32 pixels of the target. A surface whose origin follows what is drawn (the damage, or the drawn sublayers of a projected group) therefore starts on a step of the quads, or of the tile where it holds a gradient (`FrameBuilder::surfaceStep`), so that both fall on the same pixels in every frame. Pixels that are moved instead of drawn (`SceneSnapshot::frameMove`) are the exception: they keep the dither that they were drawn with. It is noise of zero mean, about a level for each gradient, so where its tile lies cannot be seen, while drawing the gradients of a list again at each step of a scroll takes up to 2.9 times the time of the GPU and three times that of the CPU (`VulkanFrameBenchmark tiles` and `page`). `VulkanDamageTests` therefore compares a scene that moved pixels, and differs, once more without dither. A transformed group that a trilinear filter minifies is read through mip levels, made from all of it, and is damaged and drawn whole (`SceneNode::readsMipLevels`). `VulkanDamageTests [first seed] [scenes] [step between seeds]` compares both redraws on random scenes; run it on more than one driver, since each rounds differently.

## Glass and Signed Distance Field Pipeline

`SDFLayer` evaluates signed distance fields from bounds-based `SDFElementLayer` children using smooth union or subtraction and optional Gaussian field blur. Consumers attach an effect directly to `SDFLayer.effect`:

- `SDFOutputEffect` publishes the distance/normal field for `GlassBackgroundFilter`, `GlassForegroundFilter`, or `SDFGlassDisplacementEffect`.
- `SDFKeyFillHighlightEffect` renders directional rim lighting derived from field gradients.
- `SDFVisualizationEffect` renders distance isolines or surface normals for inspection.

`GlassBackgroundFilter` combines inner/outer edge refraction, multi-knot layered blur, face luminance transfer and tinting, color bleed, and gradient ovalization over either a backdrop capture or a layer's own raster. `GlassForegroundFilter` adds chromatic dispersion and edge-attenuated refraction.
