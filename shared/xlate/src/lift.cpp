#include "lift_impl.h"

#include <llvm/IR/Constants.h>
#include <llvm/IR/Function.h>
#include <llvm/IR/GlobalVariable.h>
#include <llvm/IR/MDBuilder.h>

#include <cinttypes>
#include <cstdio>

namespace xlate {

using namespace llvm;
using namespace detail;

std::string liftedName(const LiftOptions& opts, uint64_t address) {
    char buf[64];
    snprintf(buf, sizeof buf, "%s_%" PRIx64, opts.prefix.c_str(), address);
    return buf;
}

std::string imageBaseName(const LiftOptions& opts) { return opts.prefix + "_image_base"; }

namespace detail {

RegInfo regInfo(ZydisRegister r) {
    RegInfo ri;
    switch (ZydisRegisterGetClass(r)) {
    case ZYDIS_REGCLASS_GPR8:
    case ZYDIS_REGCLASS_GPR16:
    case ZYDIS_REGCLASS_GPR32:
    case ZYDIS_REGCLASS_GPR64:
        ri.kind = RegInfo::Gpr;
        ri.idx = ZydisRegisterGetLargestEnclosing(ZYDIS_MACHINE_MODE_LONG_64, r) - ZYDIS_REGISTER_RAX;
        ri.bits = ZydisRegisterGetWidth(ZYDIS_MACHINE_MODE_LONG_64, r);
        ri.high = r == ZYDIS_REGISTER_AH || r == ZYDIS_REGISTER_CH || r == ZYDIS_REGISTER_DH || r == ZYDIS_REGISTER_BH;
        break;
    case ZYDIS_REGCLASS_XMM:
        ri.kind = RegInfo::Xmm;
        ri.idx = r - ZYDIS_REGISTER_XMM0;
        ri.bits = 128;
        break;
    default:
        ri.kind = RegInfo::Other;
        break;
    }
    return ri;
}

std::optional<Cond> condFor(ZydisMnemonic m, int* family) {
#define XLATE_CC(PFX, F)                                                                                                 \
    case ZYDIS_MNEMONIC_##PFX##O: *family = F; return CO;                                                                \
    case ZYDIS_MNEMONIC_##PFX##NO: *family = F; return CNO;                                                              \
    case ZYDIS_MNEMONIC_##PFX##B: *family = F; return CB;                                                                \
    case ZYDIS_MNEMONIC_##PFX##NB: *family = F; return CNB;                                                              \
    case ZYDIS_MNEMONIC_##PFX##Z: *family = F; return CZ;                                                                \
    case ZYDIS_MNEMONIC_##PFX##NZ: *family = F; return CNZ;                                                              \
    case ZYDIS_MNEMONIC_##PFX##BE: *family = F; return CBE;                                                              \
    case ZYDIS_MNEMONIC_##PFX##NBE: *family = F; return CNBE;                                                            \
    case ZYDIS_MNEMONIC_##PFX##S: *family = F; return CS;                                                                \
    case ZYDIS_MNEMONIC_##PFX##NS: *family = F; return CNS;                                                              \
    case ZYDIS_MNEMONIC_##PFX##P: *family = F; return CP;                                                                \
    case ZYDIS_MNEMONIC_##PFX##NP: *family = F; return CNP;                                                              \
    case ZYDIS_MNEMONIC_##PFX##L: *family = F; return CL;                                                                \
    case ZYDIS_MNEMONIC_##PFX##NL: *family = F; return CNL;                                                              \
    case ZYDIS_MNEMONIC_##PFX##LE: *family = F; return CLE;                                                              \
    case ZYDIS_MNEMONIC_##PFX##NLE: *family = F; return CNLE;
    switch (m) {
        XLATE_CC(J, 0)
        XLATE_CC(SET, 1)
        XLATE_CC(CMOV, 2)
    default: return std::nullopt;
    }
#undef XLATE_CC
}

llvm::Function* ModuleContext::lifted(uint64_t address) {
    auto* fty = FunctionType::get(Type::getVoidTy(ctx), {PointerType::getUnqual(ctx)}, false);
    auto callee = module.getOrInsertFunction(liftedName(opts, address), fty);
    return cast<llvm::Function>(callee.getCallee());
}

FunctionLifter::FunctionLifter(ModuleContext& m, const xlate::Function& f) : mc(m), fn(f), b(m.ctx) {
    i1 = b.getInt1Ty();
    i8 = b.getInt8Ty();
    i16 = b.getInt16Ty();
    i32 = b.getInt32Ty();
    i64 = b.getInt64Ty();
    i128 = b.getInt128Ty();
    f32 = b.getFloatTy();
    f64 = b.getDoubleTy();
    ptr = b.getPtrTy();
    ZydisDecoderInit(&decoder, ZYDIS_MACHINE_MODE_LONG_64, ZYDIS_STACK_WIDTH_64);
}

bool FunctionLifter::decode(uint64_t a, Decoded& d) {
    const PeImage& img = mc.image;
    if (a < img.imageBase()) return false;
    uint32_t r = uint32_t(a - img.imageBase());
    const Section* s = img.sectionFor(r);
    if (!s || !s->executable()) return false;
    uint32_t avail = s->rva + s->rawSize > r ? s->rva + s->rawSize - r : 0;
    avail = std::min<uint32_t>(avail, 15);
    const uint8_t* p = img.at(r, avail);
    if (!p || !avail) return false;
    d.addr = a;
    return ZYAN_SUCCESS(ZydisDecoderDecodeFull(&decoder, p, avail, &d.in, d.ops));
}

Value* FunctionLifter::statePtr(size_t off) { return b.CreateConstInBoundsGEP1_64(i8, state, off); }

void FunctionLifter::loadState(bool all) {
    for (int i = 0; i < 16; ++i) {
        bool vol = i == RAX || i == RCX || i == RDX || i == RSP || (i >= R8 && i <= R11);
        if (all || vol) b.CreateStore(b.CreateLoad(i64, statePtr(cpu_offsets::gpr + i * 8)), gpr[i]);
    }
    for (int i = 0; i < 16; ++i) {
        if (all || i < 6) b.CreateStore(b.CreateAlignedLoad(i128, statePtr(cpu_offsets::xmm + i * 16), Align(16)), xmm[i]);
    }
}

void FunctionLifter::storeState() {
    for (int i = 0; i < 16; ++i) b.CreateStore(b.CreateLoad(i64, gpr[i]), statePtr(cpu_offsets::gpr + i * 8));
    for (int i = 0; i < 16; ++i)
        b.CreateAlignedStore(b.CreateLoad(i128, xmm[i]), statePtr(cpu_offsets::xmm + i * 16), Align(16));
}

void FunctionLifter::reloadVolatile() { loadState(false); }

void FunctionLifter::loadFlags() {
    Value* f = b.CreateLoad(i64, statePtr(cpu_offsets::flags));
    auto bit = [&](uint64_t m) { return b.CreateICmpNE(b.CreateAnd(f, c64(m)), c64(0)); };
    setFlag(fCF, bit(flag_bits::CF));
    setFlag(fPF, bit(flag_bits::PF));
    setFlag(fZF, bit(flag_bits::ZF));
    setFlag(fSF, bit(flag_bits::SF));
    setFlag(fOF, bit(flag_bits::OF));
}

void FunctionLifter::storeFlags() {
    auto bit = [&](AllocaInst* a, uint64_t m) { return b.CreateSelect(flag(a), c64(m), c64(0)); };
    Value* f = b.CreateOr(bit(fCF, flag_bits::CF), bit(fPF, flag_bits::PF));
    f = b.CreateOr(f, bit(fZF, flag_bits::ZF));
    f = b.CreateOr(f, bit(fSF, flag_bits::SF));
    f = b.CreateOr(f, bit(fOF, flag_bits::OF));
    b.CreateStore(f, statePtr(cpu_offsets::flags));
}

Value* FunctionLifter::rt(uint64_t va) { return b.CreateAdd(base, c64(va - mc.image.imageBase())); }

Value* FunctionLifter::getGpr64(int i) { return b.CreateLoad(i64, gpr[i]); }
void FunctionLifter::setGpr64(int i, Value* v) { b.CreateStore(v, gpr[i]); }

Value* FunctionLifter::fit(Value* v, unsigned bits, bool sign) {
    unsigned have = v->getType()->getIntegerBitWidth();
    if (have == bits) return v;
    if (have > bits) return b.CreateTrunc(v, intTy(bits));
    return sign ? b.CreateSExt(v, intTy(bits)) : b.CreateZExt(v, intTy(bits));
}

Value* FunctionLifter::getGprPart(int idx, unsigned bits) { return fit(getGpr64(idx), bits); }

void FunctionLifter::setGprPart(int idx, unsigned bits, Value* v) {
    v = fit(v, bits);
    if (bits == 64) return setGpr64(idx, v);
    if (bits == 32) return setGpr64(idx, b.CreateZExt(v, i64));
    uint64_t mask = bits == 16 ? 0xffffull : 0xffull;
    Value* old = getGpr64(idx);
    setGpr64(idx, b.CreateOr(b.CreateAnd(old, c64(~mask)), b.CreateZExt(v, i64)));
}

Value* FunctionLifter::getRegInfo(const RegInfo& ri) {
    if (ri.kind == RegInfo::Xmm) return xmmGet(ri.idx);
    Value* v = getGpr64(ri.idx);
    if (ri.high) v = b.CreateLShr(v, c64(8));
    return fit(v, ri.bits);
}

void FunctionLifter::setRegInfo(const RegInfo& ri, Value* v) {
    if (ri.kind == RegInfo::Xmm) return xmmSet(ri.idx, v);
    if (!ri.high) return setGprPart(ri.idx, ri.bits, v);
    Value* old = getGpr64(ri.idx);
    Value* nv = b.CreateShl(b.CreateZExt(fit(v, 8), i64), c64(8));
    setGpr64(ri.idx, b.CreateOr(b.CreateAnd(old, c64(~0xff00ull)), nv));
}

Value* FunctionLifter::getReg(ZydisRegister r) { return getRegInfo(regInfo(r)); }
void FunctionLifter::setReg(ZydisRegister r, Value* v) { setRegInfo(regInfo(r), v); }

Value* FunctionLifter::ea(const Decoded& d, const ZydisDecodedOperand& op, bool withSegment) {
    const auto& m = op.mem;
    if (m.base == ZYDIS_REGISTER_RIP) return rt(d.next() + uint64_t(m.disp.value));
    Value* v = c64(uint64_t(m.disp.value));
    if (m.base != ZYDIS_REGISTER_NONE) v = b.CreateAdd(v, fit(getReg(m.base), 64));
    if (m.index != ZYDIS_REGISTER_NONE) {
        Value* idx = fit(getReg(m.index), 64);
        if (m.scale > 1) idx = b.CreateMul(idx, c64(m.scale));
        v = b.CreateAdd(v, idx);
    }
    if (d.in.address_width == 32) v = b.CreateZExt(b.CreateTrunc(v, i32), i64);
    if (withSegment) {
        if (m.segment == ZYDIS_REGISTER_FS) v = b.CreateAdd(v, b.CreateLoad(i64, statePtr(cpu_offsets::fsBase)));
        else if (m.segment == ZYDIS_REGISTER_GS) v = b.CreateAdd(v, b.CreateLoad(i64, statePtr(cpu_offsets::gsBase)));
    }
    return v;
}

Value* FunctionLifter::memPtr(Value* addr) { return b.CreateIntToPtr(addr, ptr); }
Value* FunctionLifter::load(Type* t, Value* addr) { return b.CreateAlignedLoad(t, memPtr(addr), Align(1)); }
void FunctionLifter::store(Value* v, Value* addr) { b.CreateAlignedStore(v, memPtr(addr), Align(1)); }

bool FunctionLifter::immRelocated(const Decoded& d) const {
    uint32_t r = uint32_t(d.addr - mc.image.imageBase());
    auto it = mc.relocated.lower_bound(r);
    return it != mc.relocated.end() && *it < r + d.in.length;
}

Value* FunctionLifter::read(const Decoded& d, int i, unsigned bits) {
    const auto& op = d.ops[i];
    switch (op.type) {
    case ZYDIS_OPERAND_TYPE_REGISTER: {
        RegInfo ri = regInfo(op.reg.value);
        Value* v = getRegInfo(ri);
        if (ri.kind == RegInfo::Xmm) return bits < 128 ? b.CreateTrunc(v, intTy(bits)) : v;
        return fit(v, bits);
    }
    case ZYDIS_OPERAND_TYPE_MEMORY:
        return load(intTy(bits), ea(d, op));
    case ZYDIS_OPERAND_TYPE_IMMEDIATE:
        if (bits == 64 && immRelocated(d)) return rt(op.imm.value.u);
        return cst(bits, op.imm.value.u);
    default:
        return UndefValue::get(intTy(bits));
    }
}

void FunctionLifter::write(const Decoded& d, int i, Value* v) {
    const auto& op = d.ops[i];
    if (op.type == ZYDIS_OPERAND_TYPE_REGISTER) setRegInfo(regInfo(op.reg.value), v);
    else if (op.type == ZYDIS_OPERAND_TYPE_MEMORY) store(v, ea(d, op));
}

Value* FunctionLifter::signBit(Value* v) { return b.CreateICmpSLT(v, ConstantInt::get(v->getType(), 0)); }

Value* FunctionLifter::parity(Value* r) {
    Value* lo = b.CreateTrunc(r, i8);
    Value* pc = b.CreateUnaryIntrinsic(Intrinsic::ctpop, lo);
    return b.CreateICmpEQ(b.CreateAnd(pc, cst(8, 1)), cst(8, 0));
}

void FunctionLifter::setZSP(Value* r) {
    setFlag(fZF, b.CreateICmpEQ(r, ConstantInt::get(r->getType(), 0)));
    setFlag(fSF, signBit(r));
    setFlag(fPF, parity(r));
}

Value* FunctionLifter::cond(Cond c) {
    switch (c) {
    case CO: return flag(fOF);
    case CNO: return b.CreateNot(flag(fOF));
    case CB: return flag(fCF);
    case CNB: return b.CreateNot(flag(fCF));
    case CZ: return flag(fZF);
    case CNZ: return b.CreateNot(flag(fZF));
    case CBE: return b.CreateOr(flag(fCF), flag(fZF));
    case CNBE: return b.CreateNot(b.CreateOr(flag(fCF), flag(fZF)));
    case CS: return flag(fSF);
    case CNS: return b.CreateNot(flag(fSF));
    case CP: return flag(fPF);
    case CNP: return b.CreateNot(flag(fPF));
    case CL: return b.CreateICmpNE(flag(fSF), flag(fOF));
    case CNL: return b.CreateICmpEQ(flag(fSF), flag(fOF));
    case CLE: return b.CreateOr(flag(fZF), b.CreateICmpNE(flag(fSF), flag(fOF)));
    case CNLE: return b.CreateAnd(b.CreateNot(flag(fZF)), b.CreateICmpEQ(flag(fSF), flag(fOF)));
    }
    return b.getFalse();
}

void FunctionLifter::push(Value* v, unsigned bits) {
    Value* sp = b.CreateSub(getGpr64(RSP), c64(bits / 8));
    store(fit(v, bits), sp);
    setGpr64(RSP, sp);
}

Value* FunctionLifter::pop(unsigned bits) {
    Value* sp = getGpr64(RSP);
    Value* v = load(intTy(bits), sp);
    setGpr64(RSP, b.CreateAdd(sp, c64(bits / 8)));
    return v;
}

bool FunctionLifter::isFunctionEntry(uint64_t a) const { return mc.discovery.functions.count(a) != 0; }

BasicBlock* FunctionLifter::blockFor(uint64_t a) {
    auto it = blocks.find(a);
    return it == blocks.end() ? nullptr : it->second;
}

void FunctionLifter::emitCall(Value* target, std::optional<uint64_t> direct, uint64_t retVa) {
    if (direct && mc.opts.dispatchTargets.count(*direct)) {
        target = rt(*direct);
        direct.reset();
    }
    push(rt(retVa), 64);
    storeState();
    if (direct) b.CreateCall(mc.lifted(*direct), {state});
    else b.CreateCall(mc.dispatch, {state, target});
    reloadVolatile();
}

void FunctionLifter::emitTailCall(Value* target, std::optional<uint64_t> direct) {
    if (direct && mc.opts.dispatchTargets.count(*direct)) {
        target = rt(*direct);
        direct.reset();
    }
    storeState();
    if (mc.opts.syncFlags) storeFlags();
    if (direct) {
        CallInst* c = b.CreateCall(mc.lifted(*direct), {state});
        c->setTailCallKind(CallInst::TCK_MustTail);
    } else {
        CallInst* c = b.CreateCall(mc.dispatch, {state, target});
        c->setTailCallKind(CallInst::TCK_Tail);
    }
    b.CreateRetVoid();
}

void FunctionLifter::emitReturn(uint64_t popExtra) {
    setGpr64(RSP, b.CreateAdd(getGpr64(RSP), c64(8 + popExtra)));
    storeState();
    if (mc.opts.syncFlags) storeFlags();
    b.CreateRetVoid();
}

void FunctionLifter::emitTrap(uint64_t addr, int kind) {
    storeState();
    b.CreateCall(mc.trap, {state, rt(addr), b.getInt32(kind)});
    b.CreateUnreachable();
}

void FunctionLifter::emitHelper(int kind, uint64_t addr) {
    storeState();
    b.CreateCall(mc.helper, {state, b.getInt32(kind), rt(addr)});
    loadState(true);
}

void FunctionLifter::unimplemented(const Decoded& d) {
    ++mc.stats.unimplemented;
    ++mc.stats.unimplementedByMnemonic[ZydisMnemonicGetString(d.in.mnemonic)];
    storeState();
    b.CreateCall(mc.unimpl, {state, rt(d.addr), b.getInt32(d.in.mnemonic)});
    loadState(true);
}

bool FunctionLifter::lift() {
    func = mc.lifted(fn.entry);
    if (!func->empty()) return true;
    func->addParamAttr(0, Attribute::NoAlias);
    func->addFnAttr(Attribute::NoUnwind);
    func->addFnAttr(Attribute::NoInline);
    state = func->getArg(0);
    BasicBlock* entry = BasicBlock::Create(mc.ctx, "entry", func);
    b.SetInsertPoint(entry);
    for (int i = 0; i < 16; ++i) gpr[i] = b.CreateAlloca(i64);
    for (int i = 0; i < 16; ++i) xmm[i] = b.CreateAlloca(i128);
    fCF = b.CreateAlloca(i1);
    fZF = b.CreateAlloca(i1);
    fSF = b.CreateAlloca(i1);
    fOF = b.CreateAlloca(i1);
    fPF = b.CreateAlloca(i1);
    auto* baseLoad = b.CreateLoad(i64, mc.imageBase);
    baseLoad->setMetadata(LLVMContext::MD_invariant_load, MDNode::get(mc.ctx, {}));
    base = baseLoad;
    loadState(true);
    if (mc.opts.syncFlags) loadFlags();
    else
        for (auto* f : {fCF, fZF, fSF, fOF, fPF}) setFlag(f, b.getFalse());
    for (uint64_t a : fn.blocks) blocks[a] = BasicBlock::Create(mc.ctx, "", func);
    for (const auto& jt : fn.jumpTables) jumpTables[jt.jmp] = &jt;
    b.CreateBr(blocks.at(fn.entry));
    for (auto& [start, bb] : blocks) {
        b.SetInsertPoint(bb);
        uint64_t cur = start;
        for (;;) {
            Decoded d;
            if (!decode(cur, d)) {
                emitTrap(cur, TrapBadJump);
                break;
            }
            ++mc.stats.instructions;
            if (liftInstruction(d)) break;
            if (mc.opts.singleInstruction) {
                storeState();
                storeFlags();
                b.CreateRetVoid();
                break;
            }
            uint64_t next = d.next();
            if (BasicBlock* nb = blockFor(next)) {
                b.CreateBr(nb);
                break;
            }
            if (mc.pdataRoots.count(next) && next != fn.entry) {
                emitTrap(next, TrapFallthrough);
                break;
            }
            cur = next;
        }
    }
    ++mc.stats.functions;
    return true;
}

void FunctionLifter::alu(const Decoded& d, ZydisMnemonic m) {
    unsigned w = d.ops[0].size;
    Value* bv = read(d, 1, w);
    bool locked = (d.in.attributes & ZYDIS_ATTRIB_HAS_LOCK) && d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY;
    Value* a = nullptr;
    Value* r = nullptr;
    Value* carry = nullptr;
    AtomicRMWInst::BinOp rmw = AtomicRMWInst::BAD_BINOP;
    switch (m) {
    case ZYDIS_MNEMONIC_ADD: rmw = AtomicRMWInst::Add; break;
    case ZYDIS_MNEMONIC_SUB: rmw = AtomicRMWInst::Sub; break;
    case ZYDIS_MNEMONIC_AND: rmw = AtomicRMWInst::And; break;
    case ZYDIS_MNEMONIC_OR: rmw = AtomicRMWInst::Or; break;
    case ZYDIS_MNEMONIC_XOR: rmw = AtomicRMWInst::Xor; break;
    default: break;
    }
    if (locked && rmw != AtomicRMWInst::BAD_BINOP) {
        a = b.CreateAtomicRMW(rmw, memPtr(ea(d, d.ops[0])), bv, Align(w / 8), AtomicOrdering::SequentiallyConsistent);
    } else {
        a = read(d, 0, w);
    }
    switch (m) {
    case ZYDIS_MNEMONIC_ADD: r = b.CreateAdd(a, bv); break;
    case ZYDIS_MNEMONIC_ADC:
        carry = b.CreateZExt(flag(fCF), intTy(w));
        r = b.CreateAdd(b.CreateAdd(a, bv), carry);
        break;
    case ZYDIS_MNEMONIC_SUB:
    case ZYDIS_MNEMONIC_CMP: r = b.CreateSub(a, bv); break;
    case ZYDIS_MNEMONIC_SBB:
        carry = b.CreateZExt(flag(fCF), intTy(w));
        r = b.CreateSub(b.CreateSub(a, bv), carry);
        break;
    case ZYDIS_MNEMONIC_AND:
    case ZYDIS_MNEMONIC_TEST: r = b.CreateAnd(a, bv); break;
    case ZYDIS_MNEMONIC_OR: r = b.CreateOr(a, bv); break;
    case ZYDIS_MNEMONIC_XOR: r = b.CreateXor(a, bv); break;
    default: break;
    }
    if (!(locked && rmw != AtomicRMWInst::BAD_BINOP) && m != ZYDIS_MNEMONIC_CMP && m != ZYDIS_MNEMONIC_TEST) write(d, 0, r);
    switch (m) {
    case ZYDIS_MNEMONIC_ADD:
    case ZYDIS_MNEMONIC_ADC: {
        Value* cf = b.CreateICmpULT(r, a);
        if (carry) cf = b.CreateOr(cf, b.CreateAnd(flag(fCF), b.CreateICmpEQ(r, a)));
        setFlag(fCF, cf);
        setFlag(fOF, signBit(b.CreateAnd(b.CreateXor(a, r), b.CreateXor(bv, r))));
        break;
    }
    case ZYDIS_MNEMONIC_SUB:
    case ZYDIS_MNEMONIC_CMP:
    case ZYDIS_MNEMONIC_SBB: {
        Value* cf = b.CreateICmpULT(a, bv);
        if (carry) cf = b.CreateOr(cf, b.CreateAnd(flag(fCF), b.CreateICmpEQ(a, bv)));
        setFlag(fCF, cf);
        setFlag(fOF, signBit(b.CreateAnd(b.CreateXor(a, bv), b.CreateXor(a, r))));
        break;
    }
    default:
        setFlag(fCF, b.getFalse());
        setFlag(fOF, b.getFalse());
        break;
    }
    setZSP(r);
}

void FunctionLifter::incDec(const Decoded& d, bool inc) {
    unsigned w = d.ops[0].size;
    Value* one = cst(w, 1);
    Value* r;
    if ((d.in.attributes & ZYDIS_ATTRIB_HAS_LOCK) && d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        Value* old = b.CreateAtomicRMW(inc ? AtomicRMWInst::Add : AtomicRMWInst::Sub, memPtr(ea(d, d.ops[0])), one,
                                       Align(w / 8), AtomicOrdering::SequentiallyConsistent);
        r = inc ? b.CreateAdd(old, one) : b.CreateSub(old, one);
    } else {
        Value* a = read(d, 0, w);
        r = inc ? b.CreateAdd(a, one) : b.CreateSub(a, one);
        write(d, 0, r);
    }
    APInt lim = inc ? APInt::getSignedMinValue(w) : APInt::getSignedMaxValue(w);
    setFlag(fOF, b.CreateICmpEQ(r, ConstantInt::get(mc.ctx, lim)));
    setZSP(r);
}

void FunctionLifter::shift(const Decoded& d, ZydisMnemonic m) {
    unsigned w = d.ops[0].size;
    Type* T = intTy(w);
    Value* a = read(d, 0, w);
    Value* cnt = d.in.operand_count_visible >= 2 ? read(d, 1, 8) : cst(8, 1);
    Value* c = b.CreateZExt(b.CreateAnd(cnt, cst(8, w == 64 ? 63 : 31)), i64);
    Value* zero = b.CreateICmpEQ(c, c64(0));
    Value *r, *cf, *of;
    if (m == ZYDIS_MNEMONIC_ROL || m == ZYDIS_MNEMONIC_ROR) {
        Value* cT = fit(c, w);
        r = b.CreateIntrinsic(m == ZYDIS_MNEMONIC_ROL ? Intrinsic::fshl : Intrinsic::fshr, {T}, {a, a, cT});
        Value* msb = signBit(r);
        if (m == ZYDIS_MNEMONIC_ROL) {
            cf = b.CreateTrunc(r, i1);
            of = b.CreateXor(msb, cf);
        } else {
            cf = msb;
            of = b.CreateXor(msb, b.CreateTrunc(b.CreateLShr(r, ConstantInt::get(T, w - 2)), i1));
        }
        write(d, 0, r);
        setFlag(fCF, b.CreateSelect(zero, flag(fCF), cf));
        setFlag(fOF, b.CreateSelect(zero, flag(fOF), of));
        return;
    }
    Value* c1 = b.CreateSelect(zero, c64(0), b.CreateSub(c, c64(1)));
    bool sar = m == ZYDIS_MNEMONIC_SAR;
    Value* a64 = w == 64 ? a : (sar ? b.CreateSExt(a, i64) : b.CreateZExt(a, i64));
    Value* r64;
    if (m == ZYDIS_MNEMONIC_SHL) {
        r64 = b.CreateShl(a64, c);
        cf = b.CreateTrunc(b.CreateLShr(b.CreateShl(a64, c1), c64(w - 1)), i1);
        r = fit(r64, w);
        of = b.CreateXor(signBit(r), cf);
    } else if (m == ZYDIS_MNEMONIC_SHR) {
        r64 = b.CreateLShr(a64, c);
        cf = b.CreateTrunc(b.CreateLShr(a64, c1), i1);
        r = fit(r64, w);
        of = signBit(a);
    } else {
        r64 = b.CreateAShr(a64, c);
        cf = b.CreateTrunc(b.CreateAShr(a64, c1), i1);
        r = fit(r64, w);
        of = b.getFalse();
    }
    write(d, 0, r);
    setFlag(fCF, b.CreateSelect(zero, flag(fCF), cf));
    setFlag(fOF, b.CreateSelect(zero, flag(fOF), of));
    setFlag(fZF, b.CreateSelect(zero, flag(fZF), b.CreateICmpEQ(r, ConstantInt::get(T, 0))));
    setFlag(fSF, b.CreateSelect(zero, flag(fSF), signBit(r)));
    setFlag(fPF, b.CreateSelect(zero, flag(fPF), parity(r)));
}

void FunctionLifter::doubleShift(const Decoded& d, bool left) {
    unsigned w = d.ops[0].size;
    Type* T = intTy(w);
    Value* a = read(d, 0, w);
    Value* s = read(d, 1, w);
    Value* cnt = read(d, 2, 8);
    Value* c8 = b.CreateAnd(cnt, cst(8, w == 64 ? 63 : 31));
    Value* zero = b.CreateICmpEQ(c8, cst(8, 0));
    Value* cT = b.CreateURem(fit(c8, w), ConstantInt::get(T, w));
    Value* c1 = b.CreateSelect(b.CreateICmpEQ(cT, ConstantInt::get(T, 0)), ConstantInt::get(T, 0),
                               b.CreateSub(cT, ConstantInt::get(T, 1)));
    Value *r, *cf;
    if (left) {
        r = b.CreateIntrinsic(Intrinsic::fshl, {T}, {a, s, cT});
        cf = signBit(b.CreateShl(a, c1));
    } else {
        r = b.CreateIntrinsic(Intrinsic::fshr, {T}, {s, a, cT});
        cf = b.CreateTrunc(b.CreateLShr(a, c1), i1);
    }
    write(d, 0, r);
    Value* of = b.CreateXor(signBit(r), signBit(a));
    setFlag(fCF, b.CreateSelect(zero, flag(fCF), cf));
    setFlag(fOF, b.CreateSelect(zero, flag(fOF), of));
    setFlag(fZF, b.CreateSelect(zero, flag(fZF), b.CreateICmpEQ(r, ConstantInt::get(T, 0))));
    setFlag(fSF, b.CreateSelect(zero, flag(fSF), signBit(r)));
    setFlag(fPF, b.CreateSelect(zero, flag(fPF), parity(r)));
}

void FunctionLifter::mulDiv(const Decoded& d, ZydisMnemonic m) {
    unsigned w = d.ops[0].size;
    Value* src = read(d, 0, w);
    bool sign = m == ZYDIS_MNEMONIC_IMUL || m == ZYDIS_MNEMONIC_IDIV;
    Type* W2 = intTy(w * 2);
    if (m == ZYDIS_MNEMONIC_MUL || m == ZYDIS_MNEMONIC_IMUL) {
        Value* lo = getGprPart(RAX, w);
        Value* p = b.CreateMul(fit(lo, w * 2, sign), fit(src, w * 2, sign));
        Value* rlo = b.CreateTrunc(p, intTy(w));
        Value* rhi = b.CreateTrunc(b.CreateLShr(p, ConstantInt::get(W2, w)), intTy(w));
        Value* ovf = sign ? b.CreateICmpNE(b.CreateSExt(rlo, W2), p) : b.CreateICmpNE(rhi, ConstantInt::get(intTy(w), 0));
        if (w == 8) setGprPart(RAX, 16, p);
        else {
            setGprPart(RAX, w, rlo);
            setGprPart(RDX, w, rhi);
        }
        setFlag(fCF, ovf);
        setFlag(fOF, ovf);
        return;
    }
    Value* num;
    if (w == 8) num = fit(getGprPart(RAX, 16), 16, sign);
    else {
        Value* hi = b.CreateZExt(getGprPart(RDX, w), W2);
        num = b.CreateOr(b.CreateShl(hi, ConstantInt::get(W2, w)), b.CreateZExt(getGprPart(RAX, w), W2));
    }
    Value* den = fit(src, w * 2, sign);
    den = b.CreateSelect(b.CreateICmpEQ(den, ConstantInt::get(W2, 0)), ConstantInt::get(W2, 1), den);
    Value* q = sign ? b.CreateSDiv(num, den) : b.CreateUDiv(num, den);
    Value* rem = sign ? b.CreateSRem(num, den) : b.CreateURem(num, den);
    if (w == 8) {
        Value* ax = b.CreateOr(b.CreateShl(b.CreateZExt(b.CreateTrunc(rem, i8), i16), cst(16, 8)),
                               b.CreateZExt(b.CreateTrunc(q, i8), i16));
        setGprPart(RAX, 16, ax);
    } else {
        setGprPart(RAX, w, b.CreateTrunc(q, intTy(w)));
        setGprPart(RDX, w, b.CreateTrunc(rem, intTy(w)));
    }
}

void FunctionLifter::imulMulti(const Decoded& d) {
    unsigned w = d.ops[0].size;
    bool three = d.in.operand_count_visible >= 3;
    Value* s1 = read(d, three ? 1 : 0, w);
    Value* s2 = read(d, three ? 2 : 1, w);
    Value* p = b.CreateMul(fit(s1, w * 2, true), fit(s2, w * 2, true));
    Value* r = b.CreateTrunc(p, intTy(w));
    Value* ovf = b.CreateICmpNE(b.CreateSExt(r, intTy(w * 2)), p);
    write(d, 0, r);
    setFlag(fCF, ovf);
    setFlag(fOF, ovf);
}

void FunctionLifter::bitTest(const Decoded& d, ZydisMnemonic m) {
    unsigned w = d.ops[0].size;
    Type* T = intTy(w);
    Value* addr = nullptr;
    Value* val;
    Value* idx;
    bool mem = d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY;
    if (mem && d.ops[1].type == ZYDIS_OPERAND_TYPE_REGISTER) {
        Value* off = fit(read(d, 1, w), 64, true);
        unsigned lg = w == 16 ? 4 : w == 32 ? 5 : 6;
        addr = b.CreateAdd(ea(d, d.ops[0]), b.CreateMul(b.CreateAShr(off, c64(lg)), c64(w / 8)));
        val = load(T, addr);
        idx = b.CreateAnd(fit(off, w), ConstantInt::get(T, w - 1));
    } else {
        idx = b.CreateAnd(read(d, 1, w), ConstantInt::get(T, w - 1));
        if (mem) {
            addr = ea(d, d.ops[0]);
            val = load(T, addr);
        } else {
            val = read(d, 0, w);
        }
    }
    Value* bit = b.CreateShl(ConstantInt::get(T, 1), idx);
    setFlag(fCF, b.CreateICmpNE(b.CreateAnd(val, bit), ConstantInt::get(T, 0)));
    Value* nv = nullptr;
    if (m == ZYDIS_MNEMONIC_BTS) nv = b.CreateOr(val, bit);
    else if (m == ZYDIS_MNEMONIC_BTR) nv = b.CreateAnd(val, b.CreateNot(bit));
    else if (m == ZYDIS_MNEMONIC_BTC) nv = b.CreateXor(val, bit);
    if (!nv) return;
    if (addr) store(nv, addr);
    else write(d, 0, nv);
}

void FunctionLifter::bitScan(const Decoded& d, ZydisMnemonic m) {
    unsigned w = d.ops[0].size;
    Type* T = intTy(w);
    Value* src = read(d, 1, w);
    Value* isZero = b.CreateICmpEQ(src, ConstantInt::get(T, 0));
    Value* fls = b.getFalse();
    switch (m) {
    case ZYDIS_MNEMONIC_BSF:
    case ZYDIS_MNEMONIC_BSR: {
        Value* r = m == ZYDIS_MNEMONIC_BSF
                       ? b.CreateBinaryIntrinsic(Intrinsic::cttz, src, fls)
                       : b.CreateSub(ConstantInt::get(T, w - 1), b.CreateBinaryIntrinsic(Intrinsic::ctlz, src, fls));
        RegInfo ri = regInfo(d.ops[0].reg.value);
        if (w == 32) {
            Value* old64 = getGpr64(ri.idx);
            setGpr64(ri.idx, b.CreateSelect(isZero, old64, b.CreateZExt(r, i64)));
        } else {
            write(d, 0, b.CreateSelect(isZero, read(d, 0, w), r));
        }
        setFlag(fZF, isZero);
        break;
    }
    case ZYDIS_MNEMONIC_TZCNT:
    case ZYDIS_MNEMONIC_LZCNT: {
        Value* r = b.CreateBinaryIntrinsic(m == ZYDIS_MNEMONIC_TZCNT ? Intrinsic::cttz : Intrinsic::ctlz, src, fls);
        write(d, 0, r);
        setFlag(fCF, isZero);
        setFlag(fZF, b.CreateICmpEQ(r, ConstantInt::get(T, 0)));
        break;
    }
    default: {
        Value* r = b.CreateUnaryIntrinsic(Intrinsic::ctpop, src);
        write(d, 0, r);
        setFlag(fZF, isZero);
        for (auto* f : {fCF, fOF, fSF, fPF}) setFlag(f, b.getFalse());
        break;
    }
    }
}

void FunctionLifter::cmpxchg(const Decoded& d) {
    unsigned w = d.ops[0].size;
    Value* acc = getGprPart(RAX, w);
    Value* src = read(d, 1, w);
    Value *old, *ok;
    if (d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        auto* x = b.CreateAtomicCmpXchg(memPtr(ea(d, d.ops[0])), acc, src, Align(w / 8),
                                        AtomicOrdering::SequentiallyConsistent, AtomicOrdering::SequentiallyConsistent);
        old = b.CreateExtractValue(x, 0);
        ok = b.CreateExtractValue(x, 1);
    } else {
        old = read(d, 0, w);
        ok = b.CreateICmpEQ(old, acc);
        write(d, 0, b.CreateSelect(ok, src, old));
    }
    Value* rax = getGpr64(RAX);
    setGprPart(RAX, w, old);
    Value* raxNew = getGpr64(RAX);
    setGpr64(RAX, b.CreateSelect(ok, rax, raxNew));
    Value* r = b.CreateSub(acc, old);
    setFlag(fCF, b.CreateICmpULT(acc, old));
    setFlag(fOF, signBit(b.CreateAnd(b.CreateXor(acc, old), b.CreateXor(acc, r))));
    setZSP(r);
}

void FunctionLifter::xadd(const Decoded& d) {
    unsigned w = d.ops[0].size;
    Value* src = read(d, 1, w);
    Value* old;
    if (d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        old = b.CreateAtomicRMW(AtomicRMWInst::Add, memPtr(ea(d, d.ops[0])), src, Align(w / 8),
                                AtomicOrdering::SequentiallyConsistent);
    } else {
        old = read(d, 0, w);
        write(d, 0, b.CreateAdd(old, src));
    }
    Value* r = b.CreateAdd(old, src);
    write(d, 1, old);
    setFlag(fCF, b.CreateICmpULT(r, old));
    setFlag(fOF, signBit(b.CreateAnd(b.CreateXor(old, r), b.CreateXor(src, r))));
    setZSP(r);
}

void FunctionLifter::xchg(const Decoded& d) {
    unsigned w = d.ops[0].size;
    if (d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY || d.ops[1].type == ZYDIS_OPERAND_TYPE_MEMORY) {
        int mi = d.ops[0].type == ZYDIS_OPERAND_TYPE_MEMORY ? 0 : 1;
        int ri = 1 - mi;
        Value* v = read(d, ri, w);
        Value* old = b.CreateAtomicRMW(AtomicRMWInst::Xchg, memPtr(ea(d, d.ops[mi])), v, Align(w / 8),
                                       AtomicOrdering::SequentiallyConsistent);
        write(d, ri, old);
        return;
    }
    Value* a = read(d, 0, w);
    Value* c = read(d, 1, w);
    write(d, 0, c);
    write(d, 1, a);
}

void FunctionLifter::stringOp(const Decoded& d) {
    int rep = 0;
    if (d.in.attributes & (ZYDIS_ATTRIB_HAS_REP | ZYDIS_ATTRIB_HAS_REPE)) rep = 1;
    if (d.in.attributes & ZYDIS_ATTRIB_HAS_REPNE) rep = 2;
    storeState();
    Value* f = b.CreateCall(mc.stringOp, {state, b.getInt32(d.in.mnemonic), b.getInt32(rep)});
    loadState(true);
    switch (d.in.mnemonic) {
    case ZYDIS_MNEMONIC_CMPSB:
    case ZYDIS_MNEMONIC_CMPSW:
    case ZYDIS_MNEMONIC_CMPSD:
    case ZYDIS_MNEMONIC_CMPSQ:
    case ZYDIS_MNEMONIC_SCASB:
    case ZYDIS_MNEMONIC_SCASW:
    case ZYDIS_MNEMONIC_SCASD:
    case ZYDIS_MNEMONIC_SCASQ: {
        auto bit = [&](uint64_t m) { return b.CreateICmpNE(b.CreateAnd(f, c64(m)), c64(0)); };
        setFlag(fCF, bit(flag_bits::CF));
        setFlag(fPF, bit(flag_bits::PF));
        setFlag(fZF, bit(flag_bits::ZF));
        setFlag(fSF, bit(flag_bits::SF));
        setFlag(fOF, bit(flag_bits::OF));
        break;
    }
    default: break;
    }
}

bool FunctionLifter::liftInstruction(const Decoded& d) {
    const auto& in = d.in;
    auto m = in.mnemonic;
    const auto& op0 = d.ops[0];
    if (in.meta.category == ZYDIS_CATEGORY_STRINGOP) {
        stringOp(d);
        return false;
    }
    int family = -1;
    if (auto c = condFor(m, &family)) {
        if (family == 0) {
            uint64_t t = 0;
            ZydisCalcAbsoluteAddress(&in, &op0, d.addr, &t);
            BasicBlock* tb = blockFor(t);
            BasicBlock* fb = blockFor(d.next());
            if (!tb || !fb) {
                emitTrap(d.addr, TrapBadJump);
                return true;
            }
            b.CreateCondBr(cond(*c), tb, fb);
            return true;
        }
        if (family == 1) {
            write(d, 0, b.CreateZExt(cond(*c), i8));
            return false;
        }
        unsigned w = op0.size;
        Value* src = read(d, 1, w);
        write(d, 0, b.CreateSelect(cond(*c), src, read(d, 0, w)));
        return false;
    }
    switch (m) {
    case ZYDIS_MNEMONIC_MOV: {
        unsigned w = op0.size;
        if (regInfo(op0.reg.value).kind == RegInfo::Other && op0.type == ZYDIS_OPERAND_TYPE_REGISTER) break;
        write(d, 0, read(d, 1, w));
        return false;
    }
    case ZYDIS_MNEMONIC_MOVZX:
        write(d, 0, fit(read(d, 1, d.ops[1].size), op0.size));
        return false;
    case ZYDIS_MNEMONIC_MOVSX:
    case ZYDIS_MNEMONIC_MOVSXD:
        write(d, 0, fit(read(d, 1, d.ops[1].size), op0.size, true));
        return false;
    case ZYDIS_MNEMONIC_LEA:
        write(d, 0, fit(ea(d, d.ops[1], false), op0.size));
        return false;
    case ZYDIS_MNEMONIC_ADD:
    case ZYDIS_MNEMONIC_ADC:
    case ZYDIS_MNEMONIC_SUB:
    case ZYDIS_MNEMONIC_SBB:
    case ZYDIS_MNEMONIC_AND:
    case ZYDIS_MNEMONIC_OR:
    case ZYDIS_MNEMONIC_XOR:
    case ZYDIS_MNEMONIC_CMP:
    case ZYDIS_MNEMONIC_TEST:
        alu(d, m);
        return false;
    case ZYDIS_MNEMONIC_INC:
    case ZYDIS_MNEMONIC_DEC:
        incDec(d, m == ZYDIS_MNEMONIC_INC);
        return false;
    case ZYDIS_MNEMONIC_NEG: {
        unsigned w = op0.size;
        Value* a = read(d, 0, w);
        Value* r = b.CreateNeg(a);
        write(d, 0, r);
        setFlag(fCF, b.CreateICmpNE(a, cst(w, 0)));
        setFlag(fOF, b.CreateICmpEQ(a, ConstantInt::get(mc.ctx, APInt::getSignedMinValue(w))));
        setZSP(r);
        return false;
    }
    case ZYDIS_MNEMONIC_NOT:
        write(d, 0, b.CreateNot(read(d, 0, op0.size)));
        return false;
    case ZYDIS_MNEMONIC_SHL:
    case ZYDIS_MNEMONIC_SHR:
    case ZYDIS_MNEMONIC_SAR:
    case ZYDIS_MNEMONIC_ROL:
    case ZYDIS_MNEMONIC_ROR:
        shift(d, m);
        return false;
    case ZYDIS_MNEMONIC_SHLD:
    case ZYDIS_MNEMONIC_SHRD:
        doubleShift(d, m == ZYDIS_MNEMONIC_SHLD);
        return false;
    case ZYDIS_MNEMONIC_MUL:
    case ZYDIS_MNEMONIC_DIV:
    case ZYDIS_MNEMONIC_IDIV:
        mulDiv(d, m);
        return false;
    case ZYDIS_MNEMONIC_IMUL:
        if (in.operand_count_visible == 1) mulDiv(d, m);
        else imulMulti(d);
        return false;
    case ZYDIS_MNEMONIC_CBW:
        setGprPart(RAX, 16, fit(getGprPart(RAX, 8), 16, true));
        return false;
    case ZYDIS_MNEMONIC_CWDE:
        setGprPart(RAX, 32, fit(getGprPart(RAX, 16), 32, true));
        return false;
    case ZYDIS_MNEMONIC_CDQE:
        setGpr64(RAX, fit(getGprPart(RAX, 32), 64, true));
        return false;
    case ZYDIS_MNEMONIC_CWD:
        setGprPart(RDX, 16, b.CreateAShr(getGprPart(RAX, 16), cst(16, 15)));
        return false;
    case ZYDIS_MNEMONIC_CDQ:
        setGprPart(RDX, 32, b.CreateAShr(getGprPart(RAX, 32), cst(32, 31)));
        return false;
    case ZYDIS_MNEMONIC_CQO:
        setGpr64(RDX, b.CreateAShr(getGpr64(RAX), c64(63)));
        return false;
    case ZYDIS_MNEMONIC_PUSH: {
        unsigned w = in.operand_width;
        push(read(d, 0, w), w);
        return false;
    }
    case ZYDIS_MNEMONIC_POP: {
        unsigned w = in.operand_width;
        write(d, 0, pop(w));
        return false;
    }
    case ZYDIS_MNEMONIC_PUSHFQ: {
        storeFlags();
        push(b.CreateOr(b.CreateLoad(i64, statePtr(cpu_offsets::flags)), c64(2)), 64);
        return false;
    }
    case ZYDIS_MNEMONIC_POPFQ:
        b.CreateStore(pop(64), statePtr(cpu_offsets::flags));
        loadFlags();
        return false;
    case ZYDIS_MNEMONIC_XCHG:
        xchg(d);
        return false;
    case ZYDIS_MNEMONIC_BSWAP:
        write(d, 0, b.CreateUnaryIntrinsic(Intrinsic::bswap, read(d, 0, op0.size)));
        return false;
    case ZYDIS_MNEMONIC_CMPXCHG:
        cmpxchg(d);
        return false;
    case ZYDIS_MNEMONIC_XADD:
        xadd(d);
        return false;
    case ZYDIS_MNEMONIC_BT:
    case ZYDIS_MNEMONIC_BTS:
    case ZYDIS_MNEMONIC_BTR:
    case ZYDIS_MNEMONIC_BTC:
        bitTest(d, m);
        return false;
    case ZYDIS_MNEMONIC_BSF:
    case ZYDIS_MNEMONIC_BSR:
    case ZYDIS_MNEMONIC_TZCNT:
    case ZYDIS_MNEMONIC_LZCNT:
    case ZYDIS_MNEMONIC_POPCNT:
        bitScan(d, m);
        return false;
    case ZYDIS_MNEMONIC_NOP:
    case ZYDIS_MNEMONIC_PAUSE:
    case ZYDIS_MNEMONIC_PREFETCH:
    case ZYDIS_MNEMONIC_PREFETCHW:
    case ZYDIS_MNEMONIC_PREFETCHT0:
    case ZYDIS_MNEMONIC_PREFETCHT1:
    case ZYDIS_MNEMONIC_PREFETCHT2:
    case ZYDIS_MNEMONIC_PREFETCHNTA:
    case ZYDIS_MNEMONIC_ENDBR64:
        return false;
    case ZYDIS_MNEMONIC_LFENCE:
    case ZYDIS_MNEMONIC_MFENCE:
    case ZYDIS_MNEMONIC_SFENCE:
        b.CreateFence(AtomicOrdering::SequentiallyConsistent);
        return false;
    case ZYDIS_MNEMONIC_CLD:
    case ZYDIS_MNEMONIC_STD:
        b.CreateStore(b.getInt32(m == ZYDIS_MNEMONIC_STD), statePtr(cpu_offsets::df));
        return false;
    case ZYDIS_MNEMONIC_STMXCSR:
        store(b.CreateLoad(i32, statePtr(cpu_offsets::mxcsr)), ea(d, op0));
        return false;
    case ZYDIS_MNEMONIC_LDMXCSR:
        b.CreateStore(load(i32, ea(d, op0)), statePtr(cpu_offsets::mxcsr));
        return false;
    case ZYDIS_MNEMONIC_CPUID:
        emitHelper(HelperCpuid, d.addr);
        return false;
    case ZYDIS_MNEMONIC_RDTSC:
        emitHelper(HelperRdtsc, d.addr);
        return false;
    case ZYDIS_MNEMONIC_XGETBV:
        emitHelper(HelperXgetbv, d.addr);
        return false;
    case ZYDIS_MNEMONIC_JRCXZ:
    case ZYDIS_MNEMONIC_JECXZ: {
        uint64_t t = 0;
        ZydisCalcAbsoluteAddress(&in, &op0, d.addr, &t);
        BasicBlock* tb = blockFor(t);
        BasicBlock* fb = blockFor(d.next());
        if (!tb || !fb) {
            emitTrap(d.addr, TrapBadJump);
            return true;
        }
        unsigned w = m == ZYDIS_MNEMONIC_JRCXZ ? 64 : 32;
        b.CreateCondBr(b.CreateICmpEQ(getGprPart(RCX, w), cst(w, 0)), tb, fb);
        return true;
    }
    case ZYDIS_MNEMONIC_JMP: {
        uint64_t t = 0;
        if (op0.type == ZYDIS_OPERAND_TYPE_IMMEDIATE && ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, d.addr, &t))) {
            if (BasicBlock* tb = blockFor(t)) b.CreateBr(tb);
            else if (isFunctionEntry(t)) emitTailCall(nullptr, t);
            else emitTailCall(rt(t), std::nullopt);
            return true;
        }
        Value* target = read(d, 0, 64);
        auto jt = jumpTables.find(d.addr);
        if (jt != jumpTables.end()) {
            BasicBlock* fallback = BasicBlock::Create(mc.ctx, "", func);
            Value* off = b.CreateSub(target, base);
            auto* sw = b.CreateSwitch(off, fallback);
            std::set<uint64_t> seen;
            for (uint64_t t2 : jt->second->targets) {
                if (!seen.insert(t2).second) continue;
                if (BasicBlock* tb = blockFor(t2)) sw->addCase(cast<ConstantInt>(c64(t2 - mc.image.imageBase())), tb);
            }
            b.SetInsertPoint(fallback);
            emitTailCall(target, std::nullopt);
            return true;
        }
        emitTailCall(target, std::nullopt);
        return true;
    }
    case ZYDIS_MNEMONIC_CALL: {
        uint64_t t = 0;
        if (op0.type == ZYDIS_OPERAND_TYPE_IMMEDIATE && ZYAN_SUCCESS(ZydisCalcAbsoluteAddress(&in, &op0, d.addr, &t))) {
            emitCall(rt(t), isFunctionEntry(t) ? std::optional<uint64_t>(t) : std::nullopt, d.next());
        } else {
            emitCall(read(d, 0, 64), std::nullopt, d.next());
        }
        return false;
    }
    case ZYDIS_MNEMONIC_RET:
        emitReturn(in.operand_count_visible >= 1 ? op0.imm.value.u : 0);
        return true;
    case ZYDIS_MNEMONIC_INT3:
        emitTrap(d.addr, TrapInt3);
        return true;
    case ZYDIS_MNEMONIC_INT:
        emitTrap(d.addr, TrapInt);
        return true;
    case ZYDIS_MNEMONIC_UD2:
        emitTrap(d.addr, TrapUd2);
        return true;
    case ZYDIS_MNEMONIC_HLT:
        emitTrap(d.addr, TrapHlt);
        return true;
    default:
        break;
    }
    bool handled = false;
    liftSse(d, &handled);
    if (!handled) unimplemented(d);
    return false;
}

}

