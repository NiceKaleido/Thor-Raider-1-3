#pragma once

#include "trm_model.h"

#include <cstdint>
#include <string>
#include <vector>

namespace thor {

struct LevelMapImage {
    int width = 0;
    int height = 0;
    float originX = 0, originY = 0, tile = 0, heightScale = 0;
    uint64_t signature = 0;
    bool unchanged = false;
    std::vector<uint32_t> rgba;
};

struct LevelSecret {
    int cx = 0, cz = 0, h = 0, index = 0;
};

std::vector<LevelSecret> levelSecrets(const std::string& levelPath, int game);
// The first sprite of an object's sprite sequence (pickups are sprites in TR1-3), as ARGB.
bool levelSprite(const std::string& levelPath, int game, int objectId, std::vector<uint32_t>& argb, int& w, int& h);
bool renderLevelMap(const std::string& levelPath, int game, int lx, int ly, int lz, bool iso, LevelMapImage& out);
bool loadClassicModel(const std::string& levelPath, int game, uint32_t objectId, TrmModel& out, std::string* error);

}
