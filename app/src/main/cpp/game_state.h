#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace thor {

struct LaraStatus {
    int game = 0;
    bool inLevel = false;
    int health = 0;
    int air = 0;
    int airMax = 1800;
    int sprint = -1;
    int gunType = 0;
    int gunStatus = 0;
    int modern = -1;
    int ammo[9] = {};
};

LaraStatus readLaraStatus();

std::map<std::string, std::set<uint32_t>> hudHookRvas();
void setGameHudHidden(bool hidden);

struct InventoryItem {
    int ring = 0;
    int object = 0;
    int qty = 0;
    int ringPitch = 0;
    int itemPitch = 0;
    int itemYaw = 0;
    std::string name;
    std::string model;
};

std::vector<InventoryItem> readInventory();
std::vector<std::string> debugItems();

struct LevelStats {
    bool valid = false;
    int timer = 0;
    int ammoUsed = 0;
    int hits = 0;
    int distance = 0;
    int kills = 0;
    int secrets = 0;
    int mediHalves = 0;
    int secretFlags = 0;
};

LevelStats readStats();

struct SaveSlot {
    int slot = 0;
    bool used = false;
    int number = 0;
    int level = 0;
    int timer = 0;
    std::string levelName;
};

std::vector<SaveSlot> readSaveSlots(int game);

struct MapState {
    bool valid = false;
    int level = 0;
    int x = 0, y = 0, z = 0;
    int yaw = 0;
    int room = 0;
    int roomCount = 0;
};

MapState readMapState();
std::vector<int> readRoom(int room);

struct MapItem {
    int kind = 0;
    int object = 0;
    int x = 0, y = 0, z = 0;
    int state = 0;
    int room = 0;
    std::string name;
};

std::vector<MapItem> readMapItems();
void queueUseItem(int object);
void queueSound(int sfx);
void queueHolster();
void queueChooseItem(int object);
void queueQuickSave(int slot);
void queueQuickLoad(int slot);
void queueTitleLoad(int slot);
void setLoadCode(int code);
void trackGameFiles();
std::string currentLevelFile(int game);

}
