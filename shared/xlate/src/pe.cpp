#include "xlate/pe.h"

#include <fstream>
#include <iterator>

namespace xlate {

namespace {

template <typename T> bool rd(const std::vector<uint8_t>& f, size_t off, T* out) {
    if (off + sizeof(T) > f.size()) return false;
    std::memcpy(out, f.data() + off, sizeof(T));
    return true;
}

constexpr uint16_t kMachineAmd64 = 0x8664;
constexpr uint16_t kMagicPe32Plus = 0x20b;
constexpr uint8_t kUnwFlagChainInfo = 0x4;

}

std::optional<PeImage> PeImage::load(const std::string& path, std::string* error) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        if (error) *error = "cannot open " + path;
        return std::nullopt;
    }
    PeImage img;
    img.path_ = path;
    img.file_.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    if (!img.parse(error)) return std::nullopt;
    return img;
}

bool PeImage::parse(std::string* error) {
    auto fail = [&](const char* msg) {
        if (error) *error = path_ + ": " + msg;
        return false;
    };
    uint16_t mz = 0;
    uint32_t lfanew = 0, sig = 0;
    if (!rd(file_, 0, &mz) || mz != 0x5a4d) return fail("not an MZ file");
    if (!rd(file_, 0x3c, &lfanew) || !rd(file_, lfanew, &sig) || sig != 0x00004550) return fail("no PE signature");
    size_t coff = lfanew + 4;
    uint16_t machine = 0, nsec = 0, optSize = 0, chars = 0;
    rd(file_, coff, &machine);
    rd(file_, coff + 2, &nsec);
    rd(file_, coff + 16, &optSize);
    rd(file_, coff + 18, &chars);
    if (machine != kMachineAmd64) return fail("not x86-64");
    isDll_ = chars & 0x2000;
    size_t opt = coff + 20;
    uint16_t magic = 0;
    rd(file_, opt, &magic);
    if (magic != kMagicPe32Plus) return fail("not PE32+");
    rd(file_, opt + 16, &entryRva_);
    rd(file_, opt + 24, &imageBase_);
    rd(file_, opt + 56, &sizeOfImage_);
    rd(file_, opt + 60, &sizeOfHeaders_);
    rd(file_, opt + 72, &stackReserve_);
    uint32_t ndirs = 0;
    rd(file_, opt + 108, &ndirs);
    struct Dir { uint32_t rva = 0, size = 0; };
    std::vector<Dir> dirs(16);
    for (uint32_t i = 0; i < std::min<uint32_t>(ndirs, 16); ++i) {
        rd(file_, opt + 112 + i * 8, &dirs[i].rva);
        rd(file_, opt + 116 + i * 8, &dirs[i].size);
    }
    size_t sh = opt + optSize;
    for (uint16_t i = 0; i < nsec; ++i) {
        size_t o = sh + i * 40;
        if (o + 40 > file_.size()) return fail("truncated section table");
        Section s;
        const char* n = reinterpret_cast<const char*>(file_.data() + o);
        s.name.assign(n, strnlen(n, 8));
        rd(file_, o + 8, &s.virtualSize);
        rd(file_, o + 12, &s.rva);
        rd(file_, o + 16, &s.rawSize);
        rd(file_, o + 20, &s.rawOffset);
        rd(file_, o + 36, &s.characteristics);
        sections_.push_back(s);
    }
    hasTls_ = dirs[9].rva != 0;
    hasDelayImports_ = dirs[13].rva != 0;
    if (dirs[0].rva && !parseExports(dirs[0].rva, dirs[0].size)) return fail("bad export directory");
    if (dirs[1].rva && !parseImports(dirs[1].rva, error)) return false;
    if (dirs[13].rva && !parseDelayImports(dirs[13].rva)) return fail("bad delay import directory");
    if (dirs[9].rva && !parseTls(dirs[9].rva)) return fail("bad TLS directory");
    if (dirs[3].rva && !parseRuntimeFunctions(dirs[3].rva, dirs[3].size)) return fail("bad exception directory");
    if (dirs[5].rva && !parseRelocations(dirs[5].rva, dirs[5].size)) return fail("bad relocation directory");
    return true;
}

const Section* PeImage::sectionFor(uint32_t rva) const {
    for (const auto& s : sections_)
        if (s.contains(rva)) return &s;
    return nullptr;
}

const uint8_t* PeImage::at(uint32_t rva, uint32_t len) const {
    if (rva < sizeOfHeaders_) {
        if (size_t(rva) + len > file_.size()) return nullptr;
        return file_.data() + rva;
    }
    const Section* s = sectionFor(rva);
    if (!s) return nullptr;
    uint32_t off = rva - s->rva;
    if (size_t(off) + len > s->rawSize) return nullptr;
    if (size_t(s->rawOffset) + off + len > file_.size()) return nullptr;
    return file_.data() + s->rawOffset + off;
}

std::string PeImage::readCString(uint32_t rva) const {
    std::string out;
    for (;;) {
        const uint8_t* p = at(rva++);
        if (!p || !*p) break;
        out.push_back(char(*p));
    }
    return out;
}

bool PeImage::isCode(uint32_t rva) const {
    const Section* s = sectionFor(rva);
    return s && s->executable();
}

const Import* PeImage::importAtIat(uint32_t rva) const {
    auto it = importByIat_.find(rva);
    return it == importByIat_.end() ? nullptr : &imports_[it->second];
}

