#pragma once

#include "xlate/pe.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace xlate {

enum class FunctionSource { Pdata, Entry, Export, CallTarget, TailCall, RelocPointer };

const char* toString(FunctionSource s);

struct JumpTable {
    uint64_t jmp = 0;
    uint64_t table = 0;
    uint64_t indexTable = 0;
    uint32_t entries = 0;
    bool boundFromCompare = false;
    std::vector<uint64_t> targets;
};

struct Function {
    uint64_t entry = 0;
    FunctionSource source = FunctionSource::Pdata;
    bool hasPdata = false;
    uint32_t instructions = 0;
    uint32_t bytes = 0;
    uint32_t importCalls = 0;
    uint32_t indirectCalls = 0;
    uint32_t unresolvedJumps = 0;
    uint32_t sharedJumps = 0;
    std::vector<uint64_t> blocks;
    std::vector<uint64_t> callees;
    std::vector<JumpTable> jumpTables;
};

struct UnresolvedJump {
    uint64_t function = 0;
    uint64_t address = 0;
    std::string text;
};

struct DiscoveryResult {
    std::map<uint64_t, Function> functions;
    std::vector<UnresolvedJump> unresolved;
    std::map<std::string, uint64_t> mnemonics;
    std::map<std::string, uint64_t> isaSets;
    std::map<std::string, uint64_t> importCalls;
    std::set<uint64_t> addressTaken;
    uint64_t uniqueInstructions = 0;
    uint64_t decodeErrors = 0;
    uint64_t textBytes = 0;
    uint64_t coveredBytes = 0;
    uint64_t paddingBytes = 0;
    std::vector<std::pair<uint64_t, uint32_t>> gaps;
};

DiscoveryResult discover(const PeImage& image);

}
