/* What is on screen and where the scenery stands, by the names this port has for them.
 *
 * The records (a list's objects, a model as a mesh, a stage's scenery as one map) are
 * NicoEngine's Model 2 kit's: model2/scene and model2/world in the engine (docs/MODEL2_SCENE.md,
 * docs/MODEL2_WORLD.md there). Here is what this port's renderer adds to them, in the same
 * `scene`: gpu.h, the faces and objects as a graphics card takes them; motion.h, their motion
 * between two frames. */
#pragma once
#include "board_words.h"
#include "draw_list.h"
#include "mesh.h"
#include "scenery.h"
#include "world.h"

namespace scene { using namespace model2; }
namespace world = model2::world;
