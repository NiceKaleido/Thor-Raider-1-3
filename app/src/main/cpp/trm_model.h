#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace thor {

struct TrmVertex {
    float pos[3];
    float normal[3];
    float uv[2];
};

struct TrmTexture {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> rgba;
};

struct TrmGroup {
    uint32_t start = 0;
    int texture = 0;
};

struct TrmModel {
    std::vector<TrmVertex> vertices;
    std::vector<uint16_t> indices;
    std::vector<TrmGroup> groups;
    std::vector<TrmTexture> textures;
    float center[3] = {0, 0, 0};
    float radius = 1;
    bool alphaTest = false;
};

bool loadTrmModel(const std::string& path, const std::string& texDir, TrmModel& out, std::string* error);
void alignTrmModel(TrmModel& model, const TrmModel& reference);
void renderTrmModel(const TrmModel& model, float yaw, float pitch, int size, uint8_t* rgbaOut, float objectPitch = 0);

}
