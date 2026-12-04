/* The board's picture: what the Model 2 shows, in its own pixels. */
#pragma once

namespace screen {

constexpr int WIDTH = 496, HEIGHT = 384;     /* the visible area (MAME's screen) */
/* Wide screen: board pixels added at each side at most, a 32:9 picture's (SdlFront::wide) */
constexpr int WIDE_MARGIN = 420;
/* Scenery for a wide picture's sides that the game did not send for its 4:3 screen
 * (src/runtime/wide_scenery.cpp) comes between two NOP commands of the geometrizer's list with
 * these in their low bits: Model2Video keeps an object of it only if it shows nothing on the
 * 4:3 screen, or, once it has shown, at the sides only. Before each object, a NOP with
 * EXTRA_ID and the object's own number (EXTRA_ID_MASK) says which one it is, and EXTRA_WAS_OWN
 * that the game's own list had it the frame before (it has shown, too) */
constexpr unsigned EXTRA_BEGIN = 0x5ce01, EXTRA_END = 0x5ce00;
constexpr unsigned EXTRA_ID = 0x80000, EXTRA_WAS_OWN = 0x40000, EXTRA_ID_MASK = 0x3ffff;
/* WORLD MAP drawn by the renderer (SCENE DRAWN): no extra scenery is sent; a NOP with this where
 * it would begin, with the stretch of the ride the game's own list is of, after the camera's
 * matrix (the TGP's own, as a matrix write), and there the renderer adds the world's pieces to the
 * list itself (Model2Video::add_world_side) */
constexpr unsigned WORLD_SIDE = 0x5d000, WORLD_SIDE_KEY = 0xff;

}  // namespace screen
