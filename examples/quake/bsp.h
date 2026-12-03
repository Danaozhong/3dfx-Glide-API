// A map of Quake, version 29 of the BSP format, as far as it is needed to
// draw it: the textures, the faces of the brush models with their lightmaps,
// and the places of the cameras. Visibility, collision and the BSP tree
// itself are not read.
#ifndef QUAKE_BSP_H
#define QUAKE_BSP_H

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace quake {

struct Vec3 {
  float x, y, z;
};

// A texture as palette indices, with the 4 mipmap levels of the map, each
// half the size of the previous one.
struct Texture {
  std::string name;
  int width = 0, height = 0;  // of level 0, multiples of 16
  std::array<std::vector<std::uint8_t>, 4> levels;
};

// A convex polygon with one texture.
struct Face {
  std::vector<Vec3> points;
  int texture = -1;  // index into Map::textures, -1 if the map lacks it
  // Texel coordinates of a point p: s = dot(p, s.xyz) + sOffset, likewise t.
  Vec3 s{}, t{};
  float sOffset = 0, tOffset = 0;
  // The lightmap: lightmapWidth x lightmapHeight brightnesses, 16 texels
  // apart, the first one at texel lightmapS, lightmapT. Empty for faces
  // that are not lit, like sky and liquids.
  int lightmapWidth = 0, lightmapHeight = 0;
  float lightmapS = 0, lightmapT = 0;
  std::vector<std::uint8_t> lightmap;
  // Sky and liquids: drawn fully bright, with a moving texture in the game.
  bool special = false;
};

// A place to look at the map from, in degrees: yaw around the vertical
// axis z, 0 along x; pitch positive downward.
struct Camera {
  Vec3 origin{};
  float pitch = 0, yaw = 0;
};

class Map {
public:
  // Reads a .bsp file. Returns false and sets error if it is not a map.
  bool load(const std::string &path, std::string &error);
  bool parse(const std::vector<std::uint8_t> &bsp, std::string &error);

  std::vector<Texture> textures;
  // The faces of the world, and of the doors, platforms and other moving
  // parts (func_*) at their places when the map starts. Triggers are
  // invisible and left out.
  std::vector<Face> faces;
  // The intermission cameras chosen by the designer of the map, then the
  // eyes of the player at the start.
  std::vector<Camera> cameras;
};

// The 256 colors of the Quake palette, gfx/palette.lmp: r, g, b.
using Palette = std::array<std::uint8_t, 768>;
bool loadPalette(const std::string &path, Palette &palette, std::string &error);

}  // namespace quake

#endif  // QUAKE_BSP_H
