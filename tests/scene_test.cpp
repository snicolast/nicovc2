/* SCENE (src/scene/): a model's strip read into a mesh (NicoEngine's read_mesh), the words the
 * board's geometrizer would hand its rasterizer worked out from a mesh and an instance
 * (board_words), and a mesh's faces as a graphics card takes them (gpu_faces).
 * The strip here is made up: no ROM. Against the game's own models the same is checked object
 * by object with VC2_SCENE=check (Model2Video::scene_check). */
#include <cstdio>
#include <cstring>
#include <vector>
#include "../src/scene/gpu.h"
#include "../src/scene/kit.h"

static int failures = 0;

static void check(bool ok, const char *what)
{
  if (!ok) { printf("FAILED: %s\n", what); failures++; }
}

static uint32_t bits(float f) { uint32_t v; std::memcpy(&v, &f, 4); return v; }

static void point(std::vector<uint32_t> &w, float x, float y, float z) { w.push_back(bits(x)), w.push_back(bits(y)), w.push_back(bits(z)); }

/* a link: its attribute, its normal (0, 0, 1), its point and, for a quad, another (a triangle: three words of no use) */
static void link(std::vector<uint32_t> &w, uint32_t attr, const float *a, const float *b)
{
  w.push_back(attr);
  point(w, 0.f, 0.f, 1.f);
  point(w, a[0], a[1], a[2]);
  if (b) point(w, b[0], b[1], b[2]);
  else w.push_back(0xdeadbeefu), w.push_back(0xdeadbeefu), w.push_back(0xdeadbeefu);
}

static bool corners(const scene::Face &f, uint32_t a, uint32_t b, uint32_t c, uint32_t d) { return f.v[0] == a && f.v[1] == b && f.v[2] == c && f.v[3] == d; }

