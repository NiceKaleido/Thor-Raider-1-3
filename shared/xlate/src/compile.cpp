#include "xlate/compile.h"

#include <llvm/Analysis/CGSCCPassManager.h>
#include <llvm/Analysis/LoopAnalysisManager.h>
#include <llvm/IR/LegacyPassManager.h>
#include <llvm/IR/PassManager.h>
#include <llvm/MC/TargetRegistry.h>
#include <llvm/Passes/PassBuilder.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <llvm/Target/TargetMachine.h>
#include <llvm/Target/TargetOptions.h>
#include <llvm/TargetParser/Triple.h>

#include <chrono>
#include <cstdlib>
#include <mutex>

namespace xlate {

void initializeTargets() {
    static std::once_flag once;
    std::call_once(once, [] {
        LLVMInitializeAArch64TargetInfo();
        LLVMInitializeAArch64Target();
        LLVMInitializeAArch64TargetMC();
        LLVMInitializeAArch64AsmPrinter();
        const char* argv[] = {"xlate", "-disable-lsr"};
        llvm::cl::ParseCommandLineOptions(2, argv);
    });
}

bool compileModule(llvm::Module& module, const CompileOptions& opts, CompileResult& out) {
    using clock = std::chrono::steady_clock;
    initializeTargets();
    llvm::Triple triple(opts.triple);
    std::string err;
    const llvm::Target* target = llvm::TargetRegistry::lookupTarget(triple, err);
    if (!target) {
        out.error = err;
        return false;
    }
    llvm::TargetOptions to;
    auto level = opts.optLevel >= 2 ? llvm::CodeGenOptLevel::Default
                 : opts.optLevel == 1 ? llvm::CodeGenOptLevel::Less
                                      : llvm::CodeGenOptLevel::None;
    std::unique_ptr<llvm::TargetMachine> tm(
        target->createTargetMachine(triple, opts.cpu, opts.features, to, llvm::Reloc::PIC_, std::nullopt, level));
    if (!tm) {
        out.error = "cannot create target machine";
        return false;
    }
    module.setTargetTriple(triple);
    module.setDataLayout(tm->createDataLayout());

    auto t0 = clock::now();
    if (opts.optLevel > 0) {
        llvm::LoopAnalysisManager lam;
        llvm::FunctionAnalysisManager fam;
        llvm::CGSCCAnalysisManager cgam;
        llvm::ModuleAnalysisManager mam;
        llvm::PassBuilder pb(tm.get());
        pb.registerModuleAnalyses(mam);
        pb.registerCGSCCAnalyses(cgam);
        pb.registerFunctionAnalyses(fam);
        pb.registerLoopAnalyses(lam);
        pb.crossRegisterProxies(lam, fam, cgam, mam);
        auto ol = opts.optLevel >= 3 ? llvm::OptimizationLevel::O3
                  : opts.optLevel == 2 ? llvm::OptimizationLevel::O2
                                       : llvm::OptimizationLevel::O1;
        llvm::ModulePassManager mpm = pb.buildPerModuleDefaultPipeline(ol);
        mpm.run(module, mam);
    }
    auto t1 = clock::now();
    if (const char* dump = std::getenv("XLATE_DUMP_OPT_IR")) {
        std::error_code ec;
        llvm::raw_fd_ostream o(dump, ec);
        module.print(o, nullptr);
    }

    llvm::SmallVector<char, 0> buffer;
    llvm::raw_svector_ostream os(buffer);
    llvm::legacy::PassManager pm;
    if (tm->addPassesToEmitFile(pm, os, nullptr, llvm::CodeGenFileType::ObjectFile)) {
        out.error = "target cannot emit object files";
        return false;
    }
    pm.run(module);
    auto t2 = clock::now();
    out.object.assign(buffer.begin(), buffer.end());
    out.optimizeSeconds = std::chrono::duration<double>(t1 - t0).count();
    out.codegenSeconds = std::chrono::duration<double>(t2 - t1).count();
    return true;
}

}
