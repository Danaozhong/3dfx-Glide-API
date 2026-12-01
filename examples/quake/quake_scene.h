// A Quake map drawn with Glide, like GLQuake drew it on a Voodoo2: the
// textures on TMU0, bilinear filtered with mipmaps, and the lightmaps on
// TMU1, multiplied with them in one pass. The faces are
// clipped to the view on the CPU, since Glide does not clip, and drawn with
// the depth buffer, without sorting.
#ifndef QUAKE_SCENE_H
#define QUAKE_SCENE_H

#include <string>
#include <vector>

#include <glide.h>

#include "bsp.h"

namespace quake {

class Scene {
public:
  // Downloads the textures and the lightmaps of the map into the TMUs of the
  // current Glide context, which needs two. Returns false and sets error if
  // they do not fit. The map has to outlive the scene.
  bool load(const Map &map, const Palette &palette, std::string &error);

  // Draws the map from the camera into the back buffer, after clearing it,
  // with a horizontal field of view of 90 degrees like in the game.
  void draw(const Camera &camera, float width, float height);

  // Faces and triangles of the last draw, after clipping.
  unsigned int facesDrawn() const { return facesDrawn_; }
  unsigned int trianglesDrawn() const { return trianglesDrawn_; }

private:
  struct Vertex {
    float x, y;
    float ooz, oow;
    float sow0, tow0;  // texture, TMU0
    float sow1, tow1;  // lightmap, TMU1
  };
  // A point of a face in view space, with its texture and lightmap
  // coordinates, while it is clipped.
  struct ClipVertex {
    float right, up, depth;  // along the axes of the camera
    float s, t;              // in Glide units of the texture
    float ls, lt;            // in luxels of the lightmap page
  };
  struct TextureInfo {
    GrTexInfo info{};
    FxU32 address = 0;
    // Glide texture coordinates per texel of level 0 of the map.
    float sScale = 0, tScale = 0;
    // Mapped by the direction of view, like GLQuake.
    bool sky = false;
    // Faces that are not drawn, like the hidden sides of liquids.
    bool hidden = false;
  };
  struct LightmapPage {
    std::vector<FxU8> intensities;
    FxU32 address = 0;
  };
  // Where the lightmap of a face is: the page, and the luxel of the first
  // sample.
  struct FacePlacement {
    int page = 0;
    float s = 0, t = 0;
  };

  bool loadTextures(const Palette &palette, std::string &error);
  bool loadLightmaps(std::string &error);
  void setupState() const;
  void drawFace(std::size_t face);
  void drawSky(const Face &face, const TextureInfo &info);
  // Clips a polygon to the view and draws it.
  void drawPolygon(std::vector<ClipVertex> &polygon);

  const Map *map_ = nullptr;
  std::vector<TextureInfo> textures_;
  std::vector<LightmapPage> pages_;
  std::vector<FacePlacement> placements_;
  std::vector<std::size_t> order_;  // faces sorted by texture and page
  FacePlacement unlit_;             // a white luxel for faces without lightmap
  std::vector<ClipVertex> polygon_, scratch_;
  std::vector<std::vector<Vec3>> skyPieces_;
  std::vector<Vertex> vertices_;

  // The view of the current draw.
  Vec3 eye_{}, forward_{}, right_{}, up_{};
  float width_ = 0, height_ = 0, focal_ = 0;
  unsigned int facesDrawn_ = 0, trianglesDrawn_ = 0;
};

}  // namespace quake

#endif  // QUAKE_SCENE_H
