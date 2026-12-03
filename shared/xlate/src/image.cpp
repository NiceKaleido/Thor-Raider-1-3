#include "xlate/image.h"

#include <sys/mman.h>
#include <unistd.h>

namespace xlate {

namespace {

void* reserveAt(uint64_t want, size_t size) {
    int flags = MAP_PRIVATE | MAP_ANON;
#ifdef MAP_FIXED_NOREPLACE
    void* p = mmap(reinterpret_cast<void*>(want), size, PROT_READ | PROT_WRITE, flags | MAP_FIXED_NOREPLACE, -1, 0);
    if (p != MAP_FAILED) return p;
#endif
    void* q = mmap(reinterpret_cast<void*>(want), size, PROT_READ | PROT_WRITE, flags, -1, 0);
    return q == MAP_FAILED ? nullptr : q;
}

}

std::unique_ptr<MappedImage> MappedImage::map(const PeImage& pe, std::string* error) {
    long page = sysconf(_SC_PAGESIZE);
    size_t size = (size_t(pe.sizeOfImage()) + page - 1) & ~size_t(page - 1);
    void* mem = reserveAt(pe.imageBase(), size);
    if (!mem) {
        if (error) *error = "mmap failed for " + pe.path();
        return nullptr;
    }
    std::unique_ptr<MappedImage> img(new MappedImage);
    img->mem_ = static_cast<uint8_t*>(mem);
    img->size_ = size;
    img->preferred_ = pe.imageBase();
    const auto& f = pe.file();
    std::memcpy(img->mem_, f.data(), std::min<size_t>(pe.sizeOfHeaders(), f.size()));
    for (const auto& s : pe.sections()) {
        uint32_t n = std::min(s.rawSize, s.virtualSize ? s.virtualSize : s.rawSize);
        if (!n) continue;
        if (size_t(s.rawOffset) + n > f.size() || size_t(s.rva) + n > size) {
            if (error) *error = "section " + s.name + " out of bounds in " + pe.path();
            return nullptr;
        }
        std::memcpy(img->mem_ + s.rva, f.data() + s.rawOffset, n);
    }
    int64_t d = img->delta();
    if (d) {
        for (const auto& r : pe.relocations()) {
            if (r.type != 10) continue;
            uint64_t v;
            std::memcpy(&v, img->mem_ + r.rva, 8);
            v += uint64_t(d);
            std::memcpy(img->mem_ + r.rva, &v, 8);
        }
    }
    return img;
}

MappedImage::~MappedImage() {
    if (mem_) munmap(mem_, size_);
}

}
