/* WORLD MAP: the box of a Sega Model 2 model (world.h), from its polygon data as the board's
 * geometrizer reads it (Model2Video::geo_parse_*): the first two points, then links (an
 * attribute word, a normal when the mode has normals, a point, and a fourth point for a quad or
 * three unused words for a triangle) until an attribute with neither (attr & 3 == 0).
 * Board-wide, not a game's. */
#pragma once
#include "world.h"
#include <cstddef>
#include <cstdint>

namespace world {

/* words: the polygon data (the polygon ROM, words of 32 bits as the board reads them); at: the
 * model's first word; normals: the geometrizer's mode has normals (modes 0 and 1). Points that
 * are no finite number, or farther than 1e5, are left out; past the data's end the box stops */
Box model2_box(const uint32_t *words, size_t count, size_t at, bool normals = true);

}  // namespace world
