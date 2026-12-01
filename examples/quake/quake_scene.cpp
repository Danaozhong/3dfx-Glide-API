#include "quake_scene.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstddef>

namespace quake {

namespace {

constexpr float kPi = 3.14159265f;
constexpr float kNear = 4.0f;  // in map units, the player is 56 high

// The largest texture of Glide without the big textures of Napalm.
constexpr int kMaxSide = 256;
constexpr int kMaxAspect = 8;
// Lightmaps are packed into textures of this size, 1 luxel per texel.
constexpr int kPageSide = 256;
constexpr int kLuxel = 16;
// Sky faces are cut into pieces of this size, so that the mapping by the
// direction of view, which is not linear, does not bend visibly.
constexpr float kSkyPiece = 64.0f;

Vec3 operator-(Vec3 a, Vec3 b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
float dot(Vec3 a, Vec3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(Vec3 a, Vec3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
float component(Vec3 v, int axis) { return (axis == 0) ? v.x : (axis == 1) ? v.y : v.z; }

int log2Of(int n)
{
  int log = 0;
  while ((1 << log) < n) log++;
  return log;
}

bool startsWith(const std::string &name, const char *prefix)
{
  for (std::size_t i = 0; prefix[i] != '\0'; i++) {
    if (i >= name.size() || std::tolower(static_cast<unsigned char>(name[i])) != prefix[i]) return false;
  }
  return true;
}

bool endsWith(const std::string &name, const std::string &suffix)
{
  return name.size() >= suffix.size() && name.compare(name.size() - suffix.size(), suffix.size(), suffix) == 0;
}

// The two layers of a sky texture, side by side, as one: the clouds of the
// left half, where they are not color 0, over the right half.
Texture combinedSky(const Texture &sky)
{
  Texture combined;
  combined.name = sky.name;
  combined.width = combined.height = sky.height;
  for (int level = 0; level < 4; level++) {
    const int side = sky.height >> level, width = sky.width >> level;
    const std::vector<std::uint8_t> &source = sky.levels[static_cast<std::size_t>(level)];
    std::vector<std::uint8_t> &target = combined.levels[static_cast<std::size_t>(level)];
    for (int y = 0; y < side; y++) {
      for (int x = 0; x < side; x++) {
        const std::uint8_t front = source[static_cast<std::size_t>(y * width + x)];
        target.push_back(front != 0 ? front : source[static_cast<std::size_t>(y * width + side + x)]);
      }
    }
  }
  return combined;
}

// Cuts a polygon at multiples of kSkyPiece until no piece is larger.
void subdivide(const std::vector<Vec3> &polygon, std::vector<std::vector<Vec3>> &pieces)
{
  for (int axis = 0; axis < 3; axis++) {
    float low = 1e30f, high = -1e30f;
    for (const Vec3 &p : polygon) {
      low = std::min(low, component(p, axis));
      high = std::max(high, component(p, axis));
    }
    const float cut = kSkyPiece * std::floor(0.5f * (low + high) / kSkyPiece + 0.5f);
    if (high - cut < 8.0f || cut - low < 8.0f) continue;

    std::vector<Vec3> below, above;
    for (std::size_t i = 0; i < polygon.size(); i++) {
      const Vec3 &a = polygon[i];
      const Vec3 &b = polygon[(i + 1) % polygon.size()];
      const float da = component(a, axis) - cut, db = component(b, axis) - cut;
      if (da <= 0) below.push_back(a);
      if (da >= 0) above.push_back(a);
      if ((da < 0 && db > 0) || (da > 0 && db < 0)) {
        const float f = da / (da - db);
        const Vec3 p{a.x + f * (b.x - a.x), a.y + f * (b.y - a.y), a.z + f * (b.z - a.z)};
        below.push_back(p);
        above.push_back(p);
      }
    }
    subdivide(below, pieces);
    subdivide(above, pieces);
    return;
  }
  pieces.push_back(polygon);
}

// Keeps the part of the polygon where distance(vertex) >= 0.
template <typename ClipVertex, typename Distance>
void clip(std::vector<ClipVertex> &polygon, std::vector<ClipVertex> &scratch, Distance distance)
{
  scratch.clear();
  for (std::size_t i = 0; i < polygon.size(); i++) {
    const ClipVertex &a = polygon[i];
    const ClipVertex &b = polygon[(i + 1) % polygon.size()];
    const float da = distance(a), db = distance(b);
    if (da >= 0) scratch.push_back(a);
    if ((da >= 0) != (db >= 0)) {
      const float f = da / (da - db);
      auto mix = [f](float x, float y) { return x + f * (y - x); };
      scratch.push_back({mix(a.right, b.right), mix(a.up, b.up), mix(a.depth, b.depth), mix(a.s, b.s),
                         mix(a.t, b.t), mix(a.ls, b.ls), mix(a.lt, b.lt), mix(a.r, b.r), mix(a.g, b.g),
                         mix(a.b, b.b)});
    }
  }
  polygon.swap(scratch);
}

}  // namespace

bool Scene::load(const Map &map, const Palette &palette, std::string &error, Detail detail)
{
  map_ = &map;
  detail_ = detail;
  if (!loadTextures(palette, error)) return false;
  if (detail == Detail::kTwoTmus) {
    if (!loadLightmaps(error)) return false;
  } else {
    placements_.assign(map.faces.size(), FacePlacement{});
  }

  order_.clear();
  for (std::size_t i = 0; i < map.faces.size(); i++) {
    const int texture = map.faces[i].texture;
    if (texture >= 0 && !textures_[static_cast<std::size_t>(texture)].hidden) order_.push_back(i);
  }
  std::sort(order_.begin(), order_.end(), [&](std::size_t a, std::size_t b) {
    const int ta = map.faces[a].texture, tb = map.faces[b].texture;
    return (ta != tb) ? (ta < tb) : (placements_[a].page < placements_[b].page);
  });
  return true;
}

// The textures as palette indices, resampled to sides that are powers of 2
// where they are not, with the 4 levels of the map as the mipmaps. Only
// their average colors with kGouraud.
bool Scene::loadTextures(const Palette &palette, std::string &error)
{
  const bool download = detail_ != Detail::kGouraud;
  GuTexPalette table;
  for (int i = 0; i < 256; i++) {
    table.data[i] = 0xFF000000u | (FxU32(palette[3 * i]) << 16) | (FxU32(palette[3 * i + 1]) << 8) | palette[3 * i + 2];
  }
  if (download) grTexDownloadTable(GR_TEXTABLE_PALETTE, &table);

  textures_.clear();
  FxU32 address = grTexMinAddress(GR_TMU0);
  const FxU32 end = grTexMaxAddress(GR_TMU0);
  std::vector<FxU8> data;
  for (const Texture &original : map_->textures) {
    TextureInfo t;
    t.sky = startsWith(original.name, "sky") && original.width == 2 * original.height;
    t.hidden = endsWith(original.name, "skip") || startsWith(original.name, "trigger") ||
               startsWith(original.name, "clip");
    const Texture texture = t.sky ? combinedSky(original) : original;
    double r = 0, g = 0, b = 0;
    for (std::uint8_t index : texture.levels[0]) {
      r += palette[3 * index];
      g += palette[3 * index + 1];
      b += palette[3 * index + 2];
    }
    const double texels = static_cast<double>(texture.levels[0].size());
    t.r = static_cast<float>(r / texels);
    t.g = static_cast<float>(g / texels);
    t.b = static_cast<float>(b / texels);

    int width = std::min(1 << log2Of(texture.width), kMaxSide);
    int height = std::min(1 << log2Of(texture.height), kMaxSide);
    width = std::max(width, height / kMaxAspect);
    height = std::max(height, width / kMaxAspect);

    data.clear();
    for (int level = 0; level < 4; level++) {
      const int w = std::max(width >> level, 1), h = std::max(height >> level, 1);
      const int sourceW = texture.width >> level, sourceH = texture.height >> level;
      const std::vector<std::uint8_t> &source = texture.levels[static_cast<std::size_t>(level)];
      for (int y = 0; y < h; y++) {
        const int sy = y * sourceH / h;
        for (int x = 0; x < w; x++) data.push_back(source[static_cast<std::size_t>(sy * sourceW + x * sourceW / w)]);
      }
    }

    const int largeLod = log2Of(std::max(width, height));
    t.info.largeLodLog2 = largeLod;
    t.info.smallLodLog2 = largeLod - 3;
    t.info.aspectRatioLog2 = log2Of(width) - log2Of(height);
    t.info.format = GR_TEXFMT_P_8;
    t.info.data = data.data();
    const float unit = 256.0f / static_cast<float>(std::max(width, height));
    t.sScale = unit * static_cast<float>(width) / static_cast<float>(texture.width);
    t.tScale = unit * static_cast<float>(height) / static_cast<float>(texture.height);

    if (!download) {
      t.info.data = nullptr;
      textures_.push_back(t);
      continue;
    }
    const FxU32 size = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &t.info);
    if (address + size > end) {
      error = "the textures need more than the " + std::to_string((end - grTexMinAddress(GR_TMU0)) >> 10) +
              " KB of TMU0";
      return false;
    }
    t.address = address;
    grTexDownloadMipMap(GR_TMU0, address, GR_MIPMAPLEVELMASK_BOTH, &t.info);
    address += size;
    t.info.data = nullptr;
    textures_.push_back(t);
  }
  return true;
}

// The lightmaps, packed in rows into pages, highest first, with the
// brightness of GLQuake: twice the value of the map, up to white.
bool Scene::loadLightmaps(std::string &error)
{
  const std::vector<Face> &faces = map_->faces;
  pages_.clear();
  placements_.assign(faces.size(), FacePlacement{});

  std::vector<std::size_t> lit;
  for (std::size_t i = 0; i < faces.size(); i++) {
    if (!faces[i].lightmap.empty()) lit.push_back(i);
  }
  std::sort(lit.begin(), lit.end(), [&](std::size_t a, std::size_t b) {
    return faces[a].lightmapHeight > faces[b].lightmapHeight;
  });

  auto newPage = [this] {
    pages_.push_back({std::vector<FxU8>(kPageSide * kPageSide, 0), 0});
  };
  newPage();
  // A white square of 2 x 2 for the faces without lightmap, sampled in the
  // middle, where bilinear filtering stays inside of it.
  for (int i : {0, 1, kPageSide, kPageSide + 1}) pages_[0].intensities[static_cast<std::size_t>(i)] = 255;
  unlit_ = {0, 1.0f, 1.0f};
  int x = 2, y = 0, rowHeight = 2;
  for (std::size_t i : lit) {
    const Face &face = faces[i];
    if (x + face.lightmapWidth > kPageSide) {
      x = 0;
      y += rowHeight;
      rowHeight = 0;
    }
    if (y + face.lightmapHeight > kPageSide) {
      newPage();
      x = y = rowHeight = 0;
    }
    std::vector<FxU8> &page = pages_.back().intensities;
    for (int row = 0; row < face.lightmapHeight; row++) {
      for (int column = 0; column < face.lightmapWidth; column++) {
        const int value = face.lightmap[static_cast<std::size_t>(row * face.lightmapWidth + column)];
        page[static_cast<std::size_t>((y + row) * kPageSide + x + column)] = static_cast<FxU8>(std::min(2 * value, 255));
      }
    }
    placements_[i] = {static_cast<int>(pages_.size()) - 1, static_cast<float>(x), static_cast<float>(y)};
    x += face.lightmapWidth;
    rowHeight = std::max(rowHeight, face.lightmapHeight);
  }
  for (std::size_t i = 0; i < faces.size(); i++) {
    if (faces[i].lightmap.empty()) placements_[i] = unlit_;
  }

  FxU32 address = grTexMinAddress(GR_TMU1);
  const FxU32 end = grTexMaxAddress(GR_TMU1);
  for (LightmapPage &page : pages_) {
    GrTexInfo info{};
    info.largeLodLog2 = info.smallLodLog2 = log2Of(kPageSide);
    info.aspectRatioLog2 = GR_ASPECT_LOG2_1x1;
    info.format = GR_TEXFMT_INTENSITY_8;
    info.data = page.intensities.data();
    const FxU32 size = grTexTextureMemRequired(GR_MIPMAPLEVELMASK_BOTH, &info);
    if (address + size > end) {
      error = std::to_string(pages_.size()) + " lightmap pages do not fit into TMU1";
      return false;
    }
    page.address = address;
    grTexDownloadMipMap(GR_TMU1, address, GR_MIPMAPLEVELMASK_BOTH, &info);
    address += size;
  }
  return true;
}

void Scene::setupState() const
{
  const bool textured = detail_ != Detail::kGouraud, lightmapped = detail_ == Detail::kTwoTmus;
  auto enable = [](bool on) { return on ? GR_PARAM_ENABLE : GR_PARAM_DISABLE; };
  grVertexLayout(GR_PARAM_XY, offsetof(Vertex, x), GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_Z, offsetof(Vertex, ooz), GR_PARAM_ENABLE);
  grVertexLayout(GR_PARAM_Q, offsetof(Vertex, oow), enable(textured));
  grVertexLayout(GR_PARAM_ST0, offsetof(Vertex, sow0), enable(textured));
  grVertexLayout(GR_PARAM_ST1, offsetof(Vertex, sow1), enable(lightmapped));
  grVertexLayout(GR_PARAM_RGB, offsetof(Vertex, r), enable(!lightmapped));

  if (lightmapped) {
    // The texture of TMU0 times the lightmap of TMU1.
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_ONE, GR_COMBINE_LOCAL_NONE,
                   GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grTexCombine(GR_TMU1, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_LOCAL,
                 GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
    grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_LOCAL, GR_COMBINE_FUNCTION_LOCAL,
                 GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
  } else if (textured) {
    // The texture times the color of the vertices.
    grColorCombine(GR_COMBINE_FUNCTION_SCALE_OTHER, GR_COMBINE_FACTOR_LOCAL, GR_COMBINE_LOCAL_ITERATED,
                   GR_COMBINE_OTHER_TEXTURE, FXFALSE);
    grTexCombine(GR_TMU0, GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_FUNCTION_LOCAL,
                 GR_COMBINE_FACTOR_NONE, FXFALSE, FXFALSE);
  } else {
    grColorCombine(GR_COMBINE_FUNCTION_LOCAL, GR_COMBINE_FACTOR_NONE, GR_COMBINE_LOCAL_ITERATED,
                   GR_COMBINE_OTHER_NONE, FXFALSE);
  }

  if (textured) {
    grTexFilterMode(GR_TMU0, GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR);
    grTexClampMode(GR_TMU0, GR_TEXTURECLAMP_WRAP, GR_TEXTURECLAMP_WRAP);
    grTexMipMapMode(GR_TMU0, GR_MIPMAP_NEAREST, FXFALSE);
    grTexLodBiasValue(GR_TMU0, 0.0f);
  }
  if (lightmapped) {
    grTexFilterMode(GR_TMU1, GR_TEXTUREFILTER_BILINEAR, GR_TEXTUREFILTER_BILINEAR);
    grTexClampMode(GR_TMU1, GR_TEXTURECLAMP_CLAMP, GR_TEXTURECLAMP_CLAMP);
    grTexMipMapMode(GR_TMU1, GR_MIPMAP_DISABLE, FXFALSE);
  }

  grCullMode(GR_CULL_DISABLE);  // the faces are culled on the CPU
  grDepthBufferMode(GR_DEPTHBUFFER_ZBUFFER);
  grDepthBufferFunction(GR_CMP_LESS);
  grDepthMask(FXTRUE);
}

void Scene::draw(const Camera &camera, float width, float height)
{
  width_ = width;
  height_ = height;
  focal_ = 0.5f * width;  // 90 degrees across
  const float pitch = camera.pitch * kPi / 180.0f, yaw = camera.yaw * kPi / 180.0f;
  const float cp = std::cos(pitch), sp = std::sin(pitch), cy = std::cos(yaw), sy = std::sin(yaw);
  eye_ = camera.origin;
  forward_ = {cp * cy, cp * sy, -sp};
  right_ = {sy, -cy, 0.0f};
  up_ = {sp * cy, sp * sy, cp};

  setupState();
  grBufferClear(0, 0, 0xFFFF);

  facesDrawn_ = trianglesDrawn_ = 0;
  int texture = -1, page = -1;
  for (std::size_t i : order_) {
    const int t = map_->faces[i].texture;
    if (t != texture && detail_ != Detail::kGouraud) {
      texture = t;
      TextureInfo &info = textures_[static_cast<std::size_t>(t)];
      grTexSource(GR_TMU0, info.address, GR_MIPMAPLEVELMASK_BOTH, &info.info);
    }
    if (placements_[i].page != page && detail_ == Detail::kTwoTmus) {
      page = placements_[i].page;
      GrTexInfo info{};
      info.largeLodLog2 = info.smallLodLog2 = log2Of(kPageSide);
      info.aspectRatioLog2 = GR_ASPECT_LOG2_1x1;
      info.format = GR_TEXFMT_INTENSITY_8;
      grTexSource(GR_TMU1, pages_[static_cast<std::size_t>(page)].address, GR_MIPMAPLEVELMASK_BOTH, &info);
    }
    drawFace(i);
  }
}

void Scene::drawFace(std::size_t index)
{
  const Face &face = map_->faces[index];
  const Texture &texture = map_->textures[static_cast<std::size_t>(face.texture)];
  const TextureInfo &info = textures_[static_cast<std::size_t>(face.texture)];
  const FacePlacement &placement = placements_[index];

  // The points go clockwise around the front.
  const Vec3 normal = cross(face.points[2] - face.points[0], face.points[1] - face.points[0]);
  if (dot(normal, eye_ - face.points[0]) <= 0) return;
  if (info.sky) {
    drawSky(face, info);
    return;
  }

  // The texture repeats, the coordinates start at the repetition of the
  // first point, to stay in the range of the iterators of the TMU.
  const float s0 = std::floor((dot(face.points[0], face.s) + face.sOffset) / static_cast<float>(texture.width)) *
                   static_cast<float>(texture.width);
  const float t0 = std::floor((dot(face.points[0], face.t) + face.tOffset) / static_cast<float>(texture.height)) *
                   static_cast<float>(texture.height);
  polygon_.clear();
  for (const Vec3 &p : face.points) {
    const Vec3 q = p - eye_;
    const float s = dot(p, face.s) + face.sOffset, t = dot(p, face.t) + face.tOffset;
    ClipVertex v;
    v.right = dot(q, right_);
    v.up = dot(q, up_);
    v.depth = dot(q, forward_);
    v.s = (s - s0) * info.sScale;
    v.t = (t - t0) * info.tScale;
    if (face.lightmap.empty()) {
      v.ls = placement.s;
      v.lt = placement.t;
    } else {
      v.ls = placement.s + (s - face.lightmapS) / kLuxel + 0.5f;
      v.lt = placement.t + (t - face.lightmapT) / kLuxel + 0.5f;
    }
    light(v, face, info, s, t);
    polygon_.push_back(v);
  }
  drawPolygon(polygon_);
}

// The sky of GLQuake: the texture on a flattened dome around the eye.
void Scene::drawSky(const Face &face, const TextureInfo &info)
{
  skyPieces_.clear();
  subdivide(face.points, skyPieces_);
  for (const std::vector<Vec3> &piece : skyPieces_) {
    polygon_.clear();
    for (const Vec3 &p : piece) {
      const Vec3 q = p - eye_;
      Vec3 direction{q.x, q.y, 3.0f * q.z};
      const float scale = 6.0f * 63.0f / std::sqrt(dot(direction, direction));
      ClipVertex v;
      v.right = dot(q, right_);
      v.up = dot(q, up_);
      v.depth = dot(q, forward_);
      v.s = direction.x * scale * info.sScale;
      v.t = direction.y * scale * info.tScale;
      v.ls = unlit_.s;
      v.lt = unlit_.t;
      light(v, face, info, 0.0f, 0.0f);
      polygon_.push_back(v);
    }
    drawPolygon(polygon_);
  }
}

// The lightmap bilinear filtered at the vertex, with the brightness of
// loadLightmaps.
void Scene::light(ClipVertex &v, const Face &face, const TextureInfo &info, float s, float t) const
{
  float brightness = 1.0f;
  if (!face.lightmap.empty()) {
    const float x = std::clamp((s - face.lightmapS) / kLuxel, 0.0f, static_cast<float>(face.lightmapWidth - 1));
    const float y = std::clamp((t - face.lightmapT) / kLuxel, 0.0f, static_cast<float>(face.lightmapHeight - 1));
    const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
    const int x1 = std::min(x0 + 1, face.lightmapWidth - 1), y1 = std::min(y0 + 1, face.lightmapHeight - 1);
    auto at = [&face](int column, int row) {
      return static_cast<float>(face.lightmap[static_cast<std::size_t>(row * face.lightmapWidth + column)]);
    };
    const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
    const float top = at(x0, y0) + fx * (at(x1, y0) - at(x0, y0));
    const float bottom = at(x0, y1) + fx * (at(x1, y1) - at(x0, y1));
    brightness = std::min(2.0f * (top + fy * (bottom - top)) / 255.0f, 1.0f);
  }
  const bool gouraud = detail_ == Detail::kGouraud;
  v.r = brightness * (gouraud ? info.r : 255.0f);
  v.g = brightness * (gouraud ? info.g : 255.0f);
  v.b = brightness * (gouraud ? info.b : 255.0f);
}

void Scene::drawPolygon(std::vector<ClipVertex> &polygon)
{
  const float kx = 0.5f * width_ / focal_, ky = 0.5f * height_ / focal_;
  clip(polygon, scratch_, [](const ClipVertex &v) { return v.depth - kNear; });
  clip(polygon, scratch_, [kx](const ClipVertex &v) { return kx * v.depth - v.right; });
  clip(polygon, scratch_, [kx](const ClipVertex &v) { return kx * v.depth + v.right; });
  clip(polygon, scratch_, [ky](const ClipVertex &v) { return ky * v.depth - v.up; });
  clip(polygon, scratch_, [ky](const ClipVertex &v) { return ky * v.depth + v.up; });
  if (polygon.size() < 3) return;

  vertices_.clear();
  for (const ClipVertex &c : polygon) {
    const float oow = 1.0f / c.depth;
    Vertex v;
    v.x = std::clamp(0.5f * width_ + focal_ * c.right * oow, 0.0f, width_);
    v.y = std::clamp(0.5f * height_ - focal_ * c.up * oow, 0.0f, height_);
    v.ooz = 65535.0f * (1.0f - kNear * oow);  // in 1/w, as the setup interpolates it
    v.oow = oow;
    v.sow0 = c.s * oow;
    v.tow0 = c.t * oow;
    v.sow1 = c.ls * oow;
    v.tow1 = c.lt * oow;
    v.r = c.r;
    v.g = c.g;
    v.b = c.b;
    vertices_.push_back(v);
  }
  grDrawVertexArrayContiguous(GR_TRIANGLE_FAN, static_cast<FxU32>(vertices_.size()), vertices_.data(), sizeof(Vertex));
  facesDrawn_++;
  trianglesDrawn_ += static_cast<unsigned int>(vertices_.size()) - 2;
}

}  // namespace quake
