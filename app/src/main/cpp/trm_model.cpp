#include "trm_model.h"

#include "game_font.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>

namespace thor {

namespace {
struct Lift {
    uint8_t t[256];
    Lift() {
        for (int i = 0; i < 256; ++i) t[i] = uint8_t(std::lround(255.0 * std::pow(i / 255.0, 0.8)));
    }
    uint8_t operator[](int i) const { return t[i]; }
};
const Lift kLift;
}

namespace {

template <typename T> T rd(const std::vector<uint8_t>& d, size_t off) {
    T v{};
    if (off + sizeof(T) <= d.size()) std::memcpy(&v, d.data() + off, sizeof(T));
    return v;
}

}

bool loadTrmModel(const std::string& path, const std::string& texDir, TrmModel& out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (d.size() < 0x48 || std::memcmp(d.data(), "TRM", 3) != 0) {
        if (error) *error = "not a TRM file: " + path;
        return false;
    }
    uint32_t groups = rd<uint32_t>(d, 0x34);
    if (groups == 0 || groups > 64) {
        if (error) *error = "unsupported TRM layout";
        return false;
    }
    size_t p = 0x38 + size_t(groups) * 8;
    uint32_t ni = rd<uint32_t>(d, p), nv = rd<uint32_t>(d, p + 4);
    size_t io = p + 8, vo = io + size_t(ni) * 2;
    if (vo + size_t(nv) * 24 != d.size()) {
        vo += vo % 4;
        if (vo + size_t(nv) * 24 != d.size()) {
            if (error) *error = "animated or unknown TRM variant";
            return false;
        }
    }
    out.indices.resize(ni);
    std::memcpy(out.indices.data(), d.data() + io, size_t(ni) * 2);
    out.vertices.resize(nv);
    float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
    for (uint32_t i = 0; i < nv; ++i) {
        const uint8_t* v = d.data() + vo + size_t(i) * 24;
        TrmVertex& o = out.vertices[i];
        std::memcpy(o.pos, v, 12);
        for (int k = 0; k < 3; ++k) {
            o.normal[k] = (float(v[12 + k]) - 127.0f) / 127.0f;
            mn[k] = std::min(mn[k], o.pos[k]);
            mx[k] = std::max(mx[k], o.pos[k]);
        }
        o.uv[0] = float(v[19]) / 255.0f;
        o.uv[1] = float(v[23]) / 255.0f;
    }
    for (int k = 0; k < 3; ++k) out.center[k] = (mn[k] + mx[k]) * 0.5f;
    out.radius = 0;
    for (const auto& v : out.vertices) {
        float dx = v.pos[0] - out.center[0], dy = v.pos[1] - out.center[1], dz = v.pos[2] - out.center[2];
        out.radius = std::max(out.radius, std::sqrt(dx * dx + dy * dy + dz * dz));
    }
    out.groups.clear();
    std::map<uint32_t, int> texIndex;
    for (uint32_t g = 0; g < groups; ++g) {
        uint32_t tex = rd<uint32_t>(d, 0x38 + size_t(g) * 8);
        uint32_t start = rd<uint32_t>(d, 0x3c + size_t(g) * 8);
        if (!texIndex.count(tex)) {
            TrmTexture t;
            if (!loadDdsImage(texDir + "/" + std::to_string(tex) + ".DDS", 512, t.rgba, t.width, t.height, false)) {
                t.width = t.height = 1;
                t.rgba = {160, 160, 160, 255};
            }
            texIndex[tex] = int(out.textures.size());
            out.textures.push_back(std::move(t));
        }
        out.groups.push_back({start, texIndex[tex]});
    }
    std::sort(out.groups.begin(), out.groups.end(), [](const TrmGroup& a, const TrmGroup& b) { return a.start < b.start; });
    return true;
}

void renderTrmModel(const TrmModel& m, float yaw, float pitch, int size, uint8_t* out, float objectPitch) {
    const int ss = 2;
    const int S = size * ss;
    std::vector<float> depth(size_t(S) * S, 1e9f);
    std::vector<uint8_t> color(size_t(S) * S * 4, 0);
    float cy = std::cos(yaw), sy = std::sin(yaw), cp = std::cos(pitch), sp = std::sin(pitch);
    float co = std::cos(objectPitch), so = std::sin(objectPitch);
    float scale = m.radius > 0 ? (S * 0.46f) / m.radius : 1.0f;
    struct P {
        float x, y, z, u, v, l;
    };
    std::vector<P> pv(m.vertices.size());
    const float L[3] = {0.35f, 0.75f, 0.56f};
    for (size_t i = 0; i < m.vertices.size(); ++i) {
        const TrmVertex& v = m.vertices[i];
        float x = v.pos[0] - m.center[0], y0 = v.pos[1] - m.center[1], z0 = v.pos[2] - m.center[2];
        float y = y0 * co - z0 * so, z = y0 * so + z0 * co;
        float n1 = v.normal[1] * co - v.normal[2] * so, n2 = v.normal[1] * so + v.normal[2] * co;
        float x1 = x * cy + z * sy, z1 = -x * sy + z * cy;
        float y2 = y * cp - z1 * sp, z2 = y * sp + z1 * cp;
        float nx = v.normal[0] * cy + n2 * sy, nz1 = -v.normal[0] * sy + n2 * cy;
        float ny = n1 * cp - nz1 * sp, nz = n1 * sp + nz1 * cp;
        float key = std::fabs(nx * L[0] + ny * L[1] + nz * L[2]);
        float fill = std::fabs(nz);
        float lit = 0.62f + 0.62f * key + 0.30f * fill;
        pv[i] = {S * 0.5f + x1 * scale, S * 0.5f - y2 * scale, z2, v.uv[0], v.uv[1], std::min(lit, 1.6f)};
    }
    size_t gi = 0;
    for (size_t t = 0; t + 2 < m.indices.size(); t += 3) {
        while (gi + 1 < m.groups.size() && t >= m.groups[gi + 1].start) ++gi;
        const TrmTexture& tex = m.textures[size_t(m.groups.empty() ? 0 : m.groups[gi].texture)];
        const P& a = pv[m.indices[t]];
        const P& b = pv[m.indices[t + 1]];
        const P& c = pv[m.indices[t + 2]];
        float area = (b.x - a.x) * (c.y - a.y) - (b.y - a.y) * (c.x - a.x);
        if (std::fabs(area) < 1e-6f) continue;
        int x0 = std::max(0, int(std::floor(std::min({a.x, b.x, c.x}))));
        int x1 = std::min(S - 1, int(std::ceil(std::max({a.x, b.x, c.x}))));
        int y0 = std::max(0, int(std::floor(std::min({a.y, b.y, c.y}))));
        int y1 = std::min(S - 1, int(std::ceil(std::max({a.y, b.y, c.y}))));
        float inv = 1.0f / area;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                float px = x + 0.5f, py = y + 0.5f;
                float w0 = ((b.x - px) * (c.y - py) - (b.y - py) * (c.x - px)) * inv;
                float w1 = ((c.x - px) * (a.y - py) - (c.y - py) * (a.x - px)) * inv;
                float w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                float z = w0 * a.z + w1 * b.z + w2 * c.z;
                size_t idx = size_t(y) * S + size_t(x);
                if (z >= depth[idx]) continue;
                float u = w0 * a.u + w1 * b.u + w2 * c.u, v = w0 * a.v + w1 * b.v + w2 * c.v;
                int tx = std::clamp(int(u * float(tex.width)), 0, tex.width - 1);
                int ty = std::clamp(int(v * float(tex.height)), 0, tex.height - 1);
                const uint8_t* s = &tex.rgba[(size_t(ty) * size_t(tex.width) + size_t(tx)) * 4];
                if (m.alphaTest && s[3] < 128) continue;
                float l = w0 * a.l + w1 * b.l + w2 * c.l;
                depth[idx] = z;
                uint8_t* o = &color[idx * 4];
                for (int k = 0; k < 3; ++k) o[k] = kLift[std::min(255, int(float(s[k]) * l))];
                o[3] = 255;
            }
        }
    }
    for (int y = 0; y < size; ++y)
        for (int x = 0; x < size; ++x) {
            uint32_t acc[4] = {0, 0, 0, 0};
            for (int dy = 0; dy < ss; ++dy)
                for (int dx = 0; dx < ss; ++dx) {
                    const uint8_t* c = &color[(size_t(y * ss + dy) * S + size_t(x * ss + dx)) * 4];
                    for (int k = 0; k < 4; ++k) acc[k] += c[k];
                }
            uint8_t* o = &out[(size_t(y) * size_t(size) + size_t(x)) * 4];
            for (int k = 0; k < 4; ++k) o[k] = uint8_t(acc[k] / (ss * ss));
        }
}


