#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace xrt::steam {

std::function<void(const std::string&)>& onAchievement();
std::string& language();
uint32_t& appId();
std::atomic<int>& controllerType();
void post(int callbackId, std::vector<uint8_t> payload);
std::vector<std::string> unlockedAchievements();

}
