#pragma once

#include "geometry/hittable_list.h"

// Assembles the greenhouse conservatory scene. Implemented in
// greenhouse_scene.cpp; the geometry builders are internal to it.
HittableList make_greenhouse_scene();
