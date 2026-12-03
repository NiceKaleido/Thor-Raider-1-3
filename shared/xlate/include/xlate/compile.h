#pragma once

#include <llvm/IR/Module.h>

#include <string>
#include <vector>

namespace xlate {

struct CompileOptions {
    std::string triple = "aarch64-linux-android29";
    std::string cpu = "cortex-x3";
    std::string features;
    int optLevel = 2;
};

struct CompileResult {
    std::vector<char> object;
    double optimizeSeconds = 0;
    double codegenSeconds = 0;
    std::string error;
};

void initializeTargets();
bool compileModule(llvm::Module& module, const CompileOptions& opts, CompileResult& out);

}
