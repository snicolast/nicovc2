/* SCENE: meshes and instances as a graphics card takes them.
 *
 * The board's path places and lights every polygon on the CPU and hands the card finished
 * triangles. Here the card gets what a renderer of today gives it: each model's faces once
 * (GpuFace: corners in the model's own space, normal, what it is painted with), and each frame
 * a short list of objects (GpuInstance: which faces, the matrix, the light, the lens, the
 * window). A vertex shader does the rest, the board's arithmetic (the kit's board_words.h) step by step.
 *
 * Plain records of 16-byte fields (std430 as they are), no renderer and no game in them. */
#pragma once
#include "kit.h"
#include <cstdint>
#include <tuple>
#include <vector>

namespace scene {

/* Where the board keeps what a model's polygons are painted with. An object names two
 * addresses, its texture corners' and its texture headers', and the rasterizer goes on from
 * them polygon by polygon: 2 words a corner, and after each polygon as many headers (4 words
 * each) forward or back as its attribute says. Bit 23 of an address: the rasterizer's own RAM
 * (which a game may write between two objects), else the texture ROM */
struct TextureWords
{
  const uint16_t *rom = nullptr;
  uint32_t rom_mask = 0;
  const uint16_t *ram = nullptr;   /* 0x10000 words */
  uint16_t at(uint32_t address) const { return address & 0x800000 ? ram[address & 0xffff] : rom[address & rom_mask]; }
};

struct GpuFace   /* 144 bytes */
{
  float corner[4][4];    /* x, y, z in the model's space, in the board's order (Face::v); a triangle's fourth is its third */
  float normal[4];       /* x, y, z as the model has it */
  int32_t header[4];     /* its texture header's four words */
  int32_t uv[4][2];      /* each corner's place in its texture: u, v (13.3 fixed point) */
  int32_t attr;          /* the board's attribute word */
  /* the face of this mesh whose depth it has for the board's sort: itself, or (attribute
   * bits 10-11 zero: "as the polygon before") the nearest one before it that has its own;
   * -1: none in the mesh, the last polygon's of the object before */
  int32_t depth_from;
  int32_t tag;           /* the renderer's own (VC2: the HD HUD's replacement of its texture) */
  int32_t flags;
  static constexpr int32_t U_EVEN = 1, V_EVEN = 2;   /* textured, with the same u (v) at every corner */
};

struct GpuInstance   /* 336 bytes */
{
  /* the matrix by columns, the scale in it: (m0 m1 m2) (m3 m4 m5) (m6 m7 m8) (m9 m10 m11);
   * their fourth numbers: the lens's x and y, the texture detail by distance, and what the
   * model's normals are multiplied by (1 but for a scale) */
  float matrix[4][4];
  float light[4];        /* towards the light; [3]: the depth the rasterizer had before this object (GpuFace::depth_from -1) */
  float flash[4];        /* VC2 STEADY LIGHT: a second light the first only adds to; [3] 1: there is one */
  int32_t first_face, faces, setup, mode;
  int32_t window;        /* the board draws a later window's objects over all of an earlier one's */
  int32_t flags;
  int32_t depth_adjust;  /* the board's sort setting */
  int32_t faces_before;  /* the faces of the objects before it in its window: among polygons of one sort depth the later one is in front */
  int32_t viewport[4];   /* the picture's pixels its window lets through: first x, last x, first y, last y */
  float centre[2];       /* where a point straight ahead falls, in the picture's pixels */
  float view_focus[2];   /* the lens for what is measured in the camera's space */
  int32_t band[2];       /* VC2 wide screen: no pixel of it from this x to this one (band[1] < band[0]: none) */
  int32_t face_cast;     /* VC2 SUN shadows: 1 + where in the frame's numbers each of its faces' share of its shadow is (0: every face casts it whole) */
  /* REAL DEPTH between pieces: the depth group (see scene.vert) of the last polygon before this
   * object, which its first faces are in if they have its depth ("as the polygon before"); 0: none */
  int32_t group_before;
  static constexpr int32_t GROUPS = 16384;   /* (scene.vert's) a group: (the object's place in the list + 1) * GROUPS + its face's depth_from + 1 */
  /* the four planes through the eye the board cuts a polygon by, its window's left, right, top
   * and bottom: each one's normal, x (the first two) or y, and z (the corners through the lens) */
  float side[4];
  float side_z[4];
  /* its motion between two frames (VC2: MOTION SMOOTH, STEADY COCKPIT). Each a matrix by rows, x
   * and y through the lens and z, of 4: the model's point's x, y, z and 1. BETWEEN: a corner is
   * drawn a part of the way from `was` of its point to where it is now. STEADY: from `was` of it
   * to `to` of it, whatever the part (at the frame's own moment, all the way) */
  float was[3][4];
  float to[3][4];
  float view_focus_was[2];   /* view_focus of the frame before (0: not known) */
  float motion;              /* NOW, BETWEEN, STEADY or SHADOW_BETWEEN */
  float cast;                /* VC2 SUN shadows: how much of a shadow it casts, 0 (none) to 1 */
  /* SEEN INSIDE: not 0, its one-sided faces are drawn from behind too, for a hollow model with
   * holes to look through (insides_depth); how far its farthest corner is, the sort depth they
   * take, so that nothing of its outside is ever behind them */
  float insides;
  float unused[3];
  static constexpr int32_t NOW = 0, BETWEEN = 1, STEADY = 2;
  /* VC2 SUN shadows: drawn where it is now (too far from where it was to follow, or out of the
   * picture), its shadow cast from between `was` and now as those of the rest */
  static constexpr int32_t SHADOW_BETWEEN = 3;
  static constexpr int32_t SCENE_WINDOW = 1, HUD_WINDOW = 2, SUN_WINDOW = 4;   /* (VC2: its window's part in the picture) */
  static constexpr int32_t CUTOUTS = 8;   /* some of its faces have a see-through texture whose edges are drawn again, blended */
  static constexpr int32_t GONE = 16;     /* VC2 SUN shadows: not in the picture, only its shadow (gone from the list, its shadow going out) */
  static constexpr int32_t STACKED = 32;  /* VC2: it meets another copy of its model (Model2Video::export_scene): more bits of sort depth (scene.vert) */
  static constexpr int32_t STACK_SHIFT = 8;   /* VC2, STACKED: bits 8-11, how many copies come after it in its stack (scene.vert puts its faces that much behind) */
};

/* A mesh's faces (no more than `links`) painted from an object's two addresses, added to out */
void gpu_faces(const Mesh &mesh, uint32_t links, uint32_t texture_points, uint32_t texture_headers, const TextureWords &words, std::vector<GpuFace> &out);

/* SEEN INSIDE: a model inside the box (least x, y, z, most x, y, z, in its own space), placed by
 * `matrix` (GpuInstance's): how far from the camera its farthest corner is. 0 with the eye in the
 * box or against it, where the backs of the nearest faces would cover the picture */
float insides_depth(const float matrix[4][4], const float box[6]);

/* The same words gpu_faces reads, as one number: two objects of a model whose addresses are in
 * the RAM are painted alike when it is the same */
uint64_t texture_words_hash(const Mesh &mesh, uint32_t links, uint32_t texture_points, uint32_t texture_headers, const TextureWords &words);

/* A cached range of GPU faces depends on the part of the strip drawn as well as its
 * textures. Limits beyond the end of the strip all describe the same range. */
using GpuLookKey = std::tuple<uint32_t, uint32_t, uint32_t, uint32_t, uint64_t>;
GpuLookKey gpu_look_key(const Mesh &mesh, const Instance &in, const TextureWords &words);

/* ---- the board's arithmetic for a face, on the CPU ----
 * What a renderer that draws from faces and instances still has to know of a list before it is
 * drawn (the sort depth an object leaves for the next, which faces of an object the board would
 * draw at all), with no polygon list to read it from. */

/* A face of `in` placed by the matrix m, the instance's own with its scale in it (P: its corners
 * in the camera's space), and whether the board draws it: not a link only, not behind the camera
 * or too far (z_clip: the board's far limit as the game set it, 0xff for none), not seen from
 * behind */
bool face_placed(const Instance &in, const float *m, const GpuFace &face, uint32_t z_clip, float P[4][3]);

/* The sort depth the board is left with after the last of an object's faces, placed by `matrix`
 * (the next object's polygons "as the polygon before" take it: Instance::depth_before); `depth`,
 * the one it had, when none of the faces has one of its own */
float depth_after(const GpuFace *faces, uint32_t count, const float *matrix, float depth);

/* How many of an instance's faces are seen, much as the board would draw them (face_placed, and
 * reaching the instance's window by the box of their corners through the lens; one with a corner
 * behind the camera counts): what its polygons in the board's list were */
uint32_t faces_seen(const Instance &in, const Window &window, const GpuFace *faces, uint32_t count, uint32_t z_clip);

}  // namespace scene