bool PeImage::parseImports(uint32_t rva, std::string* error) {
    for (uint32_t d = rva;; d += 20) {
        auto ilt = read<uint32_t>(d), name = read<uint32_t>(d + 12), iat = read<uint32_t>(d + 16);
        if (!ilt || !name || !iat) {
            if (error) *error = path_ + ": truncated import directory";
            return false;
        }
        if (!*ilt && !*name && !*iat) break;
        std::string dll = readCString(*name);
        uint32_t lookup = *ilt ? *ilt : *iat;
        for (uint32_t i = 0;; ++i) {
            auto e = read<uint64_t>(lookup + i * 8);
            if (!e || !*e) break;
            Import imp;
            imp.dll = dll;
            imp.iatRva = *iat + i * 8;
            if (*e & (1ull << 63)) {
                imp.ordinal = uint16_t(*e & 0xffff);
                imp.name = "#" + std::to_string(imp.ordinal);
            } else {
                imp.name = readCString(uint32_t(*e) + 2);
            }
            importByIat_[imp.iatRva] = imports_.size();
            imports_.push_back(std::move(imp));
        }
    }
    return true;
}

bool PeImage::parseDelayImports(uint32_t rva) {
    for (uint32_t d = rva;; d += 32) {
        auto attrs = read<uint32_t>(d), name = read<uint32_t>(d + 4), iat = read<uint32_t>(d + 12), names = read<uint32_t>(d + 16);
        if (!attrs || !name || !iat || !names) return false;
        if (!*name) break;
        std::string dll = readCString(*name);
        for (uint32_t i = 0;; ++i) {
            auto e = read<uint64_t>(*names + i * 8);
            if (!e || !*e) break;
            Import imp;
            imp.dll = dll;
            imp.iatRva = *iat + i * 8;
            if (*e & (1ull << 63)) {
                imp.ordinal = uint16_t(*e & 0xffff);
                imp.name = "#" + std::to_string(imp.ordinal);
            } else {
                imp.name = readCString(uint32_t(*e) + 2);
            }
            delayImports_.push_back(std::move(imp));
        }
    }
    return true;
}

bool PeImage::parseTls(uint32_t rva) {
    TlsDirectory t;
    auto a = read<uint64_t>(rva), b = read<uint64_t>(rva + 8), c = read<uint64_t>(rva + 16), d = read<uint64_t>(rva + 24);
    auto z = read<uint32_t>(rva + 32), ch = read<uint32_t>(rva + 36);
    if (!a || !b || !c || !d || !z || !ch) return false;
    t.startRaw = *a;
    t.endRaw = *b;
    t.indexAddress = *c;
    t.callbacks = *d;
    t.zeroFill = *z;
    t.characteristics = *ch;
    tls_ = t;
    return true;
}

bool PeImage::parseExports(uint32_t rva, uint32_t) {
    auto base = read<uint32_t>(rva + 16), nfun = read<uint32_t>(rva + 20), nnames = read<uint32_t>(rva + 24);
    auto funs = read<uint32_t>(rva + 28), names = read<uint32_t>(rva + 32), ords = read<uint32_t>(rva + 36);
    if (!base || !nfun || !nnames || !funs || !names || !ords) return false;
    std::map<uint32_t, std::string> nameOf;
    for (uint32_t i = 0; i < *nnames; ++i) {
        auto n = read<uint32_t>(*names + i * 4);
        auto o = read<uint16_t>(*ords + i * 2);
        if (!n || !o) return false;
        nameOf[*o] = readCString(*n);
    }
    for (uint32_t i = 0; i < *nfun; ++i) {
        auto f = read<uint32_t>(*funs + i * 4);
        if (!f) return false;
        if (!*f) continue;
        Export e;
        e.ordinal = uint16_t(*base + i);
        e.rva = *f;
        auto it = nameOf.find(i);
        if (it != nameOf.end()) e.name = it->second;
        exports_.push_back(e);
    }
    return true;
}

uint32_t PeImage::chainRootOf(uint32_t unwindRva, int depth) const {
    if (depth > 32) return 0;
    auto hdr = read<uint32_t>(unwindRva);
    if (!hdr) return 0;
    uint8_t flags = uint8_t((*hdr & 0xff) >> 3);
    uint8_t count = uint8_t((*hdr >> 16) & 0xff);
    if (!(flags & kUnwFlagChainInfo)) return 0;
    uint32_t parent = unwindRva + 4 + ((count + 1u) & ~1u) * 2;
    auto pBegin = read<uint32_t>(parent), pUnwind = read<uint32_t>(parent + 8);
    if (!pBegin || !pUnwind) return 0;
    uint32_t deeper = chainRootOf(*pUnwind, depth + 1);
    return deeper ? deeper : *pBegin;
}

bool PeImage::parseRuntimeFunctions(uint32_t rva, uint32_t size) {
    for (uint32_t o = 0; o + 12 <= size; o += 12) {
        auto b = read<uint32_t>(rva + o), e = read<uint32_t>(rva + o + 4), u = read<uint32_t>(rva + o + 8);
        if (!b || !e || !u) return false;
        if (!*b) continue;
        RuntimeFunction f;
        f.begin = *b;
        f.end = *e;
        f.unwind = *u & ~1u;
        if (!(*u & 1u)) {
            f.chainRoot = chainRootOf(f.unwind, 0);
            f.chained = f.chainRoot != 0;
        }
        runtimeFunctions_.push_back(f);
    }
    return true;
}

bool PeImage::parseRelocations(uint32_t rva, uint32_t size) {
    for (uint32_t o = 0; o + 8 <= size;) {
        auto page = read<uint32_t>(rva + o), blk = read<uint32_t>(rva + o + 4);
        if (!page || !blk || *blk < 8) return false;
        for (uint32_t i = 8; i + 2 <= *blk; i += 2) {
            auto e = read<uint16_t>(rva + o + i);
            if (!e) return false;
            uint16_t type = *e >> 12;
            if (type == 0) continue;
            relocations_.push_back({*page + (*e & 0xfffu), type});
        }
        o += *blk;
    }
    return true;
}

}
