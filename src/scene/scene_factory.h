#pragma once

#include "scene/render_config.h"

// Builds the render setup (scene geometry, camera, lights, output
// paths) for a requested scene. Implemented in scene_factory.cpp.
RenderSetup make_render_setup(const SceneRequest& request);
