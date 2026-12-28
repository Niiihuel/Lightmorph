//
//  Created by niihuel on 2026/12/28.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#pragma once

namespace lightmorph {

/// Holds the product of two 64-bit coordinates. A 32-bit target has no `__int128`; Clang, the compiler of those
/// that the engine runs on, has this one everywhere.
#ifdef __SIZEOF_INT128__
using Int128 = __int128;
#else
using Int128 = _BitInt(128);
#endif

} // namespace lightmorph
