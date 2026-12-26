//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#import "PlatformTests/LightmorphTestSupport.h"
#import "include/LightmorphBlurFilter.h"
#import "include/LightmorphSDFLayer.h"
#include "Diagnostics/Diagnostics.h"
#include <string>
#include <vector>

/// The diagnostics facility as the platform layer uses it: recoverable failures reach the
/// installed sink once per condition.
@interface LightmorphDiagnosticsTests : XCTestCase
@end

@implementation LightmorphDiagnosticsTests

// A blur on a distance field is a recoverable failure: one error report, not one per frame.
- (void)testFieldInputToBlurReportsOneErrorThroughTheSink {
    LIGHTMORPH_REQUIRE_METAL();
    std::vector<std::string> captured;
    lightmorph::ScopedDiagnosticSink sink([&](const lightmorph::Diagnostic &diagnostic) {
        if (diagnostic.level == lightmorph::DiagnosticLevel::Error) {
            captured.push_back(std::string(diagnostic.category) + ": " + std::string(diagnostic.message));
        }
    });
    LightmorphLayer *root = [LightmorphLayer new];
    root.frame = CGRectMake(0, 0, 64, 64);
    LightmorphSDFLayer *field = [LightmorphSDFLayer new];
    field.frame = CGRectMake(8, 8, 48, 48);
    field.effect = [LightmorphSDFOutputEffect new];
    [field addSublayer:LightmorphMakeSDFElement(CGRectMake(8, 8, 32, 32), 4, LightmorphCornerCurveCircular)];
    field.filters = @[ [LightmorphBlurFilter new] ];
    [root addSublayer:field];
    LightmorphTestHarness *harness = [LightmorphTestHarness harnessWithLayer:root renderScale:1];
    [harness render];
    [harness render];
    XCTAssertEqual(captured.size(), 1u);
    if (!captured.empty()) {
        XCTAssertTrue(captured.front().find("BlurFilter: requires a color input") != std::string::npos, @"%s", captured.front().c_str());
    }
}

@end
