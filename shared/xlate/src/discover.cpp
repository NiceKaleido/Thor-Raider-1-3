#include "xlate/discover.h"

#include <Zydis/Zydis.h>

#include <deque>
#include <limits>

namespace xlate {

const char* toString(FunctionSource s) {
    switch (s) {
    case FunctionSource::Pdata: return "pdata";
    case FunctionSource::Entry: return "entry";
    case FunctionSource::Export: return "export";
    case FunctionSource::CallTarget: return "call";
    case FunctionSource::TailCall: return "tail";
    case FunctionSource::RelocPointer: return "pointer";
    }
    return "?";
}

namespace {

constexpr uint32_t kNone = std::numeric_limits<uint32_t>::max();

struct Insn {
    ZydisDecodedInstruction in;
    ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
};

ZydisRegister wide(ZydisRegister r) {
    if (r == ZYDIS_REGISTER_NONE) return r;
    ZydisRegister w = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, r);
    return w == ZYDIS_REGISTER_NONE ? r : w;
}

bool isReg(const ZydisDecodedOperand& o) { return o.type == ZYDIS_OPERAND_TYPE_REGISTER; }
bool isMem(const ZydisDecodedOperand& o) { return o.type == ZYDIS_OPERAND_TYPE_MEMORY; }
bool isImm(const ZydisDecodedOperand& o) { return o.type == ZYDIS_OPERAND_TYPE_IMMEDIATE; }

class Analyzer {
public:
    Analyzer(const PeImage& img, DiscoveryResult& out) : img_(img), out_(out) {
        ZydisDecoderInit(&decoder_, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
        ZydisFormatterInit(&formatter_, ZYDIS_FORMATTER_STYLE_INTEL);
        for (const auto& rf : img_.runtimeFunctions()) {
            ranges_[rf.begin] = &rf;
            if (!rf.chained) pdataRoots_.insert(rf.begin);
        }
        for (const auto& s : img_.sections())
            if (s.executable()) covered_[s.rva].assign(std::max(s.virtualSize, s.rawSize), 0);
    }

    void run() {
        seed(va(img_.entryRva()), FunctionSource::Entry);
        for (const auto& e : img_.exports())
            if (img_.isCode(e.rva)) seed(va(e.rva), FunctionSource::Export);
        for (uint32_t r : pdataRoots_) seed(va(r), FunctionSource::Pdata);
        for (const auto& rel : img_.relocations()) {
            if (rel.type != 10) continue;
            auto v = img_.read<uint64_t>(rel.rva);
            if (!v || !inCode(*v)) continue;
            out_.addressTaken.insert(*v);
            uint32_t r = rva(*v);
            if (pdataRoots_.count(r) || rootOf(r) == kNone) seed(*v, FunctionSource::RelocPointer);
        }
        while (!pending_.empty()) {
            uint64_t a = pending_.front();
            pending_.pop_front();
            analyze(out_.functions[a]);
        }
        coverage();
    }

private:
    uint64_t va(uint32_t r) const { return img_.imageBase() + r; }
    uint32_t rva(uint64_t a) const { return uint32_t(a - img_.imageBase()); }
    bool inCode(uint64_t a) const {
        return a >= img_.imageBase() && a < img_.imageBase() + img_.sizeOfImage() && img_.isCode(rva(a));
    }

    uint32_t rootOf(uint32_t r) const {
        auto it = ranges_.upper_bound(r);
        if (it == ranges_.begin()) return kNone;
        --it;
        if (r >= it->second->end) return kNone;
        return it->second->chained ? it->second->chainRoot : it->second->begin;
    }

    void seed(uint64_t a, FunctionSource s) {
        if (out_.functions.count(a)) return;
        Function f;
        f.entry = a;
        f.source = s;
        f.hasPdata = pdataRoots_.count(rva(a)) != 0;
        out_.functions.emplace(a, std::move(f));
        pending_.push_back(a);
    }

    void markCovered(uint64_t a, uint32_t len) {
        uint32_t r = rva(a);
        auto it = covered_.upper_bound(r);
        if (it == covered_.begin()) return;
        --it;
        for (uint32_t i = 0; i < len; ++i) {
            uint32_t o = r - it->first + i;
            if (o < it->second.size()) it->second[o] = 1;
        }
    }

    std::string format(const Insn& i, uint64_t a) {
        char buf[256];
        ZydisFormatterFormatInstruction(&formatter_, &i.in, i.ops, i.in.operand_count_visible, buf, sizeof(buf), a, nullptr);
        return buf;
    }

    bool decodeAt(uint64_t a, Insn& out) {
        uint32_t r = rva(a);
        const Section* s = img_.sectionFor(r);
        if (!s) return false;
        uint32_t avail = s->rva + s->rawSize > r ? s->rva + s->rawSize - r : 0;
        const uint8_t* p = img_.at(r, std::min<uint32_t>(avail, 15));
        if (!p || !avail) return false;
        return ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder_, p, std::min<uint32_t>(avail, 15), &out.in, out.ops));
    }

