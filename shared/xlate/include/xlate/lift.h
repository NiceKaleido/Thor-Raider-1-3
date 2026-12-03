#pragma once

#include "xlate/discover.h"
#include "xlate/pe.h"

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <cstdint>
#include <map>
#include <set>
#include <memory>
#include <string>

namespace xlate {

struct LiftOptions {
    std::string prefix = "x";
    bool syncFlags = false;
    bool traceUnimplemented = true;
    bool singleInstruction = false;
    std::set<uint64_t> dispatchTargets;
};

struct LiftStats {
    uint64_t functions = 0;
    uint64_t instructions = 0;
    uint64_t unimplemented = 0;
    std::map<std::string, uint64_t> unimplementedByMnemonic;
};

std::string liftedName(const LiftOptions& opts, uint64_t address);
std::string imageBaseName(const LiftOptions& opts);

class Lifter {
public:
    Lifter(llvm::LLVMContext& ctx, const PeImage& image, const DiscoveryResult& discovery, LiftOptions opts = {});
    ~Lifter();

    std::unique_ptr<llvm::Module> liftModule(const std::string& name);
    bool liftFunction(llvm::Module& module, const Function& function);
    void declareRuntime(llvm::Module& module);
    const LiftStats& stats() const { return stats_; }

private:
    llvm::LLVMContext& ctx_;
    const PeImage& image_;
    const DiscoveryResult& discovery_;
    LiftOptions opts_;
    LiftStats stats_;
    std::set<uint32_t> relocated_;
    std::set<uint64_t> roots_;
};

}
