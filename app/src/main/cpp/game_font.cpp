#include "game_font.h"

#include "bcdec.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>

namespace thor {

namespace {

const char* const kRows[4] = {
    "!\"#$%&'()*+,-./0123456789",
    ":;<=>?@ABCDEFGHIJKLMN",
    "OPQRSTUVWXYZ[\\]^_`abc",
    "defghijklmnopqrstuvwxyz",
};

struct Run {
    int start;
    int end;
};

std::vector<Run> runs(const std::vector<int>& counts, int maxGap) {
    std::vector<Run> out;
    int n = int(counts.size());
    for (int i = 0; i < n;) {
        if (!counts[size_t(i)]) {
            ++i;
            continue;
        }
        int j = i;
        while (j < n && counts[size_t(j)]) ++j;
        if (!out.empty() && i - out.back().end <= maxGap) out.back().end = j;
        else out.push_back({i, j});
        i = j;
    }
    return out;
}

}

namespace {

int maskShift(uint32_t m) {
    int s = 0;
    while (m && !(m & 1)) {
        m >>= 1;
        ++s;
    }
    return s;
}

}

bool decodeDds(const std::vector<uint8_t>& d, std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    if (d.size() < 128) return false;
    std::memcpy(&h, &d[12], 4);
    std::memcpy(&w, &d[16], 4);
    uint32_t fourcc, bits, masks[4];
    std::memcpy(&fourcc, &d[84], 4);
    std::memcpy(&bits, &d[88], 4);
    std::memcpy(masks, &d[92], 16);
    rgba.assign(size_t(w) * h * 4, 0);
    if (fourcc == 0x30315844) {
        uint32_t fmt;
        std::memcpy(&fmt, &d[128], 4);
        if ((fmt != 98 && fmt != 99) || d.size() < 148 + size_t(w) * h) return false;
        const uint8_t* src = d.data() + 148;
        for (uint32_t by = 0; by < h / 4; ++by)
            for (uint32_t bx = 0; bx < w / 4; ++bx) {
                bcdec_bc7(src, rgba.data() + (size_t(by) * 4 * w + bx * 4) * 4, int(w) * 4);
                src += 16;
            }
        return true;
    }
    if (fourcc == 0 && bits == 32 && d.size() >= 128 + size_t(w) * h * 4) {
        const uint8_t* src = d.data() + 128;
        for (size_t i = 0; i < size_t(w) * h; ++i) {
            uint32_t v;
            std::memcpy(&v, src + i * 4, 4);
            for (int c = 0; c < 4; ++c) rgba[i * 4 + size_t(c)] = masks[c] ? uint8_t((v & masks[c]) >> maskShift(masks[c])) : 255;
        }
        return true;
    }
    return false;
}

bool loadDdsImage(const std::string& path, int maxWidth, std::vector<uint8_t>& out, int& outW, int& outH, bool premultiply) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    if (d.size() < 148) return false;
    uint32_t h, w;
    std::vector<uint8_t> rgba;
    if (!decodeDds(d, rgba, w, h)) return false;
    int step = 1;
    while (int(w) / step > maxWidth) step *= 2;
    outW = int(w) / step;
    outH = int(h) / step;
    out.assign(size_t(outW) * size_t(outH) * 4, 0);
    for (int y = 0; y < outH; ++y)
        for (int x = 0; x < outW; ++x) {
            uint32_t acc[4] = {0, 0, 0, 0};
            for (int dy = 0; dy < step; ++dy)
                for (int dx = 0; dx < step; ++dx) {
                    const uint8_t* p = &rgba[(size_t(y * step + dy) * w + size_t(x * step + dx)) * 4];
                    uint32_t a = premultiply ? p[3] : 255;
                    acc[0] += p[0] * a / 255;
                    acc[1] += p[1] * a / 255;
                    acc[2] += p[2] * a / 255;
                    acc[3] += p[3];
                }
            uint8_t* o = &out[(size_t(y) * size_t(outW) + size_t(x)) * 4];
            for (int c = 0; c < 4; ++c) o[c] = uint8_t(acc[c] / uint32_t(step * step));
        }
    return true;
}

