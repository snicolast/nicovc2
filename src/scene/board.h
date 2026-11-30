/* SCENE: what the board makes of an instance.
 *
 * The words the board's geometrizer hands its rasterizer for one object (the object's first
 * three words, the strip's two first points, then each polygon's attributes, light, texture
 * detail and its own points, all placed by the matrix and through the lens), worked out from a
 * mesh and an instance alone: each point placed once, each face lit from its normal. It is the
 * board's arithmetic step by step, so with the game's own light the words are the board's bit
 * for bit. That is the proof that a mesh and an instance hold all the board had, and it is
 * what a shader has to do. Board-wide, not a game's. */
#pragma once
#include "draw_list.h"
#include "mesh.h"
#include <array>
#include <cstdint>
#include <vector>

namespace scene {

struct BoardWords
{
  std::vector<uint32_t> words;
  std::vector<uint32_t> lights;                 /* which of `words` hold a polygon's light (bits 15 to 22; bit 23: seen from behind) */
  std::vector<std::array<float, 3>> placed;     /* the mesh's points before the camera (not yet through the lens) */
};

void board_words(const Mesh &mesh, const Instance &in, const Setup &setup, BoardWords &out);

}  // namespace scene
