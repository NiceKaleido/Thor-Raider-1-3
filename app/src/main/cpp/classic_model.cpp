#include "classic_model.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>

namespace thor {

namespace {

struct Reader {
    const std::vector<uint8_t>& d;
    size_t p = 0;
    bool ok = true;
    template <typename T> T get() {
        T v{};
        if (p + sizeof(T) > d.size()) {
            ok = false;
            p = d.size();
            return v;
        }
        std::memcpy(&v, d.data() + p, sizeof(T));
        p += sizeof(T);
        return v;
    }
    void skip(size_t n) {
        if (p + n > d.size()) {
            ok = false;
            p = d.size();
        } else {
            p += n;
        }
    }
    const uint8_t* at(size_t n) {
        if (p + n > d.size()) {
            ok = false;
            return nullptr;
        }
        const uint8_t* r = d.data() + p;
        p += n;
        return r;
    }
};

struct Moveable {
    uint16_t meshes = 0, start = 0;
    uint32_t tree = 0, frame = 0;
};

struct ObjectTexture {
    uint16_t tile = 0;
    float uv[4][2] = {};
    bool transparent = false;
};

struct RoomFace {
    uint16_t idx[4];
    uint16_t texture;
    int count;
};

struct LevelRoom {
    int x = 0, z = 0, yBottom = 0, yTop = 0;
    int zs = 0, xs = 0;
    int flags = 0;
    std::vector<int16_t> vx, vy, vz;
    std::vector<RoomFace> faces;
    std::vector<int8_t> floor;
    std::vector<uint8_t> below;
    std::vector<uint16_t> fd;
};

struct Level {
    int game = 0;
    std::vector<LevelRoom> rooms;
    std::vector<uint16_t> floorData;
    uint32_t tiles = 0;
    std::vector<uint8_t> tile8;
    std::vector<uint16_t> tile16;
    std::array<uint8_t, 768> palette{};
    std::vector<uint16_t> meshData;
    std::vector<uint32_t> meshPointers;
    std::vector<int32_t> meshTrees;
    std::vector<uint16_t> frames;
    std::map<uint32_t, Moveable> moveables;
    std::vector<ObjectTexture> objectTextures;
    struct SpriteTexture {
        int tile, x, y, w, h;
    };
    std::vector<SpriteTexture> spriteTextures;
    std::map<int32_t, int> spriteSequences; // object id -> first sprite texture
};

void readRooms(Reader& r, int game, Level& lv) {
    uint16_t rooms = r.get<uint16_t>();
    lv.rooms.resize(rooms);
    for (int i = 0; i < rooms && r.ok; ++i) {
        LevelRoom& room = lv.rooms[size_t(i)];
        room.x = r.get<int32_t>();
        room.z = r.get<int32_t>();
        room.yBottom = r.get<int32_t>();
        room.yTop = r.get<int32_t>();
        uint32_t words = r.get<uint32_t>();
        size_t end = r.p + size_t(words) * 2;
        int nv = r.get<int16_t>();
        int vwords = game == 1 ? 4 : 6;
        for (int v = 0; v < nv && r.ok && r.p < end; ++v) {
            room.vx.push_back(r.get<int16_t>());
            room.vy.push_back(r.get<int16_t>());
            room.vz.push_back(r.get<int16_t>());
            r.skip(size_t(vwords - 3) * 2);
        }
        for (int pass = 0; pass < 2 && r.ok && r.p < end; ++pass) {
            int n = r.get<int16_t>();
            int count = pass == 0 ? 4 : 3;
            for (int f = 0; f < n && r.ok; ++f) {
                RoomFace face{};
                face.count = count;
                for (int k = 0; k < count; ++k) face.idx[k] = r.get<uint16_t>();
                face.texture = r.get<uint16_t>();
                room.faces.push_back(face);
            }
        }
        r.p = std::min(end, r.d.size());
        uint16_t portals = r.get<uint16_t>();
        r.skip(size_t(portals) * 32);
        room.zs = r.get<uint16_t>();
        room.xs = r.get<uint16_t>();
        size_t sectors = size_t(room.zs) * size_t(room.xs);
        room.floor.resize(sectors);
        room.below.resize(sectors);
        room.fd.resize(sectors);
        for (size_t k = 0; k < sectors && r.ok; ++k) {
            room.fd[k] = r.get<uint16_t>();
            r.skip(2);
            room.below[k] = r.get<uint8_t>();
            room.floor[k] = r.get<int8_t>();
            r.skip(2);
        }
        if (game == 1) {
            r.skip(2);
            r.skip(size_t(r.get<uint16_t>()) * 18);
            r.skip(size_t(r.get<uint16_t>()) * 18);
            r.skip(2);
            room.flags = r.get<int16_t>();
        } else if (game == 2) {
            r.skip(6);
            r.skip(size_t(r.get<uint16_t>()) * 24);
            r.skip(size_t(r.get<uint16_t>()) * 20);
            r.skip(2);
            room.flags = r.get<int16_t>();
        } else {
            r.skip(4);
            r.skip(size_t(r.get<uint16_t>()) * 24);
            r.skip(size_t(r.get<uint16_t>()) * 20);
            r.skip(2);
            room.flags = r.get<int16_t>();
            r.skip(3);
        }
    }
}

void readObjectTextures(Reader& r, Level& lv) {
    uint32_t n = r.get<uint32_t>();
    lv.objectTextures.resize(n);
    for (uint32_t i = 0; i < n && r.ok; ++i) {
        ObjectTexture& t = lv.objectTextures[i];
        uint16_t attr = r.get<uint16_t>();
        t.transparent = attr != 0;
        t.tile = r.get<uint16_t>() & 0x7fff;
        for (int k = 0; k < 4; ++k) {
            uint8_t xc = r.get<uint8_t>(), xp = r.get<uint8_t>(), yc = r.get<uint8_t>(), yp = r.get<uint8_t>();
            t.uv[k][0] = (float(xp) + (xc >= 128 ? 1.0f : 0.0f)) / 256.0f;
            t.uv[k][1] = (float(yp) + (yc >= 128 ? 1.0f : 0.0f)) / 256.0f;
        }
    }
}

bool parseLevel(const std::vector<uint8_t>& d, int game, Level& lv, std::string* error) {
    Reader r{d};
    lv.game = game;
    uint32_t version = r.get<uint32_t>();
    if (game == 1 && version != 0x20) {
        if (error) *error = "not a TR1 level";
        return false;
    }
    if (game >= 2) {
        const uint8_t* pal = r.at(768);
        if (pal) std::memcpy(lv.palette.data(), pal, 768);
        r.skip(1024);
    }
    lv.tiles = r.get<uint32_t>();
    if (lv.tiles == 0 || lv.tiles > 64) {
        if (error) *error = "bad texture count";
        return false;
    }
    const uint8_t* t8 = r.at(size_t(lv.tiles) * 65536);
    if (t8) lv.tile8.assign(t8, t8 + size_t(lv.tiles) * 65536);
    if (game >= 2) {
        const uint8_t* t16 = r.at(size_t(lv.tiles) * 131072);
        if (t16) {
            lv.tile16.resize(size_t(lv.tiles) * 65536);
            std::memcpy(lv.tile16.data(), t16, size_t(lv.tiles) * 131072);
        }
    }
    r.skip(4);
    readRooms(r, game, lv);
    uint32_t fdWords = r.get<uint32_t>();
    lv.floorData.resize(fdWords);
    if (const uint8_t* fdp = r.at(size_t(fdWords) * 2)) std::memcpy(lv.floorData.data(), fdp, size_t(fdWords) * 2);
    uint32_t meshWords = r.get<uint32_t>();
    lv.meshData.resize(meshWords);
    if (const uint8_t* m = r.at(size_t(meshWords) * 2)) std::memcpy(lv.meshData.data(), m, size_t(meshWords) * 2);
    uint32_t pointers = r.get<uint32_t>();
    lv.meshPointers.resize(pointers);
    if (const uint8_t* m = r.at(size_t(pointers) * 4)) std::memcpy(lv.meshPointers.data(), m, size_t(pointers) * 4);
    r.skip(size_t(r.get<uint32_t>()) * 32);
    r.skip(size_t(r.get<uint32_t>()) * 6);
    r.skip(size_t(r.get<uint32_t>()) * 8);
    r.skip(size_t(r.get<uint32_t>()) * 2);
    uint32_t trees = r.get<uint32_t>();
    lv.meshTrees.resize(trees);
    if (const uint8_t* m = r.at(size_t(trees) * 4)) std::memcpy(lv.meshTrees.data(), m, size_t(trees) * 4);
    uint32_t frames = r.get<uint32_t>();
    lv.frames.resize(frames);
    if (const uint8_t* m = r.at(size_t(frames) * 2)) std::memcpy(lv.frames.data(), m, size_t(frames) * 2);
    uint32_t moveables = r.get<uint32_t>();
    for (uint32_t i = 0; i < moveables && r.ok; ++i) {
        uint32_t id = r.get<uint32_t>();
        Moveable mv;
        mv.meshes = r.get<uint16_t>();
        mv.start = r.get<uint16_t>();
        mv.tree = r.get<uint32_t>();
        mv.frame = r.get<uint32_t>();
        r.skip(2);
        lv.moveables[id] = mv;
    }
    r.skip(size_t(r.get<uint32_t>()) * 32);
    if (game <= 2) readObjectTextures(r, lv);
    uint32_t spriteTex = r.get<uint32_t>();
    for (uint32_t i = 0; i < spriteTex && r.ok; ++i) {
        Level::SpriteTexture t{};
        t.tile = r.get<uint16_t>() & 0x7fff;
        t.x = r.get<uint8_t>();
        t.y = r.get<uint8_t>();
        t.w = (r.get<uint16_t>() + 1) / 256;
        t.h = (r.get<uint16_t>() + 1) / 256;
        r.skip(8);
        lv.spriteTextures.push_back(t);
    }
    uint32_t spriteSeq = r.get<uint32_t>();
    for (uint32_t i = 0; i < spriteSeq && r.ok; ++i) {
        int32_t id = r.get<int32_t>();
        r.skip(2);
        int16_t offset = r.get<int16_t>();
        lv.spriteSequences[id] = offset;
    }
    r.skip(size_t(r.get<uint32_t>()) * 16);
    r.skip(size_t(r.get<uint32_t>()) * 16);
    uint32_t boxes = r.get<uint32_t>();
    r.skip(size_t(boxes) * (game == 1 ? 20 : 8));
    r.skip(size_t(r.get<uint32_t>()) * 2);
    r.skip(size_t(boxes) * (game == 1 ? 12 : 20));
    r.skip(size_t(r.get<uint32_t>()) * 2);
    if (game == 3) readObjectTextures(r, lv);
    if (game == 1) {
        r.skip(size_t(r.get<uint32_t>()) * 22);
        r.skip(8192);
        if (const uint8_t* pal = r.at(768)) std::memcpy(lv.palette.data(), pal, 768);
    }
    if (!r.ok || lv.objectTextures.empty()) {
        if (error) *error = "level parse failed";
        return false;
    }
    return true;
}

struct Mat {
    float m[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    void translate(float x, float y, float z) {
        m[3] += m[0] * x + m[1] * y + m[2] * z;
        m[7] += m[4] * x + m[5] * y + m[6] * z;
        m[11] += m[8] * x + m[9] * y + m[10] * z;
    }
    void mul3(const float r[9]) {
        float o[12];
        for (int i = 0; i < 3; ++i) {
            for (int j = 0; j < 3; ++j) o[i * 4 + j] = m[i * 4] * r[j] + m[i * 4 + 1] * r[3 + j] + m[i * 4 + 2] * r[6 + j];
            o[i * 4 + 3] = m[i * 4 + 3];
        }
        std::memcpy(m, o, sizeof m);
    }
    void rotYXZ(float y, float x, float z) {
        float cy = std::cos(y), sy = std::sin(y), cx = std::cos(x), sx = std::sin(x), cz = std::cos(z), sz = std::sin(z);
        const float ry[9] = {cy, 0, sy, 0, 1, 0, -sy, 0, cy};
        const float rx[9] = {1, 0, 0, 0, cx, -sx, 0, sx, cx};
        const float rz[9] = {cz, -sz, 0, sz, cz, 0, 0, 0, 1};
        mul3(ry);
        mul3(rx);
        mul3(rz);
    }
    void apply(const float v[3], float out[3]) const {
        for (int i = 0; i < 3; ++i) out[i] = m[i * 4] * v[0] + m[i * 4 + 1] * v[1] + m[i * 4 + 2] * v[2] + m[i * 4 + 3];
    }
};

constexpr float kAngle = 3.14159265f * 2.0f / 1024.0f;

struct Face {
    float pos[3][3];
    float uv[3][2];
    int texture;
    bool alpha;
};

void addMesh(const Level& lv, uint32_t meshIndex, const Mat& mat, std::vector<Face>& faces) {
    if (meshIndex >= lv.meshPointers.size()) return;
    size_t w = lv.meshPointers[meshIndex] / 2;
    auto word = [&](size_t i) -> uint16_t { return i < lv.meshData.size() ? lv.meshData[i] : 0; };
    w += 5;
    int nv = int16_t(word(w++));
    if (nv <= 0 || nv > 4096) return;
    std::vector<std::array<float, 3>> verts(static_cast<size_t>(nv));
    for (int i = 0; i < nv; ++i) {
        float v[3] = {float(int16_t(word(w))), float(int16_t(word(w + 1))), float(int16_t(word(w + 2)))};
        w += 3;
        float o[3];
        mat.apply(v, o);
        verts[size_t(i)] = {o[0], -o[1], o[2]};
    }
    int nn = int16_t(word(w++));
    w += nn > 0 ? size_t(nn) * 3 : size_t(-nn);
    auto emit = [&](const uint16_t* idx, int count, uint16_t tex, bool textured) {
        int tri[2][3] = {{0, 1, 2}, {0, 2, 3}};
        for (int t = 0; t < (count == 4 ? 2 : 1); ++t) {
            Face f{};
            bool okFace = true;
            for (int k = 0; k < 3; ++k) {
                int vi = idx[tri[t][k]];
                if (vi >= nv) okFace = false;
                else std::memcpy(f.pos[k], verts[size_t(vi)].data(), sizeof f.pos[k]);
            }
            if (!okFace) continue;
            if (textured) {
                uint16_t ti = tex & 0x7fff;
                if (ti >= lv.objectTextures.size()) continue;
                const ObjectTexture& ot = lv.objectTextures[ti];
                for (int k = 0; k < 3; ++k) std::memcpy(f.uv[k], ot.uv[tri[t][k]], sizeof f.uv[k]);
                f.texture = ot.tile;
                f.alpha = true;
            } else {
                int pi = tex & 0xff;
                float u = (float(pi % 16) + 0.5f) / 16.0f, v = (float(pi / 16) + 0.5f) / 16.0f;
                for (auto& uv : f.uv) {
                    uv[0] = u;
                    uv[1] = v;
                }
                f.texture = -1;
                f.alpha = false;
            }
            faces.push_back(f);
        }
    };
    for (int pass = 0; pass < 4; ++pass) {
        int count = pass % 2 == 0 ? 4 : 3;
        int n = int16_t(word(w++));
        if (n < 0 || n > 8192) return;
        for (int i = 0; i < n; ++i) {
            uint16_t idx[4] = {word(w), word(w + 1), word(w + 2), count == 4 ? word(w + 3) : uint16_t(0)};
            uint16_t tex = word(w + size_t(count));
            w += size_t(count) + 1;
            emit(idx, count, tex, pass < 2);
        }
    }
}

std::vector<uint8_t> tileRgba(const Level& lv, int tile) {
    std::vector<uint8_t> out(256 * 256 * 4, 0);
    if (tile < 0 || uint32_t(tile) >= lv.tiles) return out;
    if (!lv.tile16.empty()) {
        const uint16_t* src = lv.tile16.data() + size_t(tile) * 65536;
        for (size_t i = 0; i < 65536; ++i) {
            uint16_t c = src[i];
            out[i * 4] = uint8_t(((c >> 10) & 31) * 255 / 31);
            out[i * 4 + 1] = uint8_t(((c >> 5) & 31) * 255 / 31);
            out[i * 4 + 2] = uint8_t((c & 31) * 255 / 31);
            out[i * 4 + 3] = (c & 0x8000) ? 255 : 0;
        }
    } else {
        const uint8_t* src = lv.tile8.data() + size_t(tile) * 65536;
        for (size_t i = 0; i < 65536; ++i) {
            uint8_t p = src[i];
            for (int k = 0; k < 3; ++k) out[i * 4 + size_t(k)] = uint8_t(std::min(255, lv.palette[size_t(p) * 3 + size_t(k)] * 4));
            out[i * 4 + 3] = p ? 255 : 0;
        }
    }
    return out;
}

std::mutex gLevelMu;
std::map<std::string, std::shared_ptr<Level>> gLevels;

std::shared_ptr<Level> level(const std::string& path, int game, std::string* error) {
    std::lock_guard g(gLevelMu);
    auto it = gLevels.find(path);
    if (it != gLevels.end()) return it->second;
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    auto lv = std::make_shared<Level>();
    if (d.empty() || !parseLevel(d, game, *lv, error)) return nullptr;
    if (gLevels.size() > 2) gLevels.clear();
    gLevels[path] = lv;
    return lv;
}

}

bool loadClassicModel(const std::string& levelPath, int game, uint32_t objectId, TrmModel& out, std::string* error) {
    std::shared_ptr<Level> lv = level(levelPath, game, error);
    if (!lv) return false;
    auto it = lv->moveables.find(objectId);
    if (it == lv->moveables.end() || it->second.meshes == 0) {
        if (error) *error = "object not in level";
        return false;
    }
    const Moveable& mv = it->second;
    size_t f = mv.frame / 2;
    auto fw = [&](size_t i) -> uint16_t { return i < lv->frames.size() ? lv->frames[i] : 0; };
    float off[3] = {float(int16_t(fw(f + 6))), float(int16_t(fw(f + 7))), float(int16_t(fw(f + 8)))};
    size_t rp = f + 9 + (game == 1 ? 1 : 0);
    auto rotation = [&](float r[3]) {
        uint16_t a = fw(rp), b = fw(rp + 1);
        if (game == 1) std::swap(a, b);
        int axis = game == 1 ? 0 : (a & 0xc000) >> 14;
        if (axis == 0) {
            r[0] = float((a & 0x3ff0) >> 4) * kAngle;
            r[1] = float(((a & 0xf) << 6) | ((b & 0xfc00) >> 10)) * kAngle;
            r[2] = float(b & 0x3ff) * kAngle;
            rp += 2;
        } else {
            r[0] = r[1] = r[2] = 0;
            r[axis - 1] = float(a & 0x3ff) * kAngle;
            rp += 1;
        }
    };
    std::vector<Face> faces;
    Mat mat;
    std::vector<Mat> stack;
    mat.translate(off[0], off[1], off[2]);
    float rot[3];
    rotation(rot);
    mat.rotYXZ(rot[1], rot[0], rot[2]);
    addMesh(*lv, mv.start, mat, faces);
    for (uint16_t i = 1; i < mv.meshes; ++i) {
        size_t t = mv.tree + size_t(i - 1) * 4;
        if (t + 3 >= lv->meshTrees.size()) break;
        int32_t flags = lv->meshTrees[t];
        if ((flags & 1) && !stack.empty()) {
            mat = stack.back();
            stack.pop_back();
        }
        if (flags & 2) stack.push_back(mat);
        mat.translate(float(lv->meshTrees[t + 1]), float(lv->meshTrees[t + 2]), float(lv->meshTrees[t + 3]));
        rotation(rot);
        mat.rotYXZ(rot[1], rot[0], rot[2]);
        addMesh(*lv, uint32_t(mv.start + i), mat, faces);
    }
    if (faces.empty()) {
        if (error) *error = "object has no faces";
        return false;
    }
    std::map<int, std::vector<const Face*>> byTexture;
    for (const Face& fc : faces) byTexture[fc.texture].push_back(&fc);
    out = TrmModel{};
    out.alphaTest = true;
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    for (auto& [tex, list] : byTexture) {
        TrmTexture t;
        t.width = tex < 0 ? 16 : 256;
        t.height = t.width;
        if (tex < 0) {
            t.rgba.resize(16 * 16 * 4);
            for (int i = 0; i < 256; ++i) {
                for (int k = 0; k < 3; ++k) t.rgba[size_t(i) * 4 + size_t(k)] = uint8_t(std::min(255, lv->palette[size_t(i) * 3 + size_t(k)] * 4));
                t.rgba[size_t(i) * 4 + 3] = 255;
            }
        } else {
            t.rgba = tileRgba(*lv, tex);
        }
        out.groups.push_back({uint32_t(out.indices.size()), int(out.textures.size())});
        out.textures.push_back(std::move(t));
        for (const Face* fc : list) {
            float e1[3], e2[3], n[3];
            for (int k = 0; k < 3; ++k) {
                e1[k] = fc->pos[1][k] - fc->pos[0][k];
                e2[k] = fc->pos[2][k] - fc->pos[0][k];
            }
            n[0] = e1[1] * e2[2] - e1[2] * e2[1];
            n[1] = e1[2] * e2[0] - e1[0] * e2[2];
            n[2] = e1[0] * e2[1] - e1[1] * e2[0];
            float len = std::sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
            if (len > 0)
                for (float& c : n) c /= len;
            for (int k = 0; k < 3; ++k) {
                if (out.vertices.size() >= 65535) break;
                TrmVertex v{};
                std::memcpy(v.pos, fc->pos[k], sizeof v.pos);
                std::memcpy(v.normal, n, sizeof v.normal);
                v.pos[0] = -v.pos[0];
                v.normal[0] = -v.normal[0];
                std::memcpy(v.uv, fc->uv[k], sizeof v.uv);
                for (int c = 0; c < 3; ++c) {
                    mn[c] = std::min(mn[c], v.pos[c]);
                    mx[c] = std::max(mx[c], v.pos[c]);
                }
                out.indices.push_back(uint16_t(out.vertices.size()));
                out.vertices.push_back(v);
            }
        }
    }
    for (int k = 0; k < 3; ++k) out.center[k] = (mn[k] + mx[k]) * 0.5f;
    out.radius = 1;
    for (const auto& v : out.vertices) {
        float dx = v.pos[0] - out.center[0], dy = v.pos[1] - out.center[1], dz = v.pos[2] - out.center[2];
        out.radius = std::max(out.radius, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    return true;
}

}

namespace thor {

namespace {

struct MapFloor {
    int comp = -1;
    int h = 0;
    int room = 0;
    int tex = -1;
    float uv[4][2] = {};
    bool water = false;
    uint32_t color = 0xff8c7a5a;
};

struct Component {
    double sum = 0;
    int count = 0;
    bool water = false;
    int mean() const { return count ? int(sum / count) : 0; }
};

struct LevelGrid {
    std::map<int64_t, std::vector<MapFloor>> cells;
    std::vector<Component> comps;
    std::map<int, std::vector<uint8_t>> tiles;
    int minX = 0, maxX = 0, minZ = 0, maxZ = 0;
};

int64_t cellKey(int x, int z) { return (int64_t(x) << 32) | uint32_t(z); }

std::mutex gGridMu;
std::string gGridPath;
std::shared_ptr<LevelGrid> gGrid;
std::shared_ptr<Level> gGridLevel;

const std::vector<uint8_t>& tilePixels(LevelGrid& g, const Level& lv, int tile) {
    auto it = g.tiles.find(tile);
    if (it != g.tiles.end()) return it->second;
    return g.tiles[tile] = tileRgba(lv, tile);
}

uint32_t sample(LevelGrid& g, const Level& lv, const MapFloor& f, float u, float v) {
    if (f.tex < 0) return f.color;
    const std::vector<uint8_t>& px = tilePixels(g, lv, f.tex);
    float tu = (f.uv[0][0] * (1 - u) + f.uv[1][0] * u) * (1 - v) + (f.uv[3][0] * (1 - u) + f.uv[2][0] * u) * v;
    float tv = (f.uv[0][1] * (1 - u) + f.uv[1][1] * u) * (1 - v) + (f.uv[3][1] * (1 - u) + f.uv[2][1] * u) * v;
    int x = std::clamp(int(tu * 256), 0, 255), y = std::clamp(int(tv * 256), 0, 255);
    const uint8_t* p = &px[(size_t(y) * 256 + size_t(x)) * 4];
    return 0xff000000u | (uint32_t(p[0]) << 16) | (uint32_t(p[1]) << 8) | p[2];
}

std::shared_ptr<LevelGrid> buildGrid(const Level& lv) {
    auto g = std::make_shared<LevelGrid>();
    bool first = true;
    for (size_t ri = 0; ri < lv.rooms.size(); ++ri) {
        const LevelRoom& r = lv.rooms[ri];
        std::map<int, const RoomFace*> faceFor;
        std::map<int, float> faceErr;
        for (const RoomFace& f : r.faces) {
            float cx = 0, cz = 0, cy = 0, mn = 1e9f, mx = -1e9f;
            bool ok = true;
            for (int k = 0; k < f.count; ++k) {
                if (f.idx[k] >= r.vx.size()) ok = false;
                else {
                    cx += r.vx[f.idx[k]];
                    cz += r.vz[f.idx[k]];
                    cy += r.vy[f.idx[k]];
                    mn = std::min(mn, float(r.vy[f.idx[k]]));
                    mx = std::max(mx, float(r.vy[f.idx[k]]));
                }
            }
            if (!ok || mx - mn > 2048) continue;
            cx /= float(f.count);
            cz /= float(f.count);
            cy /= float(f.count);
            int xi = int(cx) / 1024, zi = int(cz) / 1024;
            if (xi < 0 || zi < 0 || xi >= r.xs || zi >= r.zs) continue;
            int idx = zi + xi * r.zs;
            int fl = int(r.floor[size_t(idx)]) * 256;
            float err = std::fabs(cy - float(fl)) + (mx - mn) * 0.25f + (f.count == 4 ? 0.0f : 64.0f);
            if (std::fabs(cy - float(fl)) > 1024) continue;
            auto prev = faceErr.find(idx);
            if (prev == faceErr.end() || err < prev->second) {
                faceFor[idx] = &f;
                faceErr[idx] = err;
            }
        }
        for (int xi = 1; xi + 1 < r.xs; ++xi)
            for (int zi = 1; zi + 1 < r.zs; ++zi) {
                size_t idx = size_t(zi + xi * r.zs);
                if (r.floor[idx] == -127 || r.below[idx] != 255) continue;
                MapFloor mf;
                mf.h = int(r.floor[idx]) * 256;
                mf.room = int(ri);
                mf.water = (r.flags & 1) != 0;
                auto fit = faceFor.find(int(idx));
                if (fit != faceFor.end()) {
                    const RoomFace& f = *fit->second;
                    uint16_t ti = f.texture & 0x7fff;
                    if (ti < lv.objectTextures.size()) {
                        const ObjectTexture& ot = lv.objectTextures[ti];
                        mf.tex = ot.tile;
                        const float corners[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
                        for (int c = 0; c < 4; ++c) {
                            float wx = float(xi + corners[c][0]) * 1024, wz = float(zi + corners[c][1]) * 1024;
                            int best = 0;
                            float bd = 1e18f;
                            for (int k = 0; k < f.count; ++k) {
                                float dx = r.vx[f.idx[k]] - wx, dz = r.vz[f.idx[k]] - wz;
                                if (dx * dx + dz * dz < bd) {
                                    bd = dx * dx + dz * dz;
                                    best = k;
                                }
                            }
                            mf.uv[c][0] = ot.uv[best][0];
                            mf.uv[c][1] = ot.uv[best][1];
                        }
                    }
                }
                int cx = r.x / 1024 + xi, cz = r.z / 1024 + zi;
                auto& list = g->cells[cellKey(cx, cz)];
                bool dup = false;
                for (auto& e : list)
                    if (std::abs(e.h - mf.h) < 128) dup = true;
                if (dup) continue;
                if (mf.tex >= 0) mf.color = sample(*g, lv, mf, 0.5f, 0.5f);
                list.push_back(mf);
                if (first) {
                    g->minX = g->maxX = cx;
                    g->minZ = g->maxZ = cz;
                    first = false;
                }
                g->minX = std::min(g->minX, cx);
                g->maxX = std::max(g->maxX, cx);
                g->minZ = std::min(g->minZ, cz);
                g->maxZ = std::max(g->maxZ, cz);
            }
    }
    for (auto& [k, list] : g->cells)
        for (size_t fi = 0; fi < list.size(); ++fi) {
            if (list[fi].comp >= 0) continue;
            int id = int(g->comps.size());
            g->comps.push_back({});
            std::vector<std::pair<int64_t, size_t>> queue{{k, fi}};
            list[fi].comp = id;
            for (size_t qi = 0; qi < queue.size(); ++qi) {
                auto [ck, cf] = queue[qi];
                MapFloor& f = g->cells[ck][cf];
                Component& c = g->comps[size_t(id)];
                c.sum += f.h;
                ++c.count;
                c.water = c.water || f.water;
                int x = int(ck >> 32), z = int(int32_t(uint32_t(ck)));
                const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
                for (auto& dd : d) {
                    auto it = g->cells.find(cellKey(x + dd[0], z + dd[1]));
                    if (it == g->cells.end()) continue;
                    size_t best = SIZE_MAX;
                    int bestD = 1 << 30;
                    for (size_t j = 0; j < it->second.size(); ++j) {
                        int dh = std::abs(it->second[j].h - f.h);
                        if (dh < bestD) {
                            bestD = dh;
                            best = j;
                        }
                    }
                    if (best == SIZE_MAX || bestD > 768 || it->second[best].water != f.water || it->second[best].comp >= 0) continue;
                    it->second[best].comp = id;
                    queue.push_back({it->first, best});
                }
            }
        }
    return g;
}

const MapFloor* nearestFloor(const LevelGrid& g, int cx, int cz, int y) {
    auto it = g.cells.find(cellKey(cx, cz));
    if (it == g.cells.end()) return nullptr;
    const MapFloor* best = nullptr;
    for (const auto& f : it->second)
        if (!best || std::abs(f.h - y) < std::abs(best->h - y)) best = &f;
    return best;
}

uint32_t shade(uint32_t c, float k, bool water) {
    float r = float((c >> 16) & 0xff), gch = float((c >> 8) & 0xff), b = float(c & 0xff);
    if (water) {
        r = r * 0.55f + 20;
        gch = gch * 0.7f + 60;
        b = b * 0.6f + 110;
    }
    auto ch = [&](float v) { return uint32_t(std::clamp(v * k, 0.0f, 255.0f)); };
    return (c & 0xff000000u) | (ch(r) << 16) | (ch(gch) << 8) | ch(b);
}

}


struct MapPalette {
    uint32_t current, other, water, edge;
};

MapPalette mapPalette(int game) {
    switch (game) {
    case 2: return {0xffaaa572, 0xff8e8a5c, 0xff4f8a92, 0xff1e2010};
    case 3: return {0xffc0906a, 0xffa0765a, 0xff4d8a92, 0xff2e140a};
    default: return {0xffb8975f, 0xff9b7f52, 0xff4f8796, 0xff2b1b0d};
    }
}

uint32_t scaleRgb(uint32_t c, float f) {
    auto ch = [&](int sh) { return uint32_t(std::clamp(int(float((c >> sh) & 0xff) * f), 0, 255)) << sh; };
    return (c & 0xff000000u) | ch(16) | ch(8) | ch(0);
}

uint32_t mixRgb(uint32_t a, uint32_t b, float t) {
    auto ch = [&](int sh) { return uint32_t(std::clamp(int(float((a >> sh) & 0xff) * (1 - t) + float((b >> sh) & 0xff) * t), 0, 255)) << sh; };
    return (a & 0xff000000u) | ch(16) | ch(8) | ch(0);
}

float hashNoise(int x, int y) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float(h & 0xffff) / 65535.0f;
}

float valueNoise(float x, float y) {
    int xi = int(std::floor(x)), yi = int(std::floor(y));
    float fx = x - float(xi), fy = y - float(yi);
    fx = fx * fx * (3 - 2 * fx);
    fy = fy * fy * (3 - 2 * fy);
    float a = hashNoise(xi, yi), b = hashNoise(xi + 1, yi), c = hashNoise(xi, yi + 1), d = hashNoise(xi + 1, yi + 1);
    return (a * (1 - fx) + b * fx) * (1 - fy) + (c * (1 - fx) + d * fx) * fy;
}

void stylizeMap(LevelMapImage& out, const std::vector<int>& comp, const std::vector<uint8_t>& cur, const MapPalette& pal, int tile) {
    int w = out.width, h = out.height;
    auto at = [&](int x, int y) { return x < 0 || y < 0 || x >= w || y >= h ? -1 : comp[size_t(y) * size_t(w) + size_t(x)]; };
    std::vector<uint32_t> src = out.rgba;
    int bevel = std::max(2, tile / 6);
    int shadow = std::max(2, tile / 5);
    float fine = 3.0f / float(tile), coarse = 0.7f / float(tile);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            size_t i = size_t(y) * size_t(w) + size_t(x);
            int c = comp[i];
            if (c < 0) {
                for (int d = 1; d <= shadow; ++d)
                    if (at(x - d, y - d) >= 0) {
                        uint32_t a = uint32_t(150 - 90 * (d - 1) / shadow);
                        out.rgba[i] = (a << 24);
                        break;
                    }
                continue;
            }
            float n = 0.65f * valueNoise(float(x) * fine, float(y) * fine) + 0.35f * valueNoise(float(x) * coarse + 17.0f, float(y) * coarse);
            float grain = hashNoise(x * 7, y * 13);
            uint32_t col = scaleRgb(src[i], 0.86f + 0.22f * n + 0.06f * (grain - 0.5f));
            bool outline = at(x - 1, y) != c || at(x + 1, y) != c || at(x, y - 1) != c || at(x, y + 1) != c;
            if (outline) {
                out.rgba[i] = cur[i] ? pal.edge : mixRgb(pal.edge, col, 0.25f);
                continue;
            }
            int lit = 0, dark = 0;
            for (int d = 2; d <= bevel + 1; ++d) {
                if (!lit && (at(x - d, y) != c || at(x, y - d) != c)) lit = d;
                if (!dark && (at(x + d, y) != c || at(x, y + d) != c)) dark = d;
            }
            if (lit) col = mixRgb(col, 0xffffffff, 0.28f * float(bevel + 2 - lit) / float(bevel));
            else if (dark) col = mixRgb(col, 0xff000000, 0.32f * float(bevel + 2 - dark) / float(bevel));
            out.rgba[i] = col;
        }
}

// Top-down map in the style of an explorer's sheet: aged paper, ink outlines, contour lines on every step,
// shaded cliffs, hatching where another floor lies above (diagonal) or below (dots), and a faint sector grid.
void inkMap(LevelMapImage& out, const std::vector<int>& comp, const std::vector<uint8_t>& cur, const std::vector<int>& hgt,
            const std::vector<uint8_t>& flags, const MapPalette& pal, int tile) {
    int w = out.width, h = out.height;
    auto idx = [&](int x, int y) { return size_t(y) * size_t(w) + size_t(x); };
    auto inside = [&](int x, int y) { return x >= 0 && y >= 0 && x < w && y < h && comp[idx(x, y)] >= 0; };
    std::vector<uint32_t> src = out.rgba;
    const uint32_t ink = pal.edge;
    int shadow = std::max(2, tile / 4);
    int cliffW = std::max(3, tile / 2);
    float fine = 3.0f / float(tile), coarse = 0.6f / float(tile);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            size_t i = idx(x, y);
            float n = 0.65f * valueNoise(float(x) * fine, float(y) * fine) + 0.35f * valueNoise(float(x) * coarse + 17.0f, float(y) * coarse);
            float grain = hashNoise(x * 7, y * 13);
            if (comp[i] < 0) {
                // Outside the floors the parchment drawn by the app shows through; only a faint ink bleed remains.
                out.rgba[i] = 0;
                for (int d = 1; d <= shadow; ++d)
                    if (inside(x - d, y - d)) {
                        out.rgba[i] = uint32_t(60 * (shadow + 1 - d) / shadow) << 24 | (ink & 0xffffff);
                        break;
                    }
                continue;
            }
            int hh = hgt[i];
            uint32_t col = scaleRgb(src[i], 0.88f + 0.2f * n + 0.06f * (grain - 0.5f));
            // Cliff shading: darken towards a neighbouring floor that is clearly higher (light from the top left).
            float shade = 0;
            const int dirs[4][2] = {{-1, 0}, {0, -1}, {1, 0}, {0, 1}};
            for (int k = 0; k < 4; ++k)
                for (int d = 1; d <= cliffW; ++d) {
                    int nx = x + dirs[k][0] * d, ny = y + dirs[k][1] * d;
                    if (!inside(nx, ny)) break;
                    int diff = hh - hgt[idx(nx, ny)];
                    if (diff >= 512) {
                        float strength = std::clamp(float(diff) / 2048.0f, 0.3f, 1.0f) * (k < 2 ? 0.45f : 0.25f);
                        shade = std::max(shade, strength * float(cliffW + 1 - d) / float(cliffW));
                        break;
                    }
                }
            if (shade > 0) col = mixRgb(col, 0xff000000, shade);
            uint8_t f = flags[i];
            if ((f & 1) && ((x + y) % 5) == 0) col = mixRgb(col, ink, 0.5f);            // floor overhead
            if ((f & 2) && (x % 4) == 0 && (y % 4) == 0) col = mixRgb(col, ink, 0.45f);  // floor underneath
            if (f & 4) col = mixRgb(col, ink, 0.12f);
            // Edges: walls in solid ink, steps as contour lines whose weight grows with the height difference.
            float edge = 0;
            for (auto& dd : dirs) {
                int nx = x + dd[0], ny = y + dd[1];
                if (!inside(nx, ny)) {
                    edge = std::max(edge, cur[i] ? 1.0f : 0.75f);
                    continue;
                }
                int diff = std::abs(hh - hgt[idx(nx, ny)]);
                if (diff >= 768) edge = std::max(edge, 0.85f);
                else if (diff >= 256) edge = std::max(edge, 0.45f);
            }
            if (edge == 0 && cur[i]) {
                // Second ink pixel for the outline of Lara's floor, so it stands out from the rest.
                for (auto& dd : dirs)
                    if (!inside(x + 2 * dd[0], y + 2 * dd[1])) edge = std::max(edge, 0.55f);
            }
            if (edge > 0) col = mixRgb(col, ink, edge);
            // Lara's floor is drawn nearly opaque; floors elsewhere fade into the parchment.
            uint32_t alpha = cur[i] ? 0xf2 : (edge > 0 ? 0xc0 : 0x9a);
            out.rgba[i] = (alpha << 24) | (col & 0xffffff);
        }
}

bool renderLevelMap(const std::string& levelPath, int game, int lx, int ly, int lz, bool iso, LevelMapImage& out) {
    std::shared_ptr<LevelGrid> grid;
    std::shared_ptr<Level> lv;
    {
        std::lock_guard g(gGridMu);
        if (gGridPath != levelPath || !gGrid) {
            std::string err;
            gGridLevel = level(levelPath, game, &err);
            if (!gGridLevel) return false;
            gGrid = buildGrid(*gGridLevel);
            gGridPath = levelPath;
        }
        grid = gGrid;
        lv = gGridLevel;
    }
    LevelGrid& g = *grid;
    if (g.cells.empty()) return false;
    constexpr int kClimb = 768, kAbove = 1536, kBelow = 6144, kDrop = 2048, kStep = 1024;
    int sx0 = lx / 1024, sz0 = lz / 1024;
    int laraComp = -1;
    if (const MapFloor* lf = nearestFloor(g, sx0, sz0, ly)) laraComp = lf->comp;
    std::map<int64_t, int> region;
    if (const MapFloor* f0 = nearestFloor(g, sx0, sz0, ly)) {
        std::vector<int64_t> queue{cellKey(sx0, sz0)};
        region[queue[0]] = f0->h;
        for (size_t qi = 0; qi < queue.size() && region.size() < 40000; ++qi) {
            int64_t k = queue[qi];
            int x = int(k >> 32), z = int(int32_t(uint32_t(k)));
            int h = region[k];
            const int d[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            for (auto& dd : d) {
                int64_t nk = cellKey(x + dd[0], z + dd[1]);
                if (region.count(nk)) continue;
                const MapFloor* nf = nearestFloor(g, x + dd[0], z + dd[1], h);
                if (nf && std::abs(nf->h - h) <= kClimb) {
                    region[nk] = nf->h;
                    queue.push_back(nk);
                }
            }
        }
    }
    uint64_t sig = region.size();
    for (auto& [k, h] : region) sig = sig * 1099511628211ull ^ uint64_t(k) ^ uint64_t(h);
    sig ^= iso ? 0x9e3779b97f4a7c15ull : 0;
    sig ^= uint64_t(ly / 512) * 0x5bd1e995ull;
    if (sig == out.signature && !out.rgba.empty()) {
        out.unchanged = true;
        return true;
    }
    out.unchanged = false;
    out.signature = sig;
    struct Vis {
        int cx, cz;
        const MapFloor* f;
        bool inRegion;
    };
    std::vector<Vis> vis;
    for (auto& [k, list] : g.cells) {
        int cx = int(k >> 32), cz = int(int32_t(uint32_t(k)));
        auto rit = region.find(k);
        if (rit != region.end()) {
            for (auto& f : list)
                if (f.h == rit->second) vis.push_back({cx, cz, &f, true});
            continue;
        }
        const MapFloor* best = nullptr;
        for (auto& f : list) {
            int dy = f.h - ly;
            if (iso && (dy < -kAbove || dy > kBelow)) continue;
            if (!iso && laraComp >= 0 && f.comp == laraComp) {
                best = &f;
                break;
            }
            if (!best || std::abs(f.h - ly) < std::abs(best->h - ly)) best = &f;
        }
        if (best) vis.push_back({cx, cz, best, false});
    }
    std::map<int64_t, int> chosen;
    for (auto& v : vis) chosen[cellKey(v.cx, v.cz)] = v.f->comp;
    int rmin = ly, rmax = ly;
    if (!region.empty()) {
        rmin = INT32_MAX;
        rmax = INT32_MIN;
        for (auto& [k, h] : region) {
            rmin = std::min(rmin, h);
            rmax = std::max(rmax, h);
        }
    }
    int rangeX = g.maxX - g.minX + 1, rangeZ = g.maxZ - g.minZ + 1;
    float tile = 24.0f;
    constexpr int kMaxDim = 2048;
    if (iso) tile = std::min(tile, float(kMaxDim - 8) / float(rangeX + rangeZ));
    else tile = std::min(tile, float(kMaxDim - 8) / float(std::max(rangeX, rangeZ)));
    tile = std::max(tile, 3.0f);
    float hs = tile * 0.8f / 1024.0f;
    auto isoX = [&](float x, float z) { return (x - z) * tile; };
    auto isoY = [&](float x, float z, int h) { return (x + z) * tile / 2 + float(h - ly) * hs; };
    float minSX = 1e9f, maxSX = -1e9f, minSY = 1e9f, maxSY = -1e9f;
    for (auto& v : vis) {
        if (iso) {
            minSX = std::min(minSX, isoX(float(v.cx), float(v.cz + 1)));
            maxSX = std::max(maxSX, isoX(float(v.cx + 1), float(v.cz)));
            minSY = std::min(minSY, isoY(float(v.cx), float(v.cz), v.f->h));
            maxSY = std::max(maxSY, isoY(float(v.cx + 1), float(v.cz + 1), v.f->h) + kDrop * hs);
        } else {
            minSX = std::min(minSX, float(v.cx) * tile);
            maxSX = std::max(maxSX, float(v.cx + 1) * tile);
            minSY = std::min(minSY, -float(v.cz + 1) * tile);
            maxSY = std::max(maxSY, -float(v.cz) * tile);
        }
    }
    int w = std::clamp(int(maxSX - minSX) + 4, 1, kMaxDim), h = std::clamp(int(maxSY - minSY) + 4, 1, kMaxDim);
    out.width = w;
    out.height = h;
    out.originX = -minSX + 2;
    out.originY = -minSY + 2;
    out.tile = tile;
    out.heightScale = hs;
    out.rgba.assign(size_t(w) * size_t(h), 0);
    std::map<int64_t, int> heights;
    for (auto& v : vis) heights[cellKey(v.cx, v.cz)] = v.f->h;
    auto put = [&](int x, int y, uint32_t c) {
        if (x >= 0 && y >= 0 && x < w && y < h) out.rgba[size_t(y) * size_t(w) + size_t(x)] = c;
    };
    auto brightness = [&](const Vis& v) {
        if (v.inRegion) {
            float t = rmax > rmin ? float(v.f->h - rmin) / float(rmax - rmin) : 0.0f;
            return 1.15f - 0.35f * t;
        }
        float t = std::clamp(std::fabs(float(v.f->h - ly)) / float(kBelow), 0.0f, 1.0f);
        return 0.55f - 0.3f * t;
    };
    if (iso) std::sort(vis.begin(), vis.end(), [](const Vis& a, const Vis& b) { return a.cx + a.cz != b.cx + b.cz ? a.cx + a.cz < b.cx + b.cz : a.f->h > b.f->h; });
    const uint32_t edge = 0xff1e140c;
    const MapPalette pal = mapPalette(game);
    std::vector<int> compBuf(iso ? 0 : size_t(w) * size_t(h), -1);
    std::vector<uint8_t> curBuf(iso ? 0 : size_t(w) * size_t(h), 0);
    // Top-down extras per pixel: floor height, and flags (1 = another floor above, 2 = below, 4 = sector grid line).
    std::vector<int> hBuf(iso ? 0 : size_t(w) * size_t(h), 0);
    std::vector<uint8_t> flagBuf(iso ? 0 : size_t(w) * size_t(h), 0);
    for (auto& v : vis) {
        float k = brightness(v);
        bool water = v.f->water;
        if (!iso) {
            int x0 = int(float(v.cx) * tile + out.originX), y0 = int(-float(v.cz + 1) * tile + out.originY);
            int t = int(std::ceil(tile));
            const Component& comp = g.comps[size_t(std::max(0, v.f->comp))];
            bool current = v.f->comp == laraComp;
            // Elevation tint: floors above Lara get lighter, floors below darker, so levels read at a glance.
            int dy = v.f->h - ly;
            uint32_t fill = current ? (water ? pal.water : pal.current) : (water ? pal.water : pal.other);
            if (!current) fill = scaleRgb(fill, water ? 0.8f : 0.92f);
            float up = std::clamp(-float(dy) / 3072.0f, 0.0f, 1.0f), down = std::clamp(float(dy) / 4096.0f, 0.0f, 1.0f);
            fill = mixRgb(fill, 0xffffffff, 0.30f * up);
            fill = mixRgb(fill, 0xff000000, 0.42f * down);
            (void)comp;
            uint8_t flags = 0;
            if (auto it = g.cells.find(cellKey(v.cx, v.cz)); it != g.cells.end())
                for (const auto& o : it->second) {
                    if (o.h < v.f->h - 1024) flags |= 1;
                    if (o.h > v.f->h + 1024) flags |= 2;
                }
            for (int yy = 0; yy < t; ++yy)
                for (int xx = 0; xx < t; ++xx) {
                    int px = x0 + xx, py = y0 + yy;
                    if (px < 0 || py < 0 || px >= w || py >= h) continue;
                    // The floor's own texture, toned to sepia ink on parchment and tinted by elevation.
                    uint32_t tex = sample(g, *lv, *v.f, (float(xx) + 0.5f) / float(t), (float(yy) + 0.5f) / float(t));
                    float lum = (0.3f * float((tex >> 16) & 0xff) + 0.59f * float((tex >> 8) & 0xff) + 0.11f * float(tex & 0xff)) / 255.0f;
                    uint32_t sepia = mixRgb(0xff3e2c18, 0xffc8a46c, std::clamp(lum * 1.25f, 0.0f, 1.0f));
                    put(px, py, mixRgb(fill, sepia, water ? 0.35f : 0.62f));
                    size_t idx = size_t(py) * size_t(w) + size_t(px);
                    compBuf[idx] = v.f->comp;
                    curBuf[idx] = current;
                    hBuf[idx] = v.f->h;
                    flagBuf[idx] = uint8_t(flags | ((xx == 0 || yy == 0) ? 4 : 0));
                }
            continue;
        }
        float bx = isoX(float(v.cx), float(v.cz)) + out.originX;
        float by = isoY(float(v.cx), float(v.cz), v.f->h) + out.originY;
        int dropX = std::max(0, (heights.count(cellKey(v.cx + 1, v.cz)) ? heights[cellKey(v.cx + 1, v.cz)] : v.f->h + kDrop) - v.f->h);
        int dropZ = std::max(0, (heights.count(cellKey(v.cx, v.cz + 1)) ? heights[cellKey(v.cx, v.cz + 1)] : v.f->h + kDrop) - v.f->h);
        uint32_t wallX = shade(v.f->color, k * 0.6f, water), wallZ = shade(v.f->color, k * 0.78f, water);
        float dxp = float(dropX) * hs, dzp = float(dropZ) * hs;
        if (dxp > 0.5f) {
            float ex = bx + tile, ey = by + tile / 2;
            for (int i = 0; i <= int(tile); ++i) {
                float px = ex - float(i), py = ey + float(i) / 2;
                for (int j = 0; j < int(dxp) + 1; ++j) put(int(px), int(py + float(j)), j == int(dxp) && v.inRegion ? edge : wallX);
            }
        }
        if (dzp > 0.5f) {
            float wx = bx - tile, wy = by + tile / 2;
            for (int i = 0; i <= int(tile); ++i) {
                float px = wx + float(i), py = wy + float(i) / 2;
                for (int j = 0; j < int(dzp) + 1; ++j) put(int(px), int(py + float(j)), j == int(dzp) && v.inRegion ? edge : wallZ);
            }
        }
        int top = int(by), bottom = int(by + tile) + 1;
        for (int y = top; y <= bottom; ++y) {
            float ry = float(y) + 0.5f - by;
            float half = ry <= tile / 2 ? ry * 2 : (tile - ry) * 2;
            if (half < 0) continue;
            for (int x = int(bx - half); x <= int(bx + half); ++x) {
                float rx = float(x) + 0.5f - bx;
                float a = rx / tile, b = 2 * ry / tile;
                float u = (a + b) / 2, vv = (b - a) / 2;
                if (u < 0 || u > 1 || vv < 0 || vv > 1) continue;
                put(x, y, shade(sample(g, *lv, *v.f, u, vv), k, water));
            }
        }
        if (v.inRegion) {
            auto open = [&](int nx, int nz) { return region.count(cellKey(nx, nz)) != 0; };
            auto line = [&](float x0, float y0, float x1, float y1) {
                int n = int(std::max(std::fabs(x1 - x0), std::fabs(y1 - y0))) + 1;
                for (int i = 0; i <= n; ++i) put(int(x0 + (x1 - x0) * float(i) / float(n)), int(y0 + (y1 - y0) * float(i) / float(n)), edge);
            };
            float nx = bx, ny = by, ex = bx + tile, ey = by + tile / 2, sx = bx, sy = by + tile, wx = bx - tile, wy = by + tile / 2;
            if (!open(v.cx, v.cz - 1)) line(nx, ny, ex, ey);
            if (!open(v.cx + 1, v.cz)) line(ex, ey, sx, sy);
            if (!open(v.cx, v.cz + 1)) line(sx, sy, wx, wy);
            if (!open(v.cx - 1, v.cz)) line(wx, wy, nx, ny);
        }
    }
    if (!iso) inkMap(out, compBuf, curBuf, hBuf, flagBuf, pal, std::max(2, int(tile)));
    return true;
}


std::vector<LevelSecret> levelSecrets(const std::string& levelPath, int game) {
    std::vector<LevelSecret> out;
    std::string err;
    std::shared_ptr<Level> lv = level(levelPath, game, &err);
    if (!lv) return out;
    const auto& fd = lv->floorData;
    for (const LevelRoom& r : lv->rooms)
        for (int xi = 0; xi < r.xs; ++xi)
            for (int zi = 0; zi < r.zs; ++zi) {
                size_t idx = size_t(zi + xi * r.zs);
                size_t p = r.fd[idx];
                if (!p || p >= fd.size()) continue;
                for (int guard = 0; guard < 64 && p < fd.size(); ++guard) {
                    uint16_t head = fd[p++];
                    int func = head & 0x1f;
                    bool last = (head & 0x8000) != 0;
                    if (func == 1 || func == 2 || func == 3 || (func >= 7 && func <= 18)) {
                        ++p;
                    } else if (func == 4) {
                        ++p;
                        for (int a = 0; a < 64 && p < fd.size(); ++a) {
                            uint16_t act = fd[p++];
                            int type = (act >> 10) & 0x1f;
                            bool end = (act & 0x8000) != 0;
                            if (type == 1 && p < fd.size()) end = (fd[p++] & 0x8000) != 0;
                            if (type == 10) out.push_back({r.x / 1024 + xi, r.z / 1024 + zi, int(r.floor[idx]) * 256, act & 0x3ff});
                            if (end) break;
                        }
                    }
                    if (last) break;
                }
            }
    std::sort(out.begin(), out.end(), [](const LevelSecret& a, const LevelSecret& b) { return a.index != b.index ? a.index < b.index : a.cx < b.cx; });
    std::vector<LevelSecret> unique;
    for (const auto& s : out)
        if (unique.empty() || unique.back().index != s.index) unique.push_back(s);
    return unique;
}

}


namespace thor {

bool levelSprite(const std::string& levelPath, int game, int objectId, std::vector<uint32_t>& argb, int& w, int& h) {
    std::string err;
    std::shared_ptr<Level> lv = level(levelPath, game, &err);
    if (!lv) return false;
    auto it = lv->spriteSequences.find(objectId);
    if (it == lv->spriteSequences.end() || it->second < 0 || size_t(it->second) >= lv->spriteTextures.size()) return false;
    const Level::SpriteTexture& t = lv->spriteTextures[size_t(it->second)];
    if (t.w <= 0 || t.h <= 0 || t.x + t.w > 256 || t.y + t.h > 256) return false;
    std::vector<uint8_t> tile = tileRgba(*lv, t.tile);
    w = t.w;
    h = t.h;
    argb.assign(size_t(w) * size_t(h), 0);
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            const uint8_t* px = &tile[(size_t(t.y + y) * 256 + size_t(t.x + x)) * 4];
            argb[size_t(y) * size_t(w) + size_t(x)] = (uint32_t(px[3]) << 24) | (uint32_t(px[0]) << 16) | (uint32_t(px[1]) << 8) | px[2];
        }
    return true;
}

}
