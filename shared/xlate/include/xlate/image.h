#pragma once

#include "xlate/pe.h"

#include <cstdint>
#include <memory>
#include <string>

namespace xlate {

class MappedImage {
public:
    static std::unique_ptr<MappedImage> map(const PeImage& pe, std::string* error);
    ~MappedImage();
    MappedImage(const MappedImage&) = delete;
    MappedImage& operator=(const MappedImage&) = delete;

    uint64_t base() const { return reinterpret_cast<uint64_t>(mem_); }
    int64_t delta() const { return int64_t(base()) - int64_t(preferred_); }
    size_t size() const { return size_; }
    uint8_t* ptr(uint32_t rva) const { return mem_ + rva; }
    bool atPreferredBase() const { return delta() == 0; }

private:
    MappedImage() = default;
    uint8_t* mem_ = nullptr;
    size_t size_ = 0;
    uint64_t preferred_ = 0;
};

}
