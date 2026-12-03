#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace thor {

struct Glyph {
    uint32_t codepoint = 0;
    int x = 0, y = 0, w = 0, h = 0;
    int baseline = 0;
};

struct GameFont {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> pixels;
    std::vector<Glyph> glyphs;
};

bool decodeDds(const std::vector<uint8_t>& file, std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h);
bool loadDdsImage(const std::string& path, int maxWidth, std::vector<uint8_t>& out, int& outW, int& outH, bool premultiply = true);
bool loadGameFont(const std::string& path, GameFont& out, std::string* error);

}
