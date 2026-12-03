#pragma once

#include "xlate/cpu.h"
#include "xlate/lift.h"

#include <Zydis/Zydis.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>

#include <map>
#include <optional>
#include <set>

namespace xlate::detail {

struct Decoded {
    ZydisDecodedInstruction in;
    ZydisDecodedOperand ops[ZYDIS_MAX_OPERAND_COUNT];
    uint64_t addr = 0;
    uint64_t next() const { return addr + in.length; }
};

enum Cond { CO, CNO, CB, CNB, CZ, CNZ, CBE, CNBE, CS, CNS, CP, CNP, CL, CNL, CLE, CNLE };

struct RegInfo {
    enum Kind { None, Gpr, Xmm, Other } kind = None;
    int idx = 0;
    unsigned bits = 0;
    bool high = false;
};

RegInfo regInfo(ZydisRegister r);
std::optional<Cond> condFor(ZydisMnemonic m, int* family);

struct ModuleContext {
    llvm::LLVMContext& ctx;
    llvm::Module& module;
    const PeImage& image;
    const DiscoveryResult& discovery;
    const LiftOptions& opts;
    LiftStats& stats;
    const std::set<uint32_t>& relocated;
    const std::set<uint64_t>& pdataRoots;
    llvm::GlobalVariable* imageBase;
    llvm::Function* dispatch;
    llvm::Function* trap;
    llvm::Function* unimpl;
    llvm::Function* helper;
    llvm::Function* stringOp;
    llvm::Function* lifted(uint64_t address);
};

enum HelperKind : int { HelperCpuid = 1, HelperRdtsc = 2, HelperXgetbv = 3, HelperStmxcsr = 4, HelperLdmxcsr = 5 };
enum TrapKind : int { TrapInt3 = 1, TrapUd2 = 2, TrapInt = 3, TrapHlt = 4, TrapFallthrough = 5, TrapBadJump = 6 };

class FunctionLifter {
public:
    FunctionLifter(ModuleContext& mc, const Function& fn);
    bool lift();

    using Value = llvm::Value;
    using Type = llvm::Type;

    ModuleContext& mc;
    const Function& fn;
    llvm::IRBuilder<> b;
    llvm::Function* func = nullptr;
    Value* state = nullptr;
    Value* base = nullptr;
    llvm::AllocaInst* gpr[16] = {};
    llvm::AllocaInst* xmm[16] = {};
    llvm::AllocaInst *fCF = nullptr, *fZF = nullptr, *fSF = nullptr, *fOF = nullptr, *fPF = nullptr;
    std::map<uint64_t, llvm::BasicBlock*> blocks;
    std::map<uint64_t, const JumpTable*> jumpTables;
    ZydisDecoder decoder;

    Type *i1, *i8, *i16, *i32, *i64, *i128, *f32, *f64, *ptr;
    llvm::IntegerType* intTy(unsigned bits) { return llvm::IntegerType::get(mc.ctx, bits); }
    llvm::Constant* cst(unsigned bits, uint64_t v) {
        return llvm::ConstantInt::get(mc.ctx, llvm::APInt(bits, v, false, true));
    }
    llvm::Constant* c64(uint64_t v) { return cst(64, v); }

    bool decode(uint64_t a, Decoded& d);
    bool liftInstruction(const Decoded& d);
    bool liftSse(const Decoded& d, bool* handled);
    void unimplemented(const Decoded& d);

    Value* statePtr(size_t off);
    void loadState(bool all);
    void storeState();
    void reloadVolatile();
    void loadFlags();
    void storeFlags();

    Value* rt(uint64_t va);
    Value* getGpr64(int i);
    void setGpr64(int i, Value* v);
    Value* getReg(ZydisRegister r);
    void setReg(ZydisRegister r, Value* v);
    Value* getRegInfo(const RegInfo& ri);
    void setRegInfo(const RegInfo& ri, Value* v);
    Value* getGprPart(int idx, unsigned bits);
    void setGprPart(int idx, unsigned bits, Value* v);
    Value* fit(Value* v, unsigned bits, bool sign = false);
    Value* ea(const Decoded& d, const ZydisDecodedOperand& op, bool withSegment = true);
    Value* memPtr(Value* addr);
    Value* load(Type* t, Value* addr);
    void store(Value* v, Value* addr);
    Value* read(const Decoded& d, int i, unsigned bits);
    void write(const Decoded& d, int i, Value* v);
    bool immRelocated(const Decoded& d) const;

    Value* xmmGet(int i);
    void xmmSet(int i, Value* v);
    Value* asVec(Value* v, Type* elem, unsigned n);
    Value* toI128(Value* v);
    Value* readXmmOrMem(const Decoded& d, int i, unsigned bits);

    Value* flag(llvm::AllocaInst* f) { return b.CreateLoad(i1, f); }
    void setFlag(llvm::AllocaInst* f, Value* v) { b.CreateStore(v, f); }
    void setZSP(Value* r);
    Value* parity(Value* r);
    Value* cond(Cond c);
    Value* signBit(Value* v);

    void push(Value* v, unsigned bits);
    Value* pop(unsigned bits);
    void emitCall(Value* target, std::optional<uint64_t> direct, uint64_t retVa);
    void emitTailCall(Value* target, std::optional<uint64_t> direct);
    void emitReturn(uint64_t popExtra);
    void emitTrap(uint64_t addr, int kind);
    void emitHelper(int kind, uint64_t addr);
    llvm::BasicBlock* blockFor(uint64_t a);
    bool isFunctionEntry(uint64_t a) const;

    void alu(const Decoded& d, ZydisMnemonic m);
    void incDec(const Decoded& d, bool inc);
    void shift(const Decoded& d, ZydisMnemonic m);
    void doubleShift(const Decoded& d, bool left);
    void mulDiv(const Decoded& d, ZydisMnemonic m);
    void imulMulti(const Decoded& d);
    void bitTest(const Decoded& d, ZydisMnemonic m);
    void bitScan(const Decoded& d, ZydisMnemonic m);
    void stringOp(const Decoded& d);
    void cmpxchg(const Decoded& d);
    void xadd(const Decoded& d);
    void xchg(const Decoded& d);
};

}