    void analyze(Function& f) {
        std::map<uint64_t, Insn> decoded;
        std::set<uint64_t> blockStarts{f.entry};
        std::deque<uint64_t> work{f.entry};
        uint32_t myRoot = rootOf(rva(f.entry));
        auto addBlock = [&](uint64_t t) {
            if (blockStarts.insert(t).second) work.push_back(t);
        };
        while (!work.empty()) {
            uint64_t a = work.front();
            work.pop_front();
            for (;;) {
                if (decoded.count(a)) break;
                if (!inCode(a)) break;
                Insn ins;
                if (!decodeAt(a, ins)) {
                    ++out_.decodeErrors;
                    break;
                }
                const auto& in = ins.in;
                decoded.emplace(a, ins);
                ++f.instructions;
                f.bytes += in.length;
                if (globalDecoded_.insert(a).second) {
                    ++out_.uniqueInstructions;
                    ++out_.mnemonics[ZydisMnemonicGetString(in.mnemonic)];
                    ++out_.isaSets[ZydisISASetGetString(in.meta.isa_set)];
                    markCovered(a, in.length);
                }
                uint64_t next = a + in.length;
                const auto& op0 = ins.ops[0];
                bool stop = false;
                if (in.mnemonic == ZYDIS_MNEMONIC_LEA && ins.ops[1].mem.base == ZYDIS_REGISTER_RIP) {
                    uint64_t t = 0;
                    if (ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &ins.ops[1], a, &t)) && inCode(t)) {
                        uint32_t r = rva(t);
                        out_.addressTaken.insert(t);
                        bool boundary = (r % 16) == 0;
                        if (const uint8_t* prev = img_.at(r - 1)) boundary = boundary || *prev == 0xcc || *prev == 0xc3;
                        if (pdataRoots_.count(r) || (rootOf(r) == kNone && (myRoot != kNone || boundary)))
                            seed(t, FunctionSource::RelocPointer);
                    }
                }
                switch (in.meta.category) {
                case ZYDIS_CATEGORY_RET:
                    stop = true;
                    break;
                case ZYDIS_CATEGORY_INTERRUPT:
                case ZYDIS_CATEGORY_SYSTEM:
                    if (in.mnemonic == ZYDIS_MNEMONIC_INT3 || in.mnemonic == ZYDIS_MNEMONIC_INT ||
                        in.mnemonic == ZYDIS_MNEMONIC_HLT)
                        stop = true;
                    break;
                case ZYDIS_CATEGORY_CALL: {
                    uint64_t t = 0;
                    if (isImm(op0) && ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, a, &t))) {
                        if (inCode(t)) {
                            f.callees.push_back(t);
                            seed(t, FunctionSource::CallTarget);
                        }
                    } else if (isMem(op0) && op0.mem.base == ZYDIS_REGISTER_RIP &&
                               ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, a, &t)) && img_.importAtIat(rva(t))) {
                        const Import* imp = img_.importAtIat(rva(t));
                        ++f.importCalls;
                        ++out_.importCalls[imp->dll + "!" + imp->name];
                    } else {
                        ++f.indirectCalls;
                    }
                    break;
                }
                case ZYDIS_CATEGORY_COND_BR: {
                    uint64_t t = 0;
                    if (ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, a, &t))) addBlock(t);
                    addBlock(next);
                    stop = true;
                    break;
                }
                case ZYDIS_CATEGORY_UNCOND_BR:
                    stop = true;
                    jump(f, ins, a, myRoot, decoded, addBlock);
                    break;
                default:
                    if (in.mnemonic == ZYDIS_MNEMONIC_UD2) stop = true;
                    break;
                }
                if (stop) break;
                uint32_t nr = rva(next);
                if (pdataRoots_.count(nr) && next != f.entry) break;
                a = next;
            }
        }
        f.blocks.assign(blockStarts.begin(), blockStarts.end());
    }

    template <typename AddBlock>
    void jump(Function& f, const Insn& ins, uint64_t a, uint32_t myRoot, const std::map<uint64_t, Insn>& decoded,
              AddBlock&& addBlock) {
        const auto& in = ins.in;
        const auto& op0 = ins.ops[0];
        uint64_t t = 0;
        if (isImm(op0) && ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, a, &t))) {
            uint32_t tr = rva(t);
            uint32_t troot = rootOf(tr);
            if (t == f.entry) {
                addBlock(t);
            } else if (pdataRoots_.count(tr)) {
                f.callees.push_back(t);
                seed(t, FunctionSource::TailCall);
            } else if (myRoot != kNone && troot == myRoot) {
                addBlock(t);
            } else if (troot != kNone) {
                ++f.sharedJumps;
                addBlock(t);
            } else if (out_.functions.count(t)) {
                f.callees.push_back(t);
            } else {
                addBlock(t);
            }
            return;
        }
        if (isMem(op0) && op0.mem.base == ZYDIS_REGISTER_RIP && ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, a, &t)) &&
            img_.importAtIat(rva(t))) {
            const Import* imp = img_.importAtIat(rva(t));
            ++f.importCalls;
            ++out_.importCalls[imp->dll + "!" + imp->name];
            return;
        }
        if (isReg(op0)) {
            JumpTable jt;
            if (resolveJumpTable(wide(op0.reg.value), a, decoded, jt)) {
                for (uint64_t target : jt.targets) addBlock(target);
                f.jumpTables.push_back(std::move(jt));
                return;
            }
        }
        ++f.unresolvedJumps;
        out_.unresolved.push_back({f.entry, a, format(ins, a)});
    }

    bool resolveJumpTable(ZydisRegister target, uint64_t jmpAddr, const std::map<uint64_t, Insn>& decoded, JumpTable& jt) {
        auto prev = [&](uint64_t a) -> const std::pair<const uint64_t, Insn>* {
            auto it = decoded.lower_bound(a);
            if (it == decoded.begin()) return nullptr;
            --it;
            if (it->first + it->second.in.length != a) return nullptr;
            return &*it;
        };
        ZydisRegister base = ZYDIS_REGISTER_NONE, index = ZYDIS_REGISTER_NONE, bound = ZYDIS_REGISTER_NONE;
        int64_t tableRva = -1, indexRva = -1;
        int64_t limit = -1;
        int stage = 0;
        uint64_t cur = jmpAddr;
        for (int steps = 0; steps < 24; ++steps) {
            auto p = prev(cur);
            if (!p) break;
            cur = p->first;
            const Insn& i = p->second;
            const auto& o0 = i.ops[0];
            const auto& o1 = i.ops[1];
            auto m = i.in.mnemonic;
            if (stage == 0) {
                if (m == ZYDIS_MNEMONIC_ADD && isReg(o0) && isReg(o1) && wide(o0.reg.value) == target) {
                    base = wide(o1.reg.value);
                    stage = 1;
                }
            } else if (stage == 1) {
                if ((m == ZYDIS_MNEMONIC_MOV || m == ZYDIS_MNEMONIC_MOVSXD) && isReg(o0) && isMem(o1) &&
                    wide(o0.reg.value) == target && wide(o1.mem.base) == base && o1.mem.scale == 4) {
                    tableRva = o1.mem.disp.value;
                    index = wide(o1.mem.index);
                    bound = index;
                    stage = 2;
                }
            } else {
                if (m == ZYDIS_MNEMONIC_MOVZX && isReg(o0) && isMem(o1) && wide(o0.reg.value) == bound &&
                    o1.size == 8 && o1.mem.scale <= 1 && indexRva < 0 &&
                    (wide(o1.mem.base) == base || wide(o1.mem.index) == base)) {
                    indexRva = o1.mem.disp.value;
                    bound = wide(o1.mem.base) == base ? wide(o1.mem.index) : wide(o1.mem.base);
                    continue;
                }
                if ((m == ZYDIS_MNEMONIC_MOV || m == ZYDIS_MNEMONIC_MOVSXD || m == ZYDIS_MNEMONIC_MOVZX) && isReg(o0) &&
                    isReg(o1) && wide(o0.reg.value) == bound) {
                    bound = wide(o1.reg.value);
                    continue;
                }
                if (m == ZYDIS_MNEMONIC_CMP && isReg(o0) && isImm(o1) && wide(o0.reg.value) == bound) {
                    auto after = decoded.find(cur + i.in.length);
                    if (after != decoded.end()) {
                        auto am = after->second.in.mnemonic;
                        if (am == ZYDIS_MNEMONIC_JNBE) limit = int64_t(o1.imm.value.u) + 1;
                        else if (am == ZYDIS_MNEMONIC_JNB) limit = int64_t(o1.imm.value.u);
                    }
                    break;
                }
            }
        }
        if (stage < 2 || tableRva <= 0) return false;
        jt.jmp = jmpAddr;
        jt.table = va(uint32_t(tableRva));
        uint32_t entries = 0;
        if (indexRva > 0) {
            jt.indexTable = va(uint32_t(indexRva));
            if (limit <= 0 || limit > 4096) return false;
            uint32_t maxIdx = 0;
            for (int64_t k = 0; k < limit; ++k) {
                auto b = img_.read<uint8_t>(uint32_t(indexRva + k));
                if (!b) return false;
                maxIdx = std::max<uint32_t>(maxIdx, *b);
            }
            entries = maxIdx + 1;
            markCovered(jt.indexTable, uint32_t(limit));
            jt.boundFromCompare = true;
        } else if (limit > 0 && limit <= 4096) {
            entries = uint32_t(limit);
            jt.boundFromCompare = true;
        } else {
            for (uint32_t k = 0; k < 1024; ++k) {
                auto e = img_.read<uint32_t>(uint32_t(tableRva + k * 4));
                if (!e || !img_.isCode(*e)) break;
                entries = k + 1;
            }
        }
        if (!entries) return false;
        for (uint32_t k = 0; k < entries; ++k) {
            auto e = img_.read<uint32_t>(uint32_t(tableRva + k * 4));
            if (!e || !img_.isCode(*e)) return false;
            jt.targets.push_back(va(*e));
        }
        jt.entries = entries;
        markCovered(jt.table, entries * 4);
        return true;
    }

    void coverage() {
        for (auto& [secRva, bits] : covered_) {
            const Section* s = img_.sectionFor(secRva);
            uint32_t size = std::min<uint32_t>(uint32_t(bits.size()), s->rawSize);
            out_.textBytes += size;
            uint32_t i = 0;
            while (i < size) {
                if (bits[i]) {
                    ++out_.coveredBytes;
                    ++i;
                    continue;
                }
                uint32_t j = i;
                while (j < size && !bits[j]) ++j;
                if (isPadding(secRva + i, j - i)) out_.paddingBytes += j - i;
                else out_.gaps.push_back({va(secRva + i), j - i});
                i = j;
            }
        }
    }

    bool isPadding(uint32_t r, uint32_t len) {
        uint32_t o = 0;
        while (o < len) {
            const uint8_t* p = img_.at(r + o);
            if (!p) return true;
            if (*p == 0xcc || *p == 0x00 || *p == 0x90) {
                ++o;
                continue;
            }
            Insn ins;
            if (!decodeAt(va(r + o), ins) || ins.in.mnemonic != ZYDIS_MNEMONIC_NOP) return false;
            o += ins.in.length;
        }
        return true;
    }

    const PeImage& img_;
    DiscoveryResult& out_;
    ZydisDecoder decoder_;
    ZydisFormatter formatter_;
    std::map<uint32_t, const RuntimeFunction*> ranges_;
    std::set<uint32_t> pdataRoots_;
    std::deque<uint64_t> pending_;
    std::set<uint64_t> globalDecoded_;
    std::map<uint32_t, std::vector<uint8_t>> covered_;
};

}

DiscoveryResult discover(const PeImage& image) {
    DiscoveryResult r;
    Analyzer(image, r).run();
    return r;
}

}
