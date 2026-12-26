//
//  Created by ktiays on 2026/9/13.
//  Copyright (c) 2026 ktiays. All rights reserved.
//

#pragma once

namespace lightmorph::bridge {

/// Routes engine diagnostics to the unified logging system (subsystem `io.github.niiihuel.Lightmorph`, one
/// category per diagnostic category). Idempotent; the Objective-C entry points call it.
void installSystemLogSink();

} // namespace lightmorph::bridge
