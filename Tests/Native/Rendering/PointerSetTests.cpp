//
//  Created by niihuel on 2026/12/26.
//  Copyright (c) 2026 niihuel. All rights reserved.
//

#include "Rendering/PointerSet.h"
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <vector>

using lightmorph::rendering::PointerSet;

#include "Support/TestSupport.h"
using lightmorphtest::require;

static void holdsEveryObjectOnce() {
    const std::vector<int> objects(1000);
    PointerSet set;
    require(!set.contains(&objects[0]) && !set.contains(nullptr), "an empty set holds nothing");
    for (int frame = 0; frame < 3; ++frame) {
        for (size_t index = 0; index < objects.size(); index += 2) {
            require(set.insert(&objects[index]), "a new object is inserted");
            require(!set.insert(&objects[index]), "a held object is not");
        }
        for (size_t index = 0; index < objects.size(); ++index) {
            require(set.contains(&objects[index]) == (index % 2 == 0), "the set holds what was inserted, through every growth");
        }
        set.clear();
        require(!set.contains(&objects[0]), "a cleared set holds nothing");
    }
    // After a crowded frame, a frame of one object gives the storage back and still works.
    for (int frame = 0; frame < 3; ++frame) {
        require(set.insert(&objects[1]) && set.contains(&objects[1]) && !set.contains(&objects[0]), "a small frame follows");
        set.clear();
    }
}

int main() {
    try {
        holdsEveryObjectOnce();
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}
