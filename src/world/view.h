/* WORLD MAP: what of the world to draw this frame (world.h).
 *
 * The game draws its own list (the instances at this frame's key); the world adds the others
 * that the camera can see, one of each set of alternatives: none against one the game's list
 * has, else the one nearest in keys (the dressing of that place nearest in the ride). */
#pragma once
#include "world.h"
#include <vector>

namespace world {

/* The camera: the world into its space (looking along +z, x right, y up) and how wide it sees,
 * as the tangents of half its angles across and up */
struct Camera
{
  Pose to_camera;
  float tan_x = 1.f, tan_y = 0.75f;
  float near_z = 0.05f, far_z = 1e6f;

  /* whether any of the box can be in sight (false only when all of it is past one side) */
  bool sees(const Box &box) const;
};

struct SelectOptions
{
  int reach = -1;          /* only instances this many keys away or nearer (-1: any) */
  bool with_own = false;   /* the instances at the key too (the game draws those itself) */
  /* alternatives: none against one at the key, and one of the others. Off: all of them (a
   * picture that keeps the game's own where it shows and the others only where it does not, as
   * the sides of a wide one, can use another dressing's wider piece there) */
  bool alternatives = true;
};

/* The instances to draw at `key`, seen by `camera` (none: all), in rising order */
std::vector<int> select(const World &w, int key, const Camera *camera, const SelectOptions &options = {});

}  // namespace world