namespace {


void views(const TrmModel& m, std::vector<uint8_t>& out) {
    const int N = 40;
    const float v[3][2] = {{3.1416f, 0.0f}, {1.5708f, 0.0f}, {3.1416f, 1.5708f}};
    out.assign(size_t(N) * N * 4 * 3, 0);
    for (int i = 0; i < 3; ++i) renderTrmModel(m, v[i][0], v[i][1], N, out.data() + size_t(N) * N * 4 * size_t(i), 0);
}

float score(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b) {
    float inter = 0, uni = 0, colour = 0;
    for (size_t i = 0; i + 3 < a.size(); i += 4) {
        bool pa = a[i + 3] > 128, pb = b[i + 3] > 128;
        if (pa || pb) uni += 1;
        if (pa && pb) {
            inter += 1;
            float d = 0;
            for (int c = 0; c < 3; ++c) d += std::fabs(float(a[i + size_t(c)]) - float(b[i + size_t(c)]));
            colour += 1.0f - std::min(1.0f, d / 300.0f);
        }
    }
    if (uni <= 0) return 0;
    return inter / uni + 0.5f * (inter > 0 ? colour / inter : 0) * (inter / uni);
}

}

void alignTrmModel(TrmModel& m, const TrmModel& ref) {
    std::vector<uint8_t> target, cand;
    views(ref, target);
    int bestP[3] = {0, 1, 2}, bestS[3] = {1, 1, 1};
    float best = -1;
    const int perms[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 0, 2}, {1, 2, 0}, {2, 0, 1}, {2, 1, 0}};
    const int parity[6] = {1, -1, -1, 1, 1, -1};
    TrmModel t = m;
    t.textures = m.textures;
    for (int pi = 0; pi < 6; ++pi)
        for (int sm = 0; sm < 8; ++sm) {
            int sg[3] = {sm & 1 ? -1 : 1, sm & 2 ? -1 : 1, sm & 4 ? -1 : 1};
            if (parity[pi] * sg[0] * sg[1] * sg[2] < 0) continue;
            for (size_t i = 0; i < m.vertices.size(); ++i)
                for (int k = 0; k < 3; ++k) {
                    int src = perms[pi][k];
                    t.vertices[i].pos[k] = sg[k] * (m.vertices[i].pos[src] - m.center[src]);
                    t.vertices[i].normal[k] = sg[k] * m.vertices[i].normal[src];
                }
            for (int k = 0; k < 3; ++k) t.center[k] = 0;
            views(t, cand);
            float s = score(cand, target);
            bool identity = pi == 0 && sm == 0;
            if (s > best + (identity ? -0.02f : 0.0f)) {
                best = s;
                for (int k = 0; k < 3; ++k) {
                    bestP[k] = perms[pi][k];
                    bestS[k] = sg[k];
                }
            }
        }
    for (auto& v : m.vertices) {
        float p[3], n[3];
        for (int k = 0; k < 3; ++k) {
            p[k] = bestS[k] * (v.pos[bestP[k]] - m.center[bestP[k]]);
            n[k] = bestS[k] * v.normal[bestP[k]];
        }
        for (int k = 0; k < 3; ++k) {
            v.pos[k] = p[k];
            v.normal[k] = n[k];
        }
    }
    for (int k = 0; k < 3; ++k) m.center[k] = 0;
}

}
