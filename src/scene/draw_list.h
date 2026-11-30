/* SCENE: a frame as a list of instances.
 *
 * What a game hands the board each frame is, object by object, a model, the matrix that places
 * it before the camera, the light and the lens (focus) to draw it with. The board's geometrizer
 * turns that at once into placed, lit polygons, and the model and its matrix are gone. Here
 * they are kept: the frame as a renderer of today takes it, a short list of instances (which
 * mesh, where, lit how) and not thousands of polygons already placed.
 *
 * Plain structs with the board's own numbers, no game and no renderer in them. */
#pragma once
#include <cstdint>
#include <vector>

namespace scene {

/* The light of one of the board's 32 texture settings */
struct Shade
{
  float diffuse = 0.f, ambient = 0.f;
  uint32_t specular_control = 0;
  float specular_scale = 0.f;
};

/* What a game sets now and then and many instances share */
struct Setup
{
  Shade shade[32];
  float lod[32] = {};   /* texture detail factors */
};

/* One of the board's windows: a part of the screen with its own centres (vanishing points).
 * A game opens them one after another in its list, and the later ones are drawn over the
 * earlier */
struct Window
{
  int16_t viewport[4] = {0, 0, 0, 0};   /* first x, first y, last x, last y, as the rasterizer has them (VC2: a wide picture's sides added) */
  int16_t center[4][2] = {};            /* x, y of each */
};

struct Instance
{
  uint32_t model = 0;            /* the model's address as the game gave it (bit 23: polygon ROM; bit 24 or neither: the board's RAM) */
  uint32_t links = 0;            /* no more of its polygons than this */
  uint32_t texture_points = 0;   /* where its polygons' texture corners begin (bit 23: the board's RAM, else the texture ROM) */
  uint32_t texture_headers = 0;  /* and their texture headers */
  uint32_t command = 0;          /* the word the object begins with for the rasterizer */
  float matrix[12] = {};         /* model to camera as the board has it: p' = (m0 m3 m6 | m1 m4 m7 | m2 m5 m8) p + (m9 m10 m11) */
  float scale = 1.f;             /* the whole matrix drawn this much smaller, 1 but for a game's own fix (VC2: HELICOPTER IN FRONT) */
  float light[3] = {};           /* towards the light, in the camera's space */
  float focus[2] = {};           /* the lens: x and y of the placed point times these */
  float lod = 0.f;               /* texture detail by distance */
  uint32_t setup = 0;            /* DrawList::setups */
  uint8_t mode = 0;              /* bit 0: with specular light; bit 1: the normals worked out from the corners, not the model's */
  uint8_t window = 0;            /* DrawList::windows */
  uint8_t center = 0;            /* which of the window's centres */
  bool reverse = false;
  int32_t depth_adjust = 0;      /* the board's sort setting (zsort mode) */
  float depth_before = 0.f;      /* the sort depth of the last polygon before it: one of its own may take it ("as the polygon before") */
  uint32_t tag = 0;              /* the game's own word for it; VC2: 0 the game's list, else the wide screen's side scenery */
  uint32_t first_polygon = 0, polygons = 0;   /* what the board's path made of it (while both paths are there) */

  bool in_rom() const { return (model & 0x01800000) == 0x00800000; }
};

struct DrawList
{
  std::vector<Instance> instances;
  std::vector<Setup> setups;
  std::vector<Window> windows;   /* the first: the one left open by the list before */
  uint32_t loose_polygons = 0;   /* polygons the game sent with no model (already placed) */

  void clear() { instances.clear(), setups.clear(), windows.clear(), loose_polygons = 0; }
};

}  // namespace scene
