#include "xlate/discover.h"
#include "xlate/image.h"
#include "xlate/pe.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

using namespace xlate;

namespace {

template <typename M> std::vector<std::pair<std::string, uint64_t>> sorted(const M& m) {
    std::vector<std::pair<std::string, uint64_t>> v(m.begin(), m.end());
    std::sort(v.begin(), v.end(), [](auto& a, auto& b) { return a.second > b.second; });
    return v;
}

void dump(const std::filesystem::path& dir, const PeImage& pe, const DiscoveryResult& r) {
    std::filesystem::create_directories(dir);
    {
        std::ofstream o(dir / "mnemonics.tsv");
        for (auto& [k, v] : sorted(r.mnemonics)) o << k << '\t' << v << '\n';
    }
    {
        std::ofstream o(dir / "isa.tsv");
        for (auto& [k, v] : sorted(r.isaSets)) o << k << '\t' << v << '\n';
    }
    {
        std::ofstream o(dir / "imports.tsv");
        for (const auto& i : pe.imports()) {
            auto it = r.importCalls.find(i.dll + "!" + i.name);
            o << i.dll << '\t' << i.name << '\t' << (it == r.importCalls.end() ? 0 : it->second) << '\n';
        }
    }
    {
        std::ofstream o(dir / "functions.tsv");
        char buf[64];
        for (auto& [a, f] : r.functions) {
            snprintf(buf, sizeof buf, "%" PRIx64, a);
            o << buf << '\t' << toString(f.source) << '\t' << f.instructions << '\t' << f.bytes << '\t' << f.blocks.size()
              << '\t' << f.jumpTables.size() << '\t' << f.indirectCalls << '\t' << f.unresolvedJumps << '\n';
        }
    }
    {
        std::ofstream o(dir / "unresolved.tsv");
        char buf[64];
        for (auto& u : r.unresolved) {
            snprintf(buf, sizeof buf, "%" PRIx64 "\t%" PRIx64, u.function, u.address);
            o << buf << '\t' << u.text << '\n';
        }
    }
    {
        std::ofstream o(dir / "gaps.tsv");
        char buf[64];
        for (auto& [a, n] : r.gaps) {
            snprintf(buf, sizeof buf, "%" PRIx64, a);
            o << buf << '\t' << n << '\n';
        }
    }
}

int report(const std::string& path, const std::string& dumpDir, bool tryMap) {
    std::string err;
    auto pe = PeImage::load(path, &err);
    if (!pe) {
        fprintf(stderr, "%s\n", err.c_str());
        return 1;
    }
    printf("== %s\n", path.c_str());
    printf("base %#" PRIx64 "  size %#x  entry %#x  %s  stack %#" PRIx64 "  tls %s  delay-imports %s\n", pe->imageBase(),
           pe->sizeOfImage(), pe->entryRva(), pe->isDll() ? "dll" : "exe", pe->stackReserve(), pe->hasTls() ? "yes" : "no",
           pe->hasDelayImports() ? "yes" : "no");
    for (const auto& s : pe->sections())
        printf("  %-8s rva %#08x vsize %#08x raw %#08x %s%s\n", s.name.c_str(), s.rva, s.virtualSize, s.rawSize,
               s.executable() ? "X" : "-", s.writable() ? "W" : "-");
    std::map<std::string, int> perDll;
    for (const auto& i : pe->imports()) ++perDll[i.dll];
    printf("imports: %zu", pe->imports().size());
    for (auto& [d, n] : perDll) printf("  %s:%d", d.c_str(), n);
    printf("\nexports: %zu  relocations: %zu\n", pe->exports().size(), pe->relocations().size());
    std::map<std::string, int> delayed;
    for (const auto& i : pe->delayImports()) ++delayed[i.dll];
    for (auto& [d, n] : delayed) printf("  delay %s: %d\n", d.c_str(), n);
    for (const auto& i : pe->delayImports()) printf("    %s!%s\n", i.dll.c_str(), i.name.c_str());
    if (pe->tls())
        printf("tls: raw %#" PRIx64 "-%#" PRIx64 " index %#" PRIx64 " callbacks %#" PRIx64 " zerofill %u\n", pe->tls()->startRaw,
               pe->tls()->endRaw, pe->tls()->indexAddress, pe->tls()->callbacks, pe->tls()->zeroFill);
    size_t roots = 0, chained = 0;
    for (const auto& rf : pe->runtimeFunctions()) (rf.chained ? chained : roots)++;
    printf("pdata: %zu roots, %zu chained fragments\n", roots, chained);

    auto r = discover(*pe);
    std::map<std::string, int> bySource;
    size_t tables = 0, tablesBounded = 0, indirectCalls = 0;
    for (auto& [a, f] : r.functions) {
        ++bySource[toString(f.source)];
        tables += f.jumpTables.size();
        for (auto& jt : f.jumpTables) tablesBounded += jt.boundFromCompare;
        indirectCalls += f.indirectCalls;
    }
    printf("functions: %zu", r.functions.size());
    for (auto& [s, n] : bySource) printf("  %s:%d", s.c_str(), n);
    printf("\ninstructions: %" PRIu64 " unique, decode errors %" PRIu64 "\n", r.uniqueInstructions, r.decodeErrors);
    uint64_t gapBytes = 0;
    for (auto& g : r.gaps) gapBytes += g.second;
    printf("coverage: %" PRIu64 "/%" PRIu64 " bytes (%.2f%%), padding %" PRIu64 ", gaps %zu (%" PRIu64 " bytes)\n",
           r.coveredBytes, r.textBytes, 100.0 * double(r.coveredBytes) / double(std::max<uint64_t>(r.textBytes, 1)),
           r.paddingBytes, r.gaps.size(), gapBytes);
    printf("jump tables: %zu (%zu bounded by compare)  indirect calls: %zu  unresolved jumps: %zu  address-taken: %zu\n",
           tables, tablesBounded, indirectCalls, r.unresolved.size(), r.addressTaken.size());
    for (size_t i = 0; i < std::min<size_t>(r.unresolved.size(), 12); ++i)
        printf("  unresolved %#" PRIx64 " in %#" PRIx64 ": %s\n", r.unresolved[i].address, r.unresolved[i].function,
               r.unresolved[i].text.c_str());
    auto isa = sorted(r.isaSets);
    printf("isa sets:");
    for (auto& [k, v] : isa) printf("  %s:%" PRIu64, k.c_str(), v);
    auto mn = sorted(r.mnemonics);
    printf("\nmnemonics: %zu distinct; top:", mn.size());
    for (size_t i = 0; i < std::min<size_t>(mn.size(), 30); ++i) printf(" %s:%" PRIu64, mn[i].first.c_str(), mn[i].second);
    printf("\n");
    if (tryMap) {
        auto m = MappedImage::map(*pe, &err);
        if (!m) printf("map: FAILED %s\n", err.c_str());
        else printf("map: base %#" PRIx64 " %s\n", m->base(), m->atPreferredBase() ? "(preferred)" : "(relocated)");
    }
    if (!dumpDir.empty()) dump(dumpDir, *pe, r);
    return 0;
}

}

int main(int argc, char** argv) {
    std::string dumpDir;
    bool tryMap = false;
    std::vector<std::string> files;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--dump" && i + 1 < argc) dumpDir = argv[++i];
        else if (a == "--map") tryMap = true;
        else files.push_back(a);
    }
    if (files.empty()) {
        fprintf(stderr, "usage: xlate-report [--map] [--dump DIR] binary.exe|.dll ...\n");
        return 2;
    }
    int rc = 0;
    for (const auto& f : files) {
        std::string sub;
        if (!dumpDir.empty()) sub = (std::filesystem::path(dumpDir) / std::filesystem::path(f).stem()).string();
        rc |= report(f, sub, tryMap);
    }
    return rc;
}
