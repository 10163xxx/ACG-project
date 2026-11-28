#pragma once

#include <string>

#include "geometry/hittable_list.h"

// Loads an OBJ file as a renderable object list.
HittableList make_obj_scene(const std::string& obj_path);
