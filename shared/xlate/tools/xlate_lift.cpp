#include "xlate/compile.h"
#include "xlate/discover.h"
#include "xlate/lift.h"
#include "xlate/pe.h"

#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cinttypes>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <thread>
#include <tuple>
#include <vector>

using namespace xlate;

namespace {

struct Args {
    std::string binary;
    std::string prefix = "x";
    std::string llOut;
    std::string objDir;
    uint64_t onlyFunction = 0;
    unsigned jobs = std::max(1u, std::thread::hardware_concurrency());
    unsigned chunks = 0;
    CompileOptions compile;
    bool liftOnly = false;
    unsigned profile = 0;
};

bool parse(int argc, char** argv, Args& a) {
    for (int i = 1; i < argc; ++i) {
        std::string s = argv[i];
        auto next = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
        if (s == "--prefix") a.prefix = next();
        else if (s == "--ll") a.llOut = next();
        else if (s == "--obj-dir") a.objDir = next();
        else if (s == "--function") a.onlyFunction = std::stoull(next(), nullptr, 16);
        else if (s == "--jobs") a.jobs = unsigned(std::stoul(next()));
        else if (s == "--chunks") a.chunks = unsigned(std::stoul(next()));
        else if (s == "--triple") a.compile.triple = next();
        else if (s == "--cpu") a.compile.cpu = next();
        else if (s == "-O0") a.compile.optLevel = 0;
        else if (s == "-O1") a.compile.optLevel = 1;
        else if (s == "-O2") a.compile.optLevel = 2;
        else if (s == "-O3") a.compile.optLevel = 3;
        else if (s == "--lift-only") a.liftOnly = true;
        else if (s == "--profile") a.profile = unsigned(std::stoul(next()));
        else if (!s.empty() && s[0] != '-') a.binary = s;
        else return false;
    }
    return !a.binary.empty();
}

double since(std::chrono::steady_clock::time_point t) {
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
}

}

