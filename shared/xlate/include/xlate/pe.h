#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace xlate {

struct Section {
    std::string name;
    uint32_t rva = 0;
    uint32_t virtualSize = 0;
    uint32_t rawOffset = 0;
    uint32_t rawSize = 0;
    uint32_t characteristics = 0;

    bool executable() const { return characteristics & 0x20000000u; }
    bool writable() const { return characteristics & 0x80000000u; }
    bool contains(uint32_t r) const { return r >= rva && r < rva + std::max(virtualSize, rawSize); }
};

struct Import {
    std::string dll;
    std::string name;
    uint16_t ordinal = 0;
    uint32_t iatRva = 0;
};

struct Export {
    std::string name;
    uint16_t ordinal = 0;
    uint32_t rva = 0;
};

struct TlsDirectory {
    uint64_t startRaw = 0;
    uint64_t endRaw = 0;
    uint64_t indexAddress = 0;
    uint64_t callbacks = 0;
    uint32_t zeroFill = 0;
    uint32_t characteristics = 0;
};

struct RuntimeFunction {
    uint32_t begin = 0;
    uint32_t end = 0;
    uint32_t unwind = 0;
    bool chained = false;
    uint32_t chainRoot = 0;
};

struct Relocation {
    uint32_t rva = 0;
    uint16_t type = 0;
};

class PeImage {
public:
    static std::optional<PeImage> load(const std::string& path, std::string* error);

    const std::string& path() const { return path_; }
    uint64_t imageBase() const { return imageBase_; }
    uint32_t sizeOfImage() const { return sizeOfImage_; }
    uint32_t sizeOfHeaders() const { return sizeOfHeaders_; }
    uint32_t entryRva() const { return entryRva_; }
    uint64_t stackReserve() const { return stackReserve_; }
    bool isDll() const { return isDll_; }

    const std::vector<Section>& sections() const { return sections_; }
    const std::vector<Import>& imports() const { return imports_; }
    const std::vector<Import>& delayImports() const { return delayImports_; }
    const std::optional<TlsDirectory>& tls() const { return tls_; }
    const std::vector<Export>& exports() const { return exports_; }
    const std::vector<RuntimeFunction>& runtimeFunctions() const { return runtimeFunctions_; }
    const std::vector<Relocation>& relocations() const { return relocations_; }
    const std::vector<uint8_t>& file() const { return file_; }
    bool hasDelayImports() const { return hasDelayImports_; }
    bool hasTls() const { return hasTls_; }

    const Section* sectionFor(uint32_t rva) const;
    const uint8_t* at(uint32_t rva, uint32_t len = 1) const;
    template <typename T> std::optional<T> read(uint32_t rva) const {
        const uint8_t* p = at(rva, sizeof(T));
        if (!p) return std::nullopt;
        T v;
        std::memcpy(&v, p, sizeof(T));
        return v;
    }
    std::string readCString(uint32_t rva) const;
    const Import* importAtIat(uint32_t rva) const;
    bool isCode(uint32_t rva) const;

private:
    bool parse(std::string* error);
    bool parseImports(uint32_t rva, std::string* error);
    bool parseDelayImports(uint32_t rva);
    bool parseTls(uint32_t rva);
    bool parseExports(uint32_t rva, uint32_t size);
    bool parseRuntimeFunctions(uint32_t rva, uint32_t size);
    bool parseRelocations(uint32_t rva, uint32_t size);
    uint32_t chainRootOf(uint32_t unwindRva, int depth) const;

    std::string path_;
    std::vector<uint8_t> file_;
    uint64_t imageBase_ = 0;
    uint32_t sizeOfImage_ = 0;
    uint32_t sizeOfHeaders_ = 0;
    uint32_t entryRva_ = 0;
    uint64_t stackReserve_ = 0;
    bool isDll_ = false;
    bool hasDelayImports_ = false;
    bool hasTls_ = false;
    std::vector<Section> sections_;
    std::vector<Import> imports_;
    std::vector<Import> delayImports_;
    std::optional<TlsDirectory> tls_;
    std::map<uint32_t, size_t> importByIat_;
    std::vector<Export> exports_;
    std::vector<RuntimeFunction> runtimeFunctions_;
    std::vector<Relocation> relocations_;
};

}
