#include "bsp.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>

namespace quake {

namespace {

// The lumps of the file that are read.
enum Lump {
  kEntities = 0,
  kTextures = 2,
  kVertices = 3,
  kTexInfo = 6,
  kFaces = 7,
  kLighting = 8,
  kEdges = 12,
  kSurfEdges = 13,
  kModels = 14,
  kNumLumps = 15
};

constexpr std::int32_t kVersion = 29;
constexpr std::int32_t kTexSpecial = 1;  // texinfo flag of sky and liquids
constexpr int kLuxel = 16;               // texels between two lightmap samples

// Little endian reads from the file, which are bounds checked by the
// callers.
class Reader {
public:
  explicit Reader(const std::vector<std::uint8_t> &data) : data_(data) {}

  std::size_t size() const { return data_.size(); }
  std::int32_t i32(std::size_t at) const { return static_cast<std::int32_t>(u32(at)); }
  std::int16_t i16(std::size_t at) const { return static_cast<std::int16_t>(u16(at)); }
  std::uint16_t u16(std::size_t at) const
  {
    return static_cast<std::uint16_t>(data_[at] | (data_[at + 1] << 8));
  }
  std::uint32_t u32(std::size_t at) const
  {
    return data_[at] | (data_[at + 1] << 8) | (data_[at + 2] << 16) |
           (static_cast<std::uint32_t>(data_[at + 3]) << 24);
  }
  float f32(std::size_t at) const
  {
    const std::uint32_t bits = u32(at);
    float f;
    std::memcpy(&f, &bits, sizeof(f));
    return f;
  }
  Vec3 vec3(std::size_t at) const { return {f32(at), f32(at + 4), f32(at + 8)}; }
  const std::uint8_t *bytes(std::size_t at) const { return data_.data() + at; }

private:
  const std::vector<std::uint8_t> &data_;
};

struct LumpRange {
  std::size_t offset = 0, length = 0;

  // The number of records of the given size, 0 if the lump is not a whole
  // number of them.
  std::size_t count(std::size_t record) const { return (length % record == 0) ? length / record : 0; }
};

struct TexInfo {
  Vec3 s, t;
  float sOffset, tOffset;
  std::int32_t texture;
  std::int32_t flags;
};

using Entity = std::map<std::string, std::string>;

// The entity lump: blocks of "key" "value" pairs in braces.
std::vector<Entity> parseEntities(const char *text, std::size_t length)
{
  std::vector<Entity> entities;
  Entity entity;
  std::string key;
  bool haveKey = false;
  for (std::size_t i = 0; i < length && text[i] != '\0'; i++) {
    if (text[i] == '{') {
      entity.clear();
      haveKey = false;
    } else if (text[i] == '}') {
      entities.push_back(entity);
    } else if (text[i] == '"') {
      const std::size_t end = std::string(text + i + 1, length - i - 1).find('"');
      if (end == std::string::npos) break;
      std::string token(text + i + 1, end);
      i += end + 1;
      if (haveKey) {
        entity[key] = token;
      } else {
        key = token;
      }
      haveKey = !haveKey;
    }
  }
  return entities;
}

Vec3 parseVec3(const std::string &text)
{
  Vec3 v{};
  std::sscanf(text.c_str(), "%f %f %f", &v.x, &v.y, &v.z);
  return v;
}

double dot(Vec3 p, Vec3 axis) { return double(p.x) * axis.x + double(p.y) * axis.y + double(p.z) * axis.z; }

}  // namespace

bool Map::load(const std::string &path, std::string &error)
{
  std::FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    error = "cannot open " + path;
    return false;
  }
  std::vector<std::uint8_t> data;
  std::uint8_t buffer[65536];
  for (std::size_t n; (n = std::fread(buffer, 1, sizeof(buffer), file)) > 0;) {
    data.insert(data.end(), buffer, buffer + n);
  }
  std::fclose(file);
  return parse(data, error);
}