int main(int argc, char** argv) {
    Args args;
    if (!parse(argc, argv, args)) {
        fprintf(stderr,
                "usage: xlate-lift [--prefix P] [--function HEX] [--ll out.ll] [--obj-dir DIR] [--jobs N] [--chunks N]\n"
                "                  [--triple T] [--cpu C] [-O0..-O3] [--lift-only] binary\n");
        return 2;
    }
    std::string err;
    auto pe = PeImage::load(args.binary, &err);
    if (!pe) {
        fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    auto t0 = std::chrono::steady_clock::now();
    DiscoveryResult disc = discover(*pe);
    printf("discovery: %zu functions in %.2fs\n", disc.functions.size(), since(t0));

    std::vector<const Function*> fns;
    for (auto& [a, f] : disc.functions)
        if (!args.onlyFunction || a == args.onlyFunction) fns.push_back(&f);
    if (fns.empty()) {
        fprintf(stderr, "no function selected\n");
        return 1;
    }
    unsigned chunks = args.profile ? unsigned(fns.size()) : args.chunks ? args.chunks : std::max(1u, args.jobs * 4);
    chunks = std::min<unsigned>(chunks, unsigned(fns.size()));

    LiftOptions lo;
    lo.prefix = args.prefix;
    std::mutex mu;
    LiftStats total;
    std::atomic<unsigned> nextChunk{0};
    std::atomic<size_t> objectBytes{0};
    std::atomic<int> failures{0};
    double optSum = 0, cgSum = 0, liftSum = 0;
    std::vector<std::tuple<double, uint64_t, size_t, uint32_t>> perFn;
    auto wall = std::chrono::steady_clock::now();

    auto worker = [&]() {
        for (;;) {
            unsigned c = nextChunk++;
            if (c >= chunks) return;
            llvm::LLVMContext ctx;
            Lifter lifter(ctx, *pe, disc, lo);
            auto m = std::make_unique<llvm::Module>(args.prefix + "_chunk" + std::to_string(c), ctx);
            auto tl = std::chrono::steady_clock::now();
            for (size_t i = c; i < fns.size(); i += chunks) lifter.liftFunction(*m, *fns[i]);
            double liftT = since(tl);
            size_t irCount = 0;
            for (auto& F : *m)
                for (auto& BB : F) irCount += BB.size();
            std::string verr;
            llvm::raw_string_ostream vs(verr);
            if (llvm::verifyModule(*m, &vs)) {
                std::lock_guard<std::mutex> g(mu);
                fprintf(stderr, "chunk %u: verifier failed:\n%s\n", c, verr.substr(0, 4000).c_str());
                ++failures;
                continue;
            }
            if (!args.llOut.empty() && chunks == 1) {
                std::error_code ec;
                llvm::raw_fd_ostream o(args.llOut, ec);
                m->print(o, nullptr);
            }
            CompileResult cr;
            if (args.profile) fprintf(stderr, "start %" PRIx64 "\n", fns[c]->entry);
            if (!args.liftOnly) {
                if (!compileModule(*m, args.compile, cr)) {
                    std::lock_guard<std::mutex> g(mu);
                    fprintf(stderr, "chunk %u: %s\n", c, cr.error.c_str());
                    ++failures;
                    continue;
                }
                objectBytes += cr.object.size();
                if (!args.objDir.empty()) {
                    std::ofstream o(args.objDir + "/" + args.prefix + "_chunk" + std::to_string(c) + ".o", std::ios::binary);
                    o.write(cr.object.data(), std::streamsize(cr.object.size()));
                }
            }
            if (args.profile) fprintf(stderr, "done %" PRIx64 "\n", fns[c]->entry);
            std::lock_guard<std::mutex> g(mu);
            liftSum += liftT;
            if (args.profile) perFn.emplace_back(cr.optimizeSeconds + cr.codegenSeconds + liftT, fns[c]->entry, irCount, fns[c]->instructions);
            optSum += cr.optimizeSeconds;
            cgSum += cr.codegenSeconds;
            const auto& s = lifter.stats();
            total.functions += s.functions;
            total.instructions += s.instructions;
            total.unimplemented += s.unimplemented;
            for (auto& [k, v] : s.unimplementedByMnemonic) total.unimplementedByMnemonic[k] += v;
        }
    };
    std::vector<std::thread> threads;
    for (unsigned j = 0; j < args.jobs; ++j) threads.emplace_back(worker);
    for (auto& t : threads) t.join();

    printf("lifted: %" PRIu64 " functions, %" PRIu64 " instructions, %" PRIu64 " unimplemented (%.3f%%)\n",
           total.functions, total.instructions, total.unimplemented,
           100.0 * double(total.unimplemented) / double(std::max<uint64_t>(total.instructions, 1)));
    std::vector<std::pair<std::string, uint64_t>> un(total.unimplementedByMnemonic.begin(), total.unimplementedByMnemonic.end());
    std::sort(un.begin(), un.end(), [](auto& x, auto& y) { return x.second > y.second; });
    printf("unimplemented:");
    for (size_t i = 0; i < std::min<size_t>(un.size(), 40); ++i) printf(" %s:%" PRIu64, un[i].first.c_str(), un[i].second);
    printf("\n");
    std::sort(perFn.begin(), perFn.end(), [](auto& x, auto& y) { return std::get<0>(x) > std::get<0>(y); });
    for (size_t i = 0; i < std::min<size_t>(perFn.size(), args.profile); ++i)
        printf("  %8.2fs  %" PRIx64 "  ir %zu  x86 %u\n", std::get<0>(perFn[i]), std::get<1>(perFn[i]), std::get<2>(perFn[i]), std::get<3>(perFn[i]));
    printf("time: wall %.2fs (%u jobs, %u chunks); cpu lift %.2fs, optimize %.2fs, codegen %.2fs; object %.2f MB\n",
           since(wall), args.jobs, chunks, liftSum, optSum, cgSum, double(objectBytes.load()) / (1024.0 * 1024.0));
    return failures ? 1 : 0;
}