bool loadGameFont(const std::string& path, GameFont& out, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
    if (!decodeDds(d, rgba, w, h)) {
        if (error) *error = "font missing or unsupported: " + path;
        return false;
    }
    auto alpha = [&](uint32_t x, uint32_t y) { return rgba[(size_t(y) * w + x) * 4 + 3]; };
    std::vector<int> rowCount(h, 0);
    for (uint32_t y = 0; y < h; ++y)
        for (uint32_t x = 0; x < w; ++x)
            if (alpha(x, y) > 96) ++rowCount[y];
    std::vector<Run> bands = runs(rowCount, 4);
    std::vector<Run> big;
    for (const Run& b : bands) {
        if (getenv("THOR_FONT_DEBUG")) fprintf(stderr, "band %d-%d (%d)\n", b.start, b.end, b.end - b.start);
        if (b.end - b.start >= int(h) * 45 / 1000) big.push_back(b);
    }
    if (big.size() < 4) {
        int peakRow = *std::max_element(rowCount.begin(), rowCount.end());
        for (int pct = 4; pct <= 16 && big.size() < 4; pct += 2) {
            std::vector<int> sparse(rowCount.size());
            for (size_t y = 0; y < rowCount.size(); ++y) sparse[y] = rowCount[y] * 100 > peakRow * pct ? rowCount[y] : 0;
            big.clear();
            for (const Run& b : runs(sparse, 0))
                if (b.end - b.start >= int(h) * 45 / 1000) big.push_back(b);
        }
    }
    if (big.size() < 4) {
        if (error) *error = "font rows not found";
        return false;
    }
    out.glyphs.clear();
    int scale = w >= 1024 ? 2 : 1;
    {
        const Run& band = big[0];
        std::vector<int> colCount(w, 0);
        for (int y = band.start; y < band.end; ++y)
            for (uint32_t x = 0; x < w; ++x)
                if (alpha(x, uint32_t(y)) > 96) ++colCount[x];
        int first = 0;
        while (first < int(w) && !colCount[size_t(first)]) ++first;
        int pitch = int(w) * 40 / 1024;
        std::vector<int> digitRows(size_t(band.end - band.start), 0);
        for (int y = band.start; y < band.end; ++y)
            for (int x = first; x < std::min(int(w), first + 10 * pitch); ++x)
                if (alpha(uint32_t(x), uint32_t(y)) > 96) ++digitRows[size_t(y - band.start)];
        std::vector<Run> digitRuns = runs(digitRows, 0);
        int digitTop = band.start + (digitRuns.empty() ? 0 : digitRuns[0].start);
        int digitBottom = band.start + (digitRuns.empty() ? band.end - band.start : digitRuns[0].end);
        for (int d = 0; d < 10; ++d) {
            Glyph g;
            g.codepoint = 0xE000 + uint32_t(d);
            g.x = (first + d * pitch) / scale;
            g.y = digitTop / scale;
            g.w = pitch / scale;
            g.h = (digitBottom - digitTop + scale - 1) / scale;
            g.baseline = g.h;
            out.glyphs.push_back(g);
        }
    }
    static const char* seq = "!\"#$%&'()*+,-./0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";
    size_t next = 0;
    size_t total = std::strlen(seq);
    for (size_t b = 1; b < big.size() && next < total; ++b) {
        const Run& band = big[b];
        std::vector<int> colCount(w, 0);
        std::vector<int> rowFill(size_t(band.end - band.start), 0);
        for (int y = band.start; y < band.end; ++y)
            for (uint32_t x = 0; x < w; ++x)
                if (alpha(x, uint32_t(y)) > 96) {
                    ++colCount[x];
                    ++rowFill[size_t(y - band.start)];
                }
        std::vector<Run> raw = runs(colCount, 0);
        if (raw.empty()) continue;
        std::vector<int> gaps;
        for (size_t i = 1; i < raw.size(); ++i) gaps.push_back(raw[i].start - raw[i - 1].end);
        int threshold = 0;
        if (!gaps.empty()) {
            std::vector<int> sorted = gaps;
            std::sort(sorted.begin(), sorted.end());
            int lo = sorted.front(), hi = sorted.back();
            if (hi >= lo * 3 + 6) {
                double best = -1;
                for (int t = lo + 1; t <= hi; ++t) {
                    double n0 = 0, n1 = 0, s0 = 0, s1 = 0;
                    for (int g : sorted) {
                        if (g < t) { n0 += 1; s0 += g; } else { n1 += 1; s1 += g; }
                    }
                    if (!n0 || !n1) continue;
                    double m0 = s0 / n0, m1 = s1 / n1, v = n0 * n1 * (m0 - m1) * (m0 - m1);
                    if (v > best) {
                        best = v;
                        threshold = t;
                    }
                }
            }
        }
        std::vector<Run> glyphs;
        for (size_t i = 0; i < raw.size(); ++i) {
            if (!glyphs.empty() && i > 0 && raw[i].start - raw[i - 1].end < threshold) glyphs.back().end = raw[i].end;
            else glyphs.push_back(raw[i]);
        }
        int peak = *std::max_element(rowFill.begin(), rowFill.end());
        int baseline = 0;
        for (int y = 0; y < int(rowFill.size()); ++y)
            if (rowFill[size_t(y)] > peak * 45 / 100) baseline = y;
        if (getenv("THOR_FONT_DEBUG")) fprintf(stderr, "band %d-%d: %zu glyphs, gap threshold %d, baseline %d\n", band.start, band.end, glyphs.size(), threshold, baseline);
        for (const Run& r : glyphs) {
            if (next >= total) break;
            Glyph g;
            g.codepoint = uint32_t(uint8_t(seq[next++]));
            g.x = r.start / scale;
            g.y = band.start / scale;
            g.w = (r.end - r.start + scale - 1) / scale;
            g.h = (band.end - band.start + scale - 1) / scale;
            g.baseline = baseline / scale;
            out.glyphs.push_back(g);
        }
    }
    if (out.glyphs.empty()) {
        if (error) *error = "no glyphs matched";
        return false;
    }
    out.width = int(w) / scale;
    out.height = int(h) / scale;
    out.pixels.assign(size_t(out.width) * out.height * 4, 0);
    for (int y = 0; y < out.height; ++y)
        for (int x = 0; x < out.width; ++x) {
            uint32_t acc[4] = {0, 0, 0, 0};
            for (int dy = 0; dy < scale; ++dy)
                for (int dx = 0; dx < scale; ++dx) {
                    const uint8_t* p = &rgba[(size_t(y * scale + dy) * w + size_t(x * scale + dx)) * 4];
                    uint32_t a = p[3];
                    acc[0] += p[0] * a / 255;
                    acc[1] += p[1] * a / 255;
                    acc[2] += p[2] * a / 255;
                    acc[3] += a;
                }
            uint8_t* o = &out.pixels[(size_t(y) * size_t(out.width) + size_t(x)) * 4];
            for (int c = 0; c < 4; ++c) o[c] = uint8_t(acc[c] / uint32_t(scale * scale));
        }
    return true;
}

}