bool Map::parse(const std::vector<std::uint8_t> &bsp, std::string &error)
{
  textures.clear();
  faces.clear();
  cameras.clear();

  const Reader in(bsp);
  if (in.size() < 4 + 8 * kNumLumps || in.i32(0) != kVersion) {
    error = "not a Quake map of BSP version 29";
    return false;
  }
  LumpRange lumps[kNumLumps];
  for (int i = 0; i < kNumLumps; i++) {
    lumps[i].offset = in.u32(4 + 8 * i);
    lumps[i].length = in.u32(8 + 8 * i);
    if (lumps[i].offset > in.size() || lumps[i].length > in.size() - lumps[i].offset) {
      error = "lump " + std::to_string(i) + " is outside of the file";
      return false;
    }
  }

  // Textures: a count, the offsets of the textures, and the textures with
  // a name of 16 characters, the size, and the offsets of the 4 levels.
  const LumpRange &tex = lumps[kTextures];
  const std::size_t numTextures = (tex.length >= 4) ? in.u32(tex.offset) : 0;
  if (tex.length < 4 + 4 * numTextures) {
    error = "bad texture lump";
    return false;
  }
  std::vector<int> textureOf(numTextures, -1);
  for (std::size_t i = 0; i < numTextures; i++) {
    const std::int32_t offset = in.i32(tex.offset + 4 + 4 * i);
    if (offset < 0 || static_cast<std::size_t>(offset) + 40 > tex.length) continue;
    const std::size_t at = tex.offset + static_cast<std::size_t>(offset);
    Texture t;
    const char *name = reinterpret_cast<const char *>(in.bytes(at));
    t.name.assign(name, std::find(name, name + 16, '\0'));
    t.width = static_cast<int>(in.u32(at + 16));
    t.height = static_cast<int>(in.u32(at + 20));
    if (t.width <= 0 || t.height <= 0 || t.width % 16 || t.height % 16 || t.width > 1024 || t.height > 1024) continue;
    bool complete = true;
    for (int level = 0; level < 4; level++) {
      const std::size_t size = static_cast<std::size_t>(t.width >> level) * static_cast<std::size_t>(t.height >> level);
      const std::size_t start = in.u32(at + 24 + 4 * level);
      // Textures of the wad files are not in the map, their offsets are 0.
      if (start == 0 || static_cast<std::size_t>(offset) + start + size > tex.length) {
        complete = false;
        break;
      }
      t.levels[level].assign(in.bytes(at + start), in.bytes(at + start) + size);
    }
    if (!complete) continue;
    textureOf[i] = static_cast<int>(textures.size());
    textures.push_back(std::move(t));
  }

  const std::size_t numVertices = lumps[kVertices].count(12);
  const std::size_t numEdges = lumps[kEdges].count(4);
  const std::size_t numSurfEdges = lumps[kSurfEdges].count(4);
  const std::size_t numTexInfos = lumps[kTexInfo].count(40);
  const std::size_t numFaces = lumps[kFaces].count(20);
  const std::size_t numModels = lumps[kModels].count(64);
  if (numModels == 0) {
    error = "the map has no models";
    return false;
  }

  std::vector<TexInfo> texInfos(numTexInfos);
  for (std::size_t i = 0; i < numTexInfos; i++) {
    const std::size_t at = lumps[kTexInfo].offset + 40 * i;
    texInfos[i] = {in.vec3(at), in.vec3(at + 16), in.f32(at + 12), in.f32(at + 28), in.i32(at + 32), in.i32(at + 36)};
  }

  // A face: plane, side, first surfedge, number of edges, texinfo, 4 light
  // styles and the offset of the lightmap.
  auto addFace = [&](std::size_t index, Vec3 origin) {
    const std::size_t at = lumps[kFaces].offset + 20 * index;
    const std::size_t firstEdge = in.u32(at + 4);
    const std::size_t numFaceEdges = static_cast<std::uint16_t>(in.i16(at + 8));
    const std::size_t texInfo = static_cast<std::uint16_t>(in.i16(at + 10));
    const std::uint8_t style = *in.bytes(at + 12);
    const std::int32_t lightOffset = in.i32(at + 16);
    if (numFaceEdges < 3 || firstEdge + numFaceEdges > numSurfEdges || texInfo >= numTexInfos) return;

    const TexInfo &info = texInfos[texInfo];
    Face face;
    face.s = info.s;
    face.t = info.t;
    face.sOffset = info.sOffset;
    face.tOffset = info.tOffset;
    face.special = (info.flags & kTexSpecial) != 0;
    if (info.texture >= 0 && static_cast<std::size_t>(info.texture) < numTextures) {
      face.texture = textureOf[static_cast<std::size_t>(info.texture)];
    }
    for (std::size_t e = 0; e < numFaceEdges; e++) {
      const std::int32_t surfEdge = in.i32(lumps[kSurfEdges].offset + 4 * (firstEdge + e));
      const std::size_t edge = static_cast<std::size_t>(std::abs(surfEdge));
      if (edge >= numEdges) return;
      const std::size_t vertex = in.u16(lumps[kEdges].offset + 4 * edge + ((surfEdge < 0) ? 2 : 0));
      if (vertex >= numVertices) return;
      const Vec3 p = in.vec3(lumps[kVertices].offset + 12 * vertex);
      face.points.push_back({p.x + origin.x, p.y + origin.y, p.z + origin.z});
    }

    // The lightmap covers the texels of the face, on a grid of 16 texels
    // that starts at a multiple of 16.
    if (!face.special && style != 255 && lightOffset >= 0) {
      double minS = 1e30, maxS = -1e30, minT = 1e30, maxT = -1e30;
      for (const Vec3 &p : face.points) {
        const Vec3 q{p.x - origin.x, p.y - origin.y, p.z - origin.z};
        const double s = dot(q, info.s) + info.sOffset, t = dot(q, info.t) + info.tOffset;
        minS = std::min(minS, s);
        maxS = std::max(maxS, s);
        minT = std::min(minT, t);
        maxT = std::max(maxT, t);
      }
      const int s0 = static_cast<int>(std::floor(minS / kLuxel)), s1 = static_cast<int>(std::ceil(maxS / kLuxel));
      const int t0 = static_cast<int>(std::floor(minT / kLuxel)), t1 = static_cast<int>(std::ceil(maxT / kLuxel));
      const int width = s1 - s0 + 1, height = t1 - t0 + 1;
      const std::size_t size = static_cast<std::size_t>(width) * static_cast<std::size_t>(height);
      if (width > 0 && height > 0 && width <= 64 && height <= 64 &&
          static_cast<std::size_t>(lightOffset) + size <= lumps[kLighting].length) {
        face.lightmapWidth = width;
        face.lightmapHeight = height;
        face.lightmapS = static_cast<float>(s0 * kLuxel);
        face.lightmapT = static_cast<float>(t0 * kLuxel);
        const std::uint8_t *light = in.bytes(lumps[kLighting].offset + static_cast<std::size_t>(lightOffset));
        face.lightmap.assign(light, light + size);
      }
    }
    faces.push_back(std::move(face));
  };

  // A model: bounds, origin, 4 head nodes, visible leaves, first face and
  // number of faces.
  auto addModel = [&](std::size_t model, Vec3 origin) {
    if (model >= numModels) return;
    const std::size_t at = lumps[kModels].offset + 64 * model;
    const std::size_t first = in.u32(at + 56), count = in.u32(at + 60);
    if (first > numFaces || count > numFaces - first) return;
    for (std::size_t i = first; i < first + count; i++) addFace(i, origin);
  };

  addModel(0, {0, 0, 0});
  const std::vector<Entity> entities = parseEntities(
      reinterpret_cast<const char *>(in.bytes(lumps[kEntities].offset)), lumps[kEntities].length);
  Camera start;
  bool haveStart = false;
  for (const Entity &entity : entities) {
    auto value = [&](const char *key) {
      const auto it = entity.find(key);
      return (it != entity.end()) ? it->second : std::string();
    };
    const std::string name = value("classname");
    const std::string model = value("model");
    if (name.compare(0, 5, "func_") == 0 && model.size() > 1 && model[0] == '*') {
      addModel(static_cast<std::size_t>(std::atoi(model.c_str() + 1)), parseVec3(value("origin")));
    } else if (name == "info_intermission") {
      const Vec3 angles = parseVec3(value("mangle"));
      cameras.push_back({parseVec3(value("origin")), angles.x, angles.y});
    } else if (name == "info_player_start" && !haveStart) {
      const Vec3 origin = parseVec3(value("origin"));
      start = {{origin.x, origin.y, origin.z + 22.0f}, 0.0f, static_cast<float>(std::atof(value("angle").c_str()))};
      haveStart = true;
    }
  }
  if (haveStart) cameras.push_back(start);
  return true;
}

bool loadPalette(const std::string &path, Palette &palette, std::string &error)
{
  std::FILE *file = std::fopen(path.c_str(), "rb");
  if (file == nullptr) {
    error = "cannot open " + path;
    return false;
  }
  const bool ok = std::fread(palette.data(), 1, palette.size(), file) == palette.size();
  std::fclose(file);
  if (!ok) error = path + " is not a palette of 256 colors";
  return ok;
}

}  // namespace quake
