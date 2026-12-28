# Contributing to Lightmorph

Thank you for helping. Lightmorph is the engine of [Morphglass](https://github.com/Niiihuel/Morphglass), and both follow the same rules: read [Morphglass's guide](https://github.com/Niiihuel/Morphglass/blob/main/CONTRIBUTING.md) first, with what cannot go in and [how AI may be used](https://github.com/Niiihuel/Morphglass/blob/main/CONTRIBUTING.md#using-ai). You can write in **English or Spanish**.

What is particular to the engine:

- **A change to what is drawn** comes with pictures from before and after, and says on which backends you ran it: Metal, Vulkan, WebGPU or WebGL 2.
- **An optimization changes no pixel.** Give the numbers from before and after, how you measured them and on what device.
- **Run the checks** that the [README](README.md) explains:

  ```sh
  cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
  cmake --build build
  ctest --test-dir build --output-on-failure
  python3 Scripts/check-layout.py
  ```

- After changing a Metal type or shader, also run `swift test` on a Mac.