Lifter::Lifter(LLVMContext& ctx, const PeImage& image, const DiscoveryResult& discovery, LiftOptions opts)
    : ctx_(ctx), image_(image), discovery_(discovery), opts_(std::move(opts)) {
    for (const auto& r : image_.relocations())
        if (r.type == 10) relocated_.insert(r.rva);
    for (const auto& rf : image_.runtimeFunctions())
        if (!rf.chained) roots_.insert(image_.imageBase() + rf.begin);
}

Lifter::~Lifter() = default;

void Lifter::declareRuntime(Module& m) {
    auto* p = PointerType::getUnqual(ctx_);
    auto* v = Type::getVoidTy(ctx_);
    auto* i32 = Type::getInt32Ty(ctx_);
    auto* i64 = Type::getInt64Ty(ctx_);
    m.getOrInsertFunction("xrt_dispatch", FunctionType::get(v, {p, i64}, false));
    auto trap = m.getOrInsertFunction("xrt_trap", FunctionType::get(v, {p, i64, i32}, false));
    cast<llvm::Function>(trap.getCallee())->setDoesNotReturn();
    m.getOrInsertFunction("xrt_unimplemented", FunctionType::get(v, {p, i64, i32}, false));
    m.getOrInsertFunction("xrt_helper", FunctionType::get(v, {p, i32, i64}, false));
    m.getOrInsertFunction("xrt_string", FunctionType::get(i64, {p, i32, i32}, false));
    if (!m.getNamedGlobal(imageBaseName(opts_)))
        new GlobalVariable(m, i64, false, GlobalValue::ExternalLinkage, nullptr, imageBaseName(opts_));
}

bool Lifter::liftFunction(Module& m, const xlate::Function& f) {
    declareRuntime(m);
    ModuleContext mc{ctx_,
                     m,
                     image_,
                     discovery_,
                     opts_,
                     stats_,
                     relocated_,
                     roots_,
                     m.getNamedGlobal(imageBaseName(opts_)),
                     m.getFunction("xrt_dispatch"),
                     m.getFunction("xrt_trap"),
                     m.getFunction("xrt_unimplemented"),
                     m.getFunction("xrt_helper"),
                     m.getFunction("xrt_string")};
    FunctionLifter fl(mc, f);
    return fl.lift();
}

std::unique_ptr<Module> Lifter::liftModule(const std::string& name) {
    auto m = std::make_unique<Module>(name, ctx_);
    declareRuntime(*m);
    for (const auto& [addr, f] : discovery_.functions) liftFunction(*m, f);
    return m;
}

}
