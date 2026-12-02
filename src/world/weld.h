/* WORLD MAP, seams: a game's scenery is made of pieces placed one by one, and where two meet (a
 * wall's corner and the next wall's) their corners are not always the same point: a few
 * millimetres apart, and on a picture bigger than the board's own a line of what is behind shows
 * through the crack. With the whole world known the pieces are joined once, when it is built,
 * instead of in every picture.
 *
 * No game and no renderer here: points in the world's space in, the same points joined out. */
#pragma once
#include "world.h"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

namespace world {

/* Points nearer to each other than `gap` become one point, the middle of the places they were
 * at (a place many points share counts once). A group wider than `gap` on some axis is left as
 * it is: a row of near points is not one point.
 *
 * `shape`, when given, has each point's shape (the piece it is a corner of): two corners of one
 * shape never become one point (a thing thinner than the gap keeps its width; such a group is
 * left as it is). `apart`, when given, tells of two shapes that their corners are not to be
 * joined to each other (two dressings of one thing, in each other's place and never seen
 * together); a third shape next to both may still bring them to one point.
 *
 * Returns how many points moved */
size_t weld(std::vector<Vec3> &points, float gap, const std::vector<uint32_t> *shape = nullptr, const std::function<bool(uint32_t, uint32_t)> &apart = {});

}  // namespace world