int main()
{
  using namespace scene;
  constexpr uint32_t QUAD = 1, TRIANGLE = 2, END = 0x100;
  const float P[][3] = {{-1, -1, 0}, {1, -1, 0}, {-1, 1, 0}, {1, 1, 0}, {-1, 3, 0}, {3, 3, 0}, {3, 1, 0}, {5, 3, 0}, {5, 1, 0}};
  std::vector<uint32_t> rom(7, 0u);   /* the model 7 words in */
  point(rom, P[0][0], P[0][1], P[0][2]), point(rom, P[1][0], P[1][1], P[1][2]);
  link(rom, QUAD | 2 << 8 | 3u << 18 | 5u << 27, P[2], P[3]);   /* the next takes both its points */
  link(rom, TRIANGLE | 1 << 8, P[4], nullptr);                  /* the next takes its point and the first of before */
  link(rom, QUAD | 3 << 8, P[5], P[6]);                         /* the next takes its second point and the second of before */
  link(rom, QUAD | 0 << 8, P[7], P[8]);                         /* not drawn */
  rom.push_back(END), point(rom, 0.f, 0.f, 0.f);

  {
    const Mesh mesh = read_mesh(rom.data(), rom.size(), 7);
    check(mesh.points.size() == 9 && mesh.faces.size() == 4 && mesh.ended && mesh.end_attr == END && mesh.words == 50, "a strip of four links: nine points, four faces, its end");
    check(mesh.faces.size() == 4 && corners(mesh.faces[0], 1, 0, 2, 3) && corners(mesh.faces[1], 3, 2, 4, 4) &&
          corners(mesh.faces[2], 4, 2, 5, 6) && corners(mesh.faces[3], 4, 6, 7, 8), "each face's corners as its link type says");
    check(mesh.faces[0].corners() == 4 && mesh.faces[1].corners() == 3 && mesh.faces[0].link() == 2 && mesh.faces[3].link() == 0 &&
          mesh.faces[0].shade() == 3 && mesh.faces[0].lod() == 5 && mesh.faces[0].normal[2] == 1.f, "a face's attributes");
    check(mesh.lo[0] == -1.f && mesh.hi[0] == 5.f && mesh.lo[1] == -1.f && mesh.hi[1] == 3.f && mesh.lo[2] == 0.f && mesh.hi[2] == 0.f, "the box around its points");
    Face f;
    f.attr = 0x1fu << 12 | 1u << 17 | 2u << 10;
    check(f.header_step() == -1 && f.two_sided() && f.depth_from() == 2, "a step back in the texture headers, two sides, the depth of its farthest corner");

    const Mesh two = read_mesh(rom.data(), rom.size(), 7, 2);
    check(two.faces.size() == 2 && !two.ended && two.points.size() == 5, "no more links than asked for");
    const Mesh cut = read_mesh(rom.data(), 7 + 6 + 10 + 4, 7);
    check(cut.faces.size() == 2 && corners(cut.faces[0], 1, 0, 2, 3) && cut.ended && cut.end_attr == 0 && cut.words == 20,
          "the data's end in the middle of a link: zeros from there on, which end the strip (as the kit reads past the board's memory)");
    const Mesh none = read_mesh(rom.data(), rom.size(), rom.size());
    check(none.faces.empty() && none.ended && none.words == 0, "past the data's end: no face");

    MeshCache cache(rom.data(), rom.size());
    const Mesh &a = cache.get(7);
    check(&a == &cache.get(7) && cache.size() == 1 && cache.faces() == 4 && cache.points() == 9, "a model's mesh made once");
  }

  /* the first quad alone, 10 before the camera and facing it, the light straight at it */
  std::vector<uint32_t> one(rom.begin() + 7, rom.begin() + 7 + 16);
  one.push_back(END), point(one, 0.f, 0.f, 0.f);
  const Mesh mesh = read_mesh(one.data(), one.size(), 0);
  Setup setup;
  setup.shade[3].diffuse = 100.f, setup.shade[3].ambient = 20.f, setup.shade[3].specular_control = 1, setup.shade[3].specular_scale = 30.f;
  setup.lod[5] = 0.5f;
  Instance in;
  in.mesh = &mesh, in.command = 0x21, in.texture_points = 0x1234, in.texture_headers = 0x805678, in.links = 0xfffff;
  in.matrix[0] = in.matrix[4] = in.matrix[8] = 1.f, in.matrix[11] = 10.f;
  in.light[2] = 1.f, in.focus[0] = 2.f, in.focus[1] = 3.f, in.lod = 2.f;
  BoardWords out;

  board_words(in, setup, out);
  const std::vector<uint32_t> expected = {
    0x21, 0x1234, 0x805678,
    bits(-2.f) >> 8, bits(-3.f) >> 8, bits(10.f) >> 8, bits(2.f) >> 8, bits(-3.f) >> 8, bits(10.f) >> 8,
    (QUAD | 2 << 8) & 0x3ffff, 120u << 15, bits(10.f) >> 8,
    bits(-2.f) >> 8, bits(3.f) >> 8, bits(10.f) >> 8, bits(2.f) >> 8, bits(3.f) >> 8, bits(10.f) >> 8,
    END, 0};
  check(out.words == expected, "a quad facing the camera: its points through the lens, its light and its texture detail");
  check(out.lights.size() == 1 && out.lights[0] == 10, "which word is its light");

  in.mode = 2;
  board_words(in, setup, out);
  check(out.words == expected, "the normal worked out from its corners: the same");

  in.mode = 1;
  board_words(in, setup, out);
  check(out.words.size() == 20 && out.words[10] == 150u << 15, "with specular light");

  in.mode = 0, in.light[2] = -1.f;
  board_words(in, setup, out);
  check(out.words.size() == 20 && out.words[10] == 20u << 15, "lit from behind: its ambient light alone");

  in.light[2] = 1.f, in.matrix[8] = -1.f;   /* turned away from the camera */
  board_words(in, setup, out);
  check(out.words.size() == 20 && out.words[10] == (0x100u | 120u) << 15, "seen from behind, the light behind it too: marked, and lit as from the front");

  in.matrix[8] = 1.f, setup.shade[3].ambient = 300.f;
  board_words(in, setup, out);
  check(out.words.size() == 20 && out.words[10] == 255u << 15, "no more light than the board's white");

  setup.shade[3].ambient = 20.f, in.scale = 0.5f;
  board_words(in, setup, out);
  check(out.words.size() == 20 && out.words[3] == bits(-1.f) >> 8 && out.words[5] == bits(5.f) >> 8 && out.words[10] == 120u << 15 && out.words[11] == bits(10.f) >> 8,
        "drawn half as big and half as far: its light and its texture detail as they were");

  in.scale = 1.f, in.links = 0;
  board_words(in, setup, out);
  check(out.words.size() == 10 && out.words.back() == 0, "no links: its two first points alone");

  /* the faces for a graphics card: four links painted from the texture ROM (corners) and the rasterizer's RAM (headers) */
  {
    constexpr uint32_t OWN_NEAR = 1 << 10, OWN_FAR = 2 << 10, HEADER_ON = 1 << 12, HEADER_BACK = 0x1fu << 12;
    std::vector<uint32_t> strip;
    point(strip, P[0][0], P[0][1], P[0][2]), point(strip, P[1][0], P[1][1], P[1][2]);
    link(strip, QUAD | 2 << 8 | HEADER_ON, P[2], P[3]);
    link(strip, TRIANGLE | 1 << 8 | OWN_NEAR | HEADER_BACK, P[4], nullptr);
    link(strip, QUAD | 3 << 8, P[5], P[6]);
    link(strip, QUAD | 1 << 8 | OWN_FAR, P[7], P[8]);
    strip.push_back(END), point(strip, 0.f, 0.f, 0.f);
    const Mesh model = read_mesh(strip.data(), strip.size(), 0);

    std::vector<uint16_t> texture_rom(0x100, 0), ram(0x10000, 0);
    for (int i = 0; i < 30; i++) texture_rom[0x10 + i] = uint16_t(i & 1 ? 0x80 : 0x100 + i);   /* v, u a corner: every u 0x80 */
    texture_rom[0x10 + 8 + 5] = 0x90;                                                          /* but the triangle's third */
    ram[0x20] = 0x4000, ram[0x21] = 0x11, ram[0x22] = 0x12, ram[0x23] = 0x13;                  /* textured */
    ram[0x24] = 0x0001, ram[0x27] = 0x77;                                                      /* not */
    TextureWords words;
    words.rom = texture_rom.data(), words.rom_mask = 0xff, words.ram = ram.data();

    std::vector<GpuFace> faces;
    gpu_faces(model, 0xfffff, 0x10, 0x800020, words, faces);
    check(faces.size() == 4 && sizeof(GpuFace) == 144 && sizeof(GpuInstance) == 336, "a face for each link, of the size the shader reads");
    if (faces.size() == 4)
    {
      const GpuFace &a = faces[0], &b = faces[1], &c = faces[2], &d = faces[3];
      check(a.corner[0][0] == P[1][0] && a.corner[1][0] == P[0][0] && a.corner[2][1] == P[2][1] && a.corner[3][0] == P[3][0] && a.corner[3][3] == 1.f &&
            a.normal[2] == 1.f && a.normal[3] == 0.f && a.attr == int32_t(QUAD | 2 << 8 | HEADER_ON), "its corners in the board's order, its normal, its attribute");
      check(a.uv[0][0] == 0x80 && a.uv[0][1] == 0x100 && a.uv[3][0] == 0x80 && a.uv[3][1] == 0x106, "each corner's u and v from the ROM's v, u");
      check(a.header[0] == 0x4000 && a.header[3] == 0x13 && b.header[0] == 1 && b.header[3] == 0x77 && c.header[1] == 0x11 && d.header[2] == 0x12,
            "the headers a step on after the first face and a step back after the second");
      check(b.uv[0][1] == 0x108 && b.uv[2][0] == 0x90 && b.uv[3][0] == 0x90 && b.uv[3][1] == b.uv[2][1] && b.corner[3][1] == b.corner[2][1] && c.uv[0][1] == 0x10e,
            "a triangle: six words of corners, its fourth corner its third");
      check(a.depth_from == -1 && b.depth_from == 1 && c.depth_from == 1 && d.depth_from == 3, "whose depth each has for the board's sort");
      check(a.flags == GpuFace::U_EVEN && b.flags == 0 && c.flags == GpuFace::U_EVEN, "textured with one u at every corner");
    }

    faces.clear();
    gpu_faces(model, 2, 0x10, 0x800020, words, faces);
    check(faces.size() == 2, "no more faces than the object's links");

    /* With both texture addresses in ROM there is no texture hash to tell two lengths apart. */
    Instance look;
    look.model = 0x800000, look.texture_points = 0x10, look.texture_headers = 0x40;
    look.links = 2;
    const auto short_key = gpu_look_key(model, look, words);
    look.links = 4;
    const auto full_key = gpu_look_key(model, look, words);
    check(short_key != full_key, "two limits on the same ROM model keep separate face ranges");
    look.links = 0xfffff;
    check(gpu_look_key(model, look, words) == full_key, "a limit past the end reuses the whole strip");

    look.texture_headers = 0x800020;
    const auto ram_key = gpu_look_key(model, look, words);
    const uint64_t hash = texture_words_hash(model, 0xfffff, 0x10, 0x800020, words);
    ram[0x28] = 5;
    check(texture_words_hash(model, 0xfffff, 0x10, 0x800020, words) == hash, "a word none of its faces reads: painted alike");
    ram[0x27] = 0x78;
    check(gpu_look_key(model, look, words) != ram_key, "a changed RAM header gets a new face range");
    check(texture_words_hash(model, 0xfffff, 0x10, 0x800020, words) != hash, "a header of its own rewritten: not");
    check(texture_words_hash(model, 1, 0x10, 0x800020, words) == texture_words_hash(model, 1, 0x10, 0x800020, words) &&
          texture_words_hash(model, 1, 0x10, 0x800020, words) != hash, "fewer links: other words");
  }

  /* the board's arithmetic for a face on the CPU: which faces it draws, the sort depth an object
   * leaves, how many faces are seen */
  {
    using namespace scene;
    GpuFace quad{};
    const float at[4][3] = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}};
    for (int j = 0; j < 4; j++) quad.corner[j][0] = at[j][0], quad.corner[j][1] = at[j][1], quad.corner[j][2] = at[j][2], quad.corner[j][3] = 1.f;
    quad.normal[2] = 1.f;                        /* (the board draws a face whose normal looks away from the camera's eye) */
    quad.attr = 1 | (1 << 8) | (2 << 10);        /* a quad, drawn, sorted by its farthest corner */
    Instance put;
    const float m[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 10};
    std::copy(m, m + 12, put.matrix);
    put.focus[0] = put.focus[1] = 100.f;
    float placed[4][3];
    check(face_placed(put, m, quad, 0xff, placed) && placed[0][2] == 10.f && placed[2][0] == 1.f, "a face before the camera: placed and drawn");
    GpuFace away = quad;
    away.normal[2] = -1.f;
    check(!face_placed(put, m, away, 0xff, placed), "seen from behind: not drawn");
    away.attr |= 1 << 17;
    check(face_placed(put, m, away, 0xff, placed), "with two sides: drawn");
    GpuFace joint = quad;
    joint.attr &= ~(3 << 8);
    check(!face_placed(put, m, joint, 0xff, placed), "a link only: not drawn");
    const float behind[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, -10};
    check(!face_placed(put, behind, quad, 0xff, placed), "behind the camera: not drawn");
    const float close[12] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0.125f};
    check(face_placed(put, close, quad, 8, placed) && !face_placed(put, close, quad, 7, placed), "the board's far limit: by one over its depth");

    const float tilted[12] = {1, 0, 0.5f, 0, 1, 0, 0, 0, 1, 0, 0, 10};   /* (x of the model adds to the depth) */
    GpuFace faces[3] = {quad, quad, quad};
    faces[1].attr = 1 | (1 << 8) | (1 << 10);    /* by its nearest corner */
    faces[2].attr = 1 | (1 << 8);                /* as the polygon before */
    check(depth_after(faces, 3, tilted, 7.f) == 9.5f && depth_after(faces, 1, tilted, 7.f) == 10.5f, "the sort depth an object leaves: its last face's with one of its own");
    check(depth_after(faces + 2, 1, tilted, 7.f) == 7.f && depth_after(faces, 0, tilted, 7.f) == 7.f, "none of its own: the one before it");
    faces[1].attr |= 3 << 10;
    check(depth_after(faces, 3, tilted, 7.f) == 1e10f, "a face always behind");

    Window w;
    w.viewport[0] = 0, w.viewport[1] = 0, w.viewport[2] = 495, w.viewport[3] = 383;
    w.center[0][0] = 248, w.center[0][1] = 192;
    GpuFace set[3] = {quad, away, joint};
    set[1].attr &= ~(1 << 17);
    check(faces_seen(put, w, set, 3, 0xff) == 1, "of three faces, one drawn and in the window");
    Instance aside = put;
    aside.matrix[9] = 40.f;                      /* 400 pixels to the right of the centre */
    check(faces_seen(aside, w, set, 3, 0xff) == 0, "out of its window: none");
    Instance across = put;
    across.matrix[11] = 0.f, across.matrix[2] = 1.f;   /* its corners on both sides of the camera */
    set[0].attr |= 1 << 17;
    check(faces_seen(across, w, set, 1, 0xff) == 1, "a corner behind the camera: it counts");
  }

  {   /* SEEN INSIDE: a box twice as wide as tall, ten units ahead, turned to one side and half the size */
    const float box[6] = {-2.f, 0.f, -4.f, 2.f, 2.f, 4.f};
    float m[4][4] = {{0.5f, 0, 0, 0}, {0, 0.5f, 0, 0}, {0, 0, 0.5f, 0}, {0, -1, 10, 0}};
    check(insides_depth(m, box) == 12.f, "how far its farthest corner is");
    const float side[4][4] = {{0, 0, 0.5f, 0}, {0, 0.5f, 0, 0}, {-0.5f, 0, 0, 0}, {0, -1, 10, 0}};
    check(insides_depth(side, box) == 11.f, "seen from its side");
    m[3][2] = 2.2f;
    check(insides_depth(m, box) > 0.f, "right behind it, outside");
    m[3][2] = 2.05f;
    check(insides_depth(m, box) == 0.f, "against it: not seen inside");
    m[3][2] = 1.f;
    check(insides_depth(m, box) == 0.f, "in it: not seen inside");
    m[3][2] = -10.f;
    check(insides_depth(m, box) == 0.f, "behind the camera: nothing to see");
  }

  printf(failures ? "%d FAILED\n" : "scene: all passed\n", failures);
  return failures != 0;
}
