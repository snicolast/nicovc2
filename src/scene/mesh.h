/* SCENE: a model of the board as a mesh.
 *
 * Sega Model 2 keeps its models in the polygon ROM as a strip its geometrizer reads link by
 * link (Model2Video::geo_parse_*): two points, then for each polygon an attribute word, a
 * normal, a point and, for a quad, another point (three unused words for a triangle), until an
 * attribute that is neither. Each polygon takes two of its corners from the ones before, which
 * ones its link type says. The board walks that strip again for every object of every frame.
 *
 * Here the strip is read once into what a renderer of today draws: a list of points and a list
 * of faces with their corners' indices, the same whatever matrix the model is later placed
 * with. Board-wide, not a game's: nothing here knows which game the ROM is. */
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <unordered_map>
#include <vector>

namespace scene {

struct Face
{
  /* its corners in Mesh::points, in the board's order: the two it takes from the polygons
   * before (P1(n-1), P0(n-1)), then its own (P0(n), and P1(n) for a quad; a triangle has
   * v[3] == v[2]) */
  uint32_t v[4] = {0, 0, 0, 0};
  float normal[3] = {0.f, 0.f, 0.f};   /* as the model has it, its length too (the board's light takes it as it is) */
  uint32_t attr = 0;                   /* the board's attribute word, whole */

  int corners() const { return attr & 1 ? 4 : 3; }
  int link() const { return (attr >> 8) & 3; }               /* which corners the next one takes; 0: not drawn */
  int depth_from() const { return (attr >> 10) & 3; }        /* its depth for the board's sort: 0 the polygon's before, 1 its nearest corner, 2 its farthest */
  int header_step() const { const int s = (attr >> 12) & 0x1f; return s & 0x10 ? s - 0x20 : s; }   /* the texture headers to go on by after it */
  bool two_sided() const { return (attr >> 17) & 1; }
  int shade() const { return (attr >> 18) & 0x1f; }          /* which of the 32 light settings (Setup::shade) */
  int lod() const { return attr >> 27; }                     /* which of the 32 texture detail factors (Setup::lod) */
};

struct Mesh
{
  std::vector<std::array<float, 3>> points;   /* in the model's own space; the first two are the strip's start */
  std::vector<Face> faces;                    /* in the strip's order */
  uint32_t end_attr = 0;                      /* the attribute that ended the strip */
  bool ended = false;                         /* false: the data or the links' limit ended it */
  uint32_t words = 0;                         /* how many words of the ROM it is */
  float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};   /* the box around its points (lo > hi: none) */
};

/* words: the polygon data (the polygon ROM, words of 32 bits as the board reads them); at: the
 * model's first word; max_links: no more polygons than this (the board's object count) */
Mesh model2_mesh(const uint32_t *words, size_t count, size_t at, uint32_t max_links = 0xfffff);

/* Each model's mesh, made the first time it is asked for. The references stay good */
class MeshCache
{
public:
  MeshCache(const uint32_t *words, size_t count) : words_(words), count_(count) {}
  const Mesh &get(uint32_t at);
  size_t size() const { return meshes_.size(); }
  uint64_t faces() const { return faces_; }
  uint64_t points() const { return points_; }

private:
  const uint32_t *words_;
  size_t count_;
  std::unordered_map<uint32_t, Mesh> meshes_;
  uint64_t faces_ = 0, points_ = 0;
};

}  // namespace scene
