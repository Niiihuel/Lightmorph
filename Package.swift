// swift-tools-version: 6.0
// The swift-tools-version declares the minimum version of Swift required to build this package.

import PackageDescription

let package = Package(
    name: "Lightmorph",
    platforms: [
        .iOS(.v15),
        .macOS(.v12),
    ],
    products: [
        .library(name: "Lightmorph", targets: ["Lightmorph"]),
        .library(name: "LightmorphPlatform", targets: ["LightmorphPlatform"]),
        .library(name: "LightmorphCore", targets: ["LightmorphCore"]),
        .library(name: "Clipper2", targets: ["Clipper2"]),
    ],
    targets: [
        .target(
            name: "Lightmorph",
            dependencies: [
                "LightmorphPlatform",
            ],
            path: "Source/Lightmorph"
        ),
        .target(
            name: "Clipper2",
            path: "Source/Clipper2",
            exclude: ["LICENSE", "VERSION"],
            sources: ["src"],
            publicHeadersPath: "include"
        ),
        // The portable C++ core: scene model, geometry, precision and caching policy. No Apple headers.
        .target(
            name: "LightmorphCore",
            dependencies: ["Clipper2"],
            path: "Source/Core",
            exclude: ["RTree/LICENSE", "MaxRects/LICENSE"],
            publicHeadersPath: ".",
            cxxSettings: [
                .define("LIGHTMORPH_DEBUG", to: "1", .when(configuration: .debug)),
            ]
        ),
        // The Apple platform layer: Metal execution in `Metal/`, the Objective-C API in `include/`
        // and its bridge in `Bridge/`. Includes are spelled relative to `Source/Platform`.
        .target(
            name: "LightmorphPlatform",
            dependencies: ["LightmorphCore"],
            path: "Source/Platform",
            exclude: ["Vulkan", "Android", "Wayland", "WebGPU", "WebGL"],
            publicHeadersPath: "include",
            cSettings: [
                // C settings reach every C-family source, including the Objective-C bundle lookup.
                .headerSearchPath("."),
                .define("LIGHTMORPH_DEBUG", to: "1", .when(configuration: .debug)),
            ],
            linkerSettings: [
                .linkedFramework("CoreVideo"),
                .linkedFramework("IOSurface"),
                .linkedFramework("Metal"),
                .linkedFramework("QuartzCore"),
            ]
        ),
        .target(
            name: "LightmorphTestSupport",
            dependencies: ["LightmorphCore", "Clipper2"],
            path: "Tests/Support",
            publicHeadersPath: ".",
            cxxSettings: [
                .headerSearchPath(".."),
                .define("LIGHTMORPH_DEBUG", to: "1", .when(configuration: .debug)),
            ]
        ),
        .testTarget(
            name: "LightmorphPlatformTests",
            dependencies: ["LightmorphPlatform", "LightmorphCore", "Clipper2", "LightmorphTestSupport"],
            path: "Tests/PlatformTests",
            cxxSettings: [
                // Tests are Objective-C++ and reach the platform layer's private headers by their
                // root-relative names (`Bridge/…`, `Metal/…`).
                .headerSearchPath(".."),
                .headerSearchPath("../../Source/Platform"),
                .define("LIGHTMORPH_DEBUG", to: "1", .when(configuration: .debug)),
            ],
            linkerSettings: [
                .linkedFramework("Metal"),
                .linkedFramework("QuartzCore"),
            ]
        ),
    ],
    cxxLanguageStandard: .cxx20
)
