#include "lift_impl.h"

#include <llvm/IR/Constants.h>

#include <cmath>

namespace xlate::detail {

using namespace llvm;

Value* FunctionLifter::xmmGet(int i) { return b.CreateLoad(i128, xmm[i]); }

void FunctionLifter::xmmSet(int i, Value* v) { b.CreateStore(toI128(v), xmm[i]); }

Value* FunctionLifter::toI128(Value* v) {
    Type* t = v->getType();
    if (t == i128) return v;
    if (t->isIntegerTy()) return b.CreateZExt(v, i128);
    if (t->getPrimitiveSizeInBits() == 128) return b.CreateBitCast(v, i128);
    Value* asInt = b.CreateBitCast(v, intTy(unsigned(t->getPrimitiveSizeInBits())));
    return b.CreateZExt(asInt, i128);
}

Value* FunctionLifter::asVec(Value* v, Type* elem, unsigned n) {
    return b.CreateBitCast(toI128(v), FixedVectorType::get(elem, n));
}

Value* FunctionLifter::readXmmOrMem(const Decoded& d, int i, unsigned bits) { return read(d, i, bits); }

namespace {

bool isXmm(const ZydisDecodedOperand& o) {
    return o.type == ZYDIS_OPERAND_TYPE_REGISTER && regInfo(o.reg.value).kind == RegInfo::Xmm;
}

}

bool FunctionLifter::liftSse(const Decoded& d, bool* handled) {
    *handled = true;
    const auto m = d.in.mnemonic;
    const auto& op0 = d.ops[0];
    const auto& op1 = d.ops[1];
    if (d.in.encoding != ZYDIS_INSTRUCTION_ENCODING_LEGACY) {
        *handled = false;
        return false;
    }
    auto V = [&](Type* e, unsigned n) { return FixedVectorType::get(e, n); };
    auto vec = [&](Value* v, Type* e, unsigned n) { return asVec(v, e, n); };
    auto dst128 = [&]() { return read(d, 0, 128); };
    auto src128 = [&]() { return read(d, 1, 128); };
    auto setDst = [&](Value* v) { write(d, 0, toI128(v)); };
    auto imm = [&](int i) { return uint64_t(d.ops[i].imm.value.u); };
    auto lane0 = [&](Value* v, Type* e, unsigned n) { return b.CreateExtractElement(vec(v, e, n), uint64_t(0)); };
    auto srcScalar = [&](Type* e) -> Value* {
        unsigned bits = unsigned(e->getPrimitiveSizeInBits());
        if (isXmm(op1)) return lane0(src128(), e, 128 / bits);
        return b.CreateBitCast(read(d, 1, bits), e);
    };
    auto mask128 = [&](unsigned lowBits) {
        return ConstantInt::get(mc.ctx, APInt::getLowBitsSet(128, lowBits));
    };

    auto scalarArith = [&](Type* e, auto fn) {
        unsigned n = 128 / unsigned(e->getPrimitiveSizeInBits());
        Value* dv = vec(dst128(), e, n);
        Value* a = b.CreateExtractElement(dv, uint64_t(0));
        Value* s = srcScalar(e);
        setDst(b.CreateInsertElement(dv, fn(a, s), uint64_t(0)));
    };
    auto packedArith = [&](Type* e, unsigned n, auto fn) {
        Value* a = vec(dst128(), e, n);
        Value* s = vec(src128(), e, n);
        setDst(fn(a, s));
    };
    auto fmin = [&](Value* a, Value* s) { return b.CreateSelect(b.CreateFCmpOLT(a, s), a, s); };
    auto fmax = [&](Value* a, Value* s) { return b.CreateSelect(b.CreateFCmpOGT(a, s), a, s); };
    auto sqrt = [&](Value*, Value* s) { return b.CreateUnaryIntrinsic(Intrinsic::sqrt, s); };
    auto rcp = [&](Value*, Value* s) { return b.CreateFDiv(ConstantFP::get(s->getType(), 1.0), s); };
    auto rsqrt = [&](Value*, Value* s) {
        return b.CreateFDiv(ConstantFP::get(s->getType(), 1.0), b.CreateUnaryIntrinsic(Intrinsic::sqrt, s));
    };

    auto toInt = [&](Value* f, unsigned bits, bool truncate) -> Value* {
        Type* ft = f->getType();
        if (!truncate) f = b.CreateUnaryIntrinsic(Intrinsic::rint, f);
        double lim = std::ldexp(1.0, int(bits) - 1);
        Value* inRange = b.CreateAnd(b.CreateFCmpOGE(f, ConstantFP::get(ft, -lim)), b.CreateFCmpOLT(f, ConstantFP::get(ft, lim)));
        Type* it = ft->isVectorTy() ? (Type*)V(intTy(bits), cast<FixedVectorType>(ft)->getNumElements()) : (Type*)intTy(bits);
        Value* r = b.CreateFreeze(b.CreateFPToSI(f, it));
        return b.CreateSelect(inRange, r, ConstantInt::get(it, APInt::getSignedMinValue(bits)));
    };

    auto cmpPred = [&](uint64_t p) {
        static const CmpInst::Predicate preds[8] = {CmpInst::FCMP_OEQ, CmpInst::FCMP_OLT, CmpInst::FCMP_OLE,
                                                    CmpInst::FCMP_UNO, CmpInst::FCMP_UNE, CmpInst::FCMP_UGE,
                                                    CmpInst::FCMP_UGT, CmpInst::FCMP_ORD};
        return preds[p & 7];
    };

    auto interleave = [&](Type* e, unsigned n, bool high) {
        Value* a = vec(dst128(), e, n);
        Value* s = vec(src128(), e, n);
        SmallVector<int, 16> mask;
        unsigned start = high ? n / 2 : 0;
        for (unsigned i = 0; i < n / 2; ++i) {
            mask.push_back(int(start + i));
            mask.push_back(int(n + start + i));
        }
        setDst(b.CreateShuffleVector(a, s, mask));
    };

    auto intShift = [&](Type* e, unsigned n, int kind) {
        unsigned w = unsigned(e->getPrimitiveSizeInBits());
        Value* a = vec(dst128(), e, n);
        Value* c = op1.type == ZYDIS_OPERAND_TYPE_IMMEDIATE ? (Value*)c64(imm(1)) : read(d, 1, 64);
        if (op1.type != ZYDIS_OPERAND_TYPE_IMMEDIATE && isXmm(op1)) c = b.CreateTrunc(src128(), i64);
        Value* big = b.CreateICmpUGE(c, c64(w));
        Value* cc = b.CreateSelect(big, c64(kind == 2 ? w - 1 : 0), c);
        Value* splat = b.CreateVectorSplat(n, fit(cc, w));
        Value* r = kind == 0 ? b.CreateShl(a, splat) : kind == 1 ? b.CreateLShr(a, splat) : b.CreateAShr(a, splat);
        if (kind != 2) r = b.CreateSelect(big, Constant::getNullValue(r->getType()), r);
        setDst(r);
    };

    auto intBinary = [&](Type* e, unsigned n, auto fn) {
        Value* a = vec(dst128(), e, n);
        Value* s = vec(src128(), e, n);
        setDst(fn(a, s));
    };

    auto pack = [&](Type* from, unsigned nFrom, Type* to, bool signedSat) {
        unsigned toBits = unsigned(to->getPrimitiveSizeInBits());
        Value* a = vec(dst128(), from, nFrom);
        Value* s = vec(src128(), from, nFrom);
        SmallVector<int, 16> mask;
        for (unsigned i = 0; i < nFrom * 2; ++i) mask.push_back(int(i));
        Value* all = b.CreateShuffleVector(a, s, mask);
        Type* vt = all->getType();
        APInt lo = signedSat ? APInt::getSignedMinValue(toBits).sext(unsigned(from->getPrimitiveSizeInBits()))
                             : APInt::getZero(unsigned(from->getPrimitiveSizeInBits()));
        APInt hi = signedSat ? APInt::getSignedMaxValue(toBits).sext(unsigned(from->getPrimitiveSizeInBits()))
                             : APInt::getMaxValue(toBits).zext(unsigned(from->getPrimitiveSizeInBits()));
        Value* clamped = b.CreateBinaryIntrinsic(Intrinsic::smax, all, ConstantInt::get(vt, lo));
        clamped = b.CreateBinaryIntrinsic(Intrinsic::smin, clamped, ConstantInt::get(vt, hi));
        setDst(b.CreateTrunc(clamped, V(to, nFrom * 2)));
    };

    auto movMask = [&](Type* e, unsigned n) {
        Value* v = vec(read(d, 1, 128), e, n);
        Value* neg = b.CreateICmpSLT(v, Constant::getNullValue(v->getType()));
        Value* bits = b.CreateBitCast(neg, intTy(n));
        write(d, 0, fit(b.CreateZExt(bits, i64), op0.size));
    };

    switch (m) {
    case ZYDIS_MNEMONIC_MOVAPS:
    case ZYDIS_MNEMONIC_MOVUPS:
    case ZYDIS_MNEMONIC_MOVAPD:
    case ZYDIS_MNEMONIC_MOVUPD:
    case ZYDIS_MNEMONIC_MOVDQA:
    case ZYDIS_MNEMONIC_MOVDQU:
    case ZYDIS_MNEMONIC_LDDQU:
    case ZYDIS_MNEMONIC_MOVNTPS:
    case ZYDIS_MNEMONIC_MOVNTPD:
    case ZYDIS_MNEMONIC_MOVNTDQ:
    case ZYDIS_MNEMONIC_MOVNTDQA:
        write(d, 0, read(d, 1, 128));
        return true;
    case ZYDIS_MNEMONIC_MOVNTI:
        write(d, 0, read(d, 1, op0.size));
        return true;
    case ZYDIS_MNEMONIC_MOVSS:
    case ZYDIS_MNEMONIC_MOVSD: {
        unsigned w = m == ZYDIS_MNEMONIC_MOVSS ? 32 : 64;
        if (isXmm(op0) && isXmm(op1)) {
            Value* dv = b.CreateAnd(dst128(), b.CreateNot(mask128(w)));
            setDst(b.CreateOr(dv, b.CreateAnd(src128(), mask128(w))));
        } else if (isXmm(op0)) {
            setDst(b.CreateZExt(read(d, 1, w), i128));
        } else {
            write(d, 0, read(d, 1, w));
        }
        return true;
    }
    case ZYDIS_MNEMONIC_MOVD:
    case ZYDIS_MNEMONIC_MOVQ:
        if (isXmm(op0)) {
            unsigned w = isXmm(op1) ? 64 : op1.size;
            setDst(b.CreateZExt(read(d, 1, w), i128));
        } else {
            write(d, 0, read(d, 1, op0.size));
        }
        return true;
    case ZYDIS_MNEMONIC_MOVLPS:
    case ZYDIS_MNEMONIC_MOVLPD:
        if (isXmm(op0)) setDst(b.CreateOr(b.CreateAnd(dst128(), b.CreateNot(mask128(64))), b.CreateZExt(read(d, 1, 64), i128)));
        else write(d, 0, read(d, 1, 64));
        return true;
    case ZYDIS_MNEMONIC_MOVHPS:
    case ZYDIS_MNEMONIC_MOVHPD:
        if (isXmm(op0)) {
            Value* hi = b.CreateShl(b.CreateZExt(read(d, 1, 64), i128), ConstantInt::get(i128, 64));
            setDst(b.CreateOr(b.CreateAnd(dst128(), mask128(64)), hi));
        } else {
            write(d, 0, b.CreateTrunc(b.CreateLShr(read(d, 1, 128), ConstantInt::get(i128, 64)), i64));
        }
        return true;
    case ZYDIS_MNEMONIC_MOVLHPS:
        setDst(b.CreateOr(b.CreateAnd(dst128(), mask128(64)), b.CreateShl(src128(), ConstantInt::get(i128, 64))));
        return true;
    case ZYDIS_MNEMONIC_MOVHLPS:
        setDst(b.CreateOr(b.CreateAnd(dst128(), b.CreateNot(mask128(64))), b.CreateLShr(src128(), ConstantInt::get(i128, 64))));
        return true;
    case ZYDIS_MNEMONIC_ADDSS: scalarArith(f32, [&](Value* a, Value* s) { return b.CreateFAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_SUBSS: scalarArith(f32, [&](Value* a, Value* s) { return b.CreateFSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_MULSS: scalarArith(f32, [&](Value* a, Value* s) { return b.CreateFMul(a, s); }); return true;
    case ZYDIS_MNEMONIC_DIVSS: scalarArith(f32, [&](Value* a, Value* s) { return b.CreateFDiv(a, s); }); return true;
    case ZYDIS_MNEMONIC_MINSS: scalarArith(f32, fmin); return true;
    case ZYDIS_MNEMONIC_MAXSS: scalarArith(f32, fmax); return true;
    case ZYDIS_MNEMONIC_SQRTSS: scalarArith(f32, sqrt); return true;
    case ZYDIS_MNEMONIC_RCPSS: scalarArith(f32, rcp); return true;
    case ZYDIS_MNEMONIC_RSQRTSS: scalarArith(f32, rsqrt); return true;
    case ZYDIS_MNEMONIC_ADDSD: scalarArith(f64, [&](Value* a, Value* s) { return b.CreateFAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_SUBSD: scalarArith(f64, [&](Value* a, Value* s) { return b.CreateFSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_MULSD: scalarArith(f64, [&](Value* a, Value* s) { return b.CreateFMul(a, s); }); return true;
    case ZYDIS_MNEMONIC_DIVSD: scalarArith(f64, [&](Value* a, Value* s) { return b.CreateFDiv(a, s); }); return true;
    case ZYDIS_MNEMONIC_MINSD: scalarArith(f64, fmin); return true;
    case ZYDIS_MNEMONIC_MAXSD: scalarArith(f64, fmax); return true;
    case ZYDIS_MNEMONIC_SQRTSD: scalarArith(f64, sqrt); return true;
    case ZYDIS_MNEMONIC_ADDPS: packedArith(f32, 4, [&](Value* a, Value* s) { return b.CreateFAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_SUBPS: packedArith(f32, 4, [&](Value* a, Value* s) { return b.CreateFSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_MULPS: packedArith(f32, 4, [&](Value* a, Value* s) { return b.CreateFMul(a, s); }); return true;
    case ZYDIS_MNEMONIC_DIVPS: packedArith(f32, 4, [&](Value* a, Value* s) { return b.CreateFDiv(a, s); }); return true;
    case ZYDIS_MNEMONIC_MINPS: packedArith(f32, 4, fmin); return true;
    case ZYDIS_MNEMONIC_MAXPS: packedArith(f32, 4, fmax); return true;
    case ZYDIS_MNEMONIC_SQRTPS: packedArith(f32, 4, sqrt); return true;
    case ZYDIS_MNEMONIC_RCPPS: packedArith(f32, 4, rcp); return true;
    case ZYDIS_MNEMONIC_RSQRTPS: packedArith(f32, 4, rsqrt); return true;
    case ZYDIS_MNEMONIC_ADDPD: packedArith(f64, 2, [&](Value* a, Value* s) { return b.CreateFAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_SUBPD: packedArith(f64, 2, [&](Value* a, Value* s) { return b.CreateFSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_MULPD: packedArith(f64, 2, [&](Value* a, Value* s) { return b.CreateFMul(a, s); }); return true;
    case ZYDIS_MNEMONIC_DIVPD: packedArith(f64, 2, [&](Value* a, Value* s) { return b.CreateFDiv(a, s); }); return true;
    case ZYDIS_MNEMONIC_MINPD: packedArith(f64, 2, fmin); return true;
    case ZYDIS_MNEMONIC_MAXPD: packedArith(f64, 2, fmax); return true;
    case ZYDIS_MNEMONIC_SQRTPD: packedArith(f64, 2, sqrt); return true;
    case ZYDIS_MNEMONIC_ANDPS:
    case ZYDIS_MNEMONIC_ANDPD:
    case ZYDIS_MNEMONIC_PAND:
        setDst(b.CreateAnd(dst128(), src128()));
        return true;
    case ZYDIS_MNEMONIC_ANDNPS:
    case ZYDIS_MNEMONIC_ANDNPD:
    case ZYDIS_MNEMONIC_PANDN:
        setDst(b.CreateAnd(b.CreateNot(dst128()), src128()));
        return true;
    case ZYDIS_MNEMONIC_ORPS:
    case ZYDIS_MNEMONIC_ORPD:
    case ZYDIS_MNEMONIC_POR:
        setDst(b.CreateOr(dst128(), src128()));
        return true;
    case ZYDIS_MNEMONIC_XORPS:
    case ZYDIS_MNEMONIC_XORPD:
    case ZYDIS_MNEMONIC_PXOR:
        setDst(b.CreateXor(dst128(), src128()));
        return true;
    case ZYDIS_MNEMONIC_COMISS:
    case ZYDIS_MNEMONIC_UCOMISS:
    case ZYDIS_MNEMONIC_COMISD:
    case ZYDIS_MNEMONIC_UCOMISD: {
        Type* e = (m == ZYDIS_MNEMONIC_COMISS || m == ZYDIS_MNEMONIC_UCOMISS) ? f32 : f64;
        unsigned n = e == f32 ? 4 : 2;
        Value* a = lane0(dst128(), e, n);
        Value* s = srcScalar(e);
        setFlag(fZF, b.CreateFCmpUEQ(a, s));
        setFlag(fPF, b.CreateFCmpUNO(a, s));
        setFlag(fCF, b.CreateFCmpULT(a, s));
        setFlag(fOF, b.getFalse());
        setFlag(fSF, b.getFalse());
        return true;
    }
    case ZYDIS_MNEMONIC_CMPSS:
    case ZYDIS_MNEMONIC_CMPSD: {
        Type* e = m == ZYDIS_MNEMONIC_CMPSS ? f32 : f64;
        unsigned bits = unsigned(e->getPrimitiveSizeInBits());
        scalarArith(e, [&](Value* a, Value* s) {
            Value* c = b.CreateFCmp(cmpPred(imm(2)), a, s);
            return b.CreateBitCast(b.CreateSExt(c, intTy(bits)), e);
        });
        return true;
    }
    case ZYDIS_MNEMONIC_CMPPS:
    case ZYDIS_MNEMONIC_CMPPD: {
        Type* e = m == ZYDIS_MNEMONIC_CMPPS ? f32 : f64;
        unsigned n = e == f32 ? 4 : 2;
        Value* a = vec(dst128(), e, n);
        Value* s = vec(src128(), e, n);
        Value* c = b.CreateFCmp(cmpPred(imm(2)), a, s);
        setDst(b.CreateSExt(c, V(intTy(128 / n), n)));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTSI2SS:
    case ZYDIS_MNEMONIC_CVTSI2SD: {
        Type* e = m == ZYDIS_MNEMONIC_CVTSI2SS ? f32 : f64;
        unsigned n = e == f32 ? 4 : 2;
        Value* v = b.CreateSIToFP(read(d, 1, op1.size), e);
        setDst(b.CreateInsertElement(vec(dst128(), e, n), v, uint64_t(0)));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTTSS2SI:
    case ZYDIS_MNEMONIC_CVTSS2SI:
    case ZYDIS_MNEMONIC_CVTTSD2SI:
    case ZYDIS_MNEMONIC_CVTSD2SI: {
        Type* e = (m == ZYDIS_MNEMONIC_CVTTSS2SI || m == ZYDIS_MNEMONIC_CVTSS2SI) ? f32 : f64;
        bool trunc = m == ZYDIS_MNEMONIC_CVTTSS2SI || m == ZYDIS_MNEMONIC_CVTTSD2SI;
        write(d, 0, toInt(srcScalar(e), op0.size, trunc));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTSS2SD: {
        Value* v = b.CreateFPExt(srcScalar(f32), f64);
        setDst(b.CreateInsertElement(vec(dst128(), f64, 2), v, uint64_t(0)));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTSD2SS: {
        Value* v = b.CreateFPTrunc(srcScalar(f64), f32);
        setDst(b.CreateInsertElement(vec(dst128(), f32, 4), v, uint64_t(0)));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTDQ2PS:
        setDst(b.CreateSIToFP(vec(src128(), i32, 4), V(f32, 4)));
        return true;
    case ZYDIS_MNEMONIC_CVTTPS2DQ:
    case ZYDIS_MNEMONIC_CVTPS2DQ:
        setDst(toInt(vec(src128(), f32, 4), 32, m == ZYDIS_MNEMONIC_CVTTPS2DQ));
        return true;
    case ZYDIS_MNEMONIC_CVTPS2PD: {
        Value* lo = isXmm(op1) ? b.CreateTrunc(src128(), i64) : read(d, 1, 64);
        setDst(b.CreateFPExt(b.CreateBitCast(lo, V(f32, 2)), V(f64, 2)));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTDQ2PD: {
        Value* lo = isXmm(op1) ? b.CreateTrunc(src128(), i64) : read(d, 1, 64);
        setDst(b.CreateSIToFP(b.CreateBitCast(lo, V(i32, 2)), V(f64, 2)));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTPD2PS: {
        Value* r = b.CreateFPTrunc(vec(src128(), f64, 2), V(f32, 2));
        setDst(b.CreateZExt(b.CreateBitCast(r, i64), i128));
        return true;
    }
    case ZYDIS_MNEMONIC_CVTTPD2DQ:
    case ZYDIS_MNEMONIC_CVTPD2DQ: {
        Value* r = toInt(vec(src128(), f64, 2), 32, m == ZYDIS_MNEMONIC_CVTTPD2DQ);
        setDst(b.CreateZExt(b.CreateBitCast(r, i64), i128));
        return true;
    }
    case ZYDIS_MNEMONIC_ROUNDSS:
    case ZYDIS_MNEMONIC_ROUNDSD:
    case ZYDIS_MNEMONIC_ROUNDPS:
    case ZYDIS_MNEMONIC_ROUNDPD: {
        uint64_t mode = imm(2);
        Intrinsic::ID id = Intrinsic::rint;
        if (!(mode & 4)) {
            switch (mode & 3) {
            case 0: id = Intrinsic::roundeven; break;
            case 1: id = Intrinsic::floor; break;
            case 2: id = Intrinsic::ceil; break;
            default: id = Intrinsic::trunc; break;
            }
        }
        if (m == ZYDIS_MNEMONIC_ROUNDSS || m == ZYDIS_MNEMONIC_ROUNDSD) {
            Type* e = m == ZYDIS_MNEMONIC_ROUNDSS ? f32 : f64;
            scalarArith(e, [&](Value*, Value* s) { return b.CreateUnaryIntrinsic(id, s); });
        } else {
            Type* e = m == ZYDIS_MNEMONIC_ROUNDPS ? f32 : f64;
            unsigned n = e == f32 ? 4 : 2;
            setDst(b.CreateUnaryIntrinsic(id, vec(src128(), e, n)));
        }
        return true;
    }
    case ZYDIS_MNEMONIC_SHUFPS: {
        uint64_t s = imm(2);
        Value* a = vec(dst128(), f32, 4);
        Value* c = vec(src128(), f32, 4);
        int mask[4] = {int(s & 3), int((s >> 2) & 3), int(4 + ((s >> 4) & 3)), int(4 + ((s >> 6) & 3))};
        setDst(b.CreateShuffleVector(a, c, mask));
        return true;
    }
    case ZYDIS_MNEMONIC_SHUFPD: {
        uint64_t s = imm(2);
        Value* a = vec(dst128(), f64, 2);
        Value* c = vec(src128(), f64, 2);
        int mask[2] = {int(s & 1), int(2 + ((s >> 1) & 1))};
        setDst(b.CreateShuffleVector(a, c, mask));
        return true;
    }
    case ZYDIS_MNEMONIC_PSHUFD: {
        uint64_t s = imm(2);
        Value* a = vec(src128(), i32, 4);
        int mask[4] = {int(s & 3), int((s >> 2) & 3), int((s >> 4) & 3), int((s >> 6) & 3)};
        setDst(b.CreateShuffleVector(a, mask));
        return true;
    }
    case ZYDIS_MNEMONIC_PSHUFLW:
    case ZYDIS_MNEMONIC_PSHUFHW: {
        uint64_t s = imm(2);
        Value* a = vec(src128(), i16, 8);
        int mask[8];
        bool lo = m == ZYDIS_MNEMONIC_PSHUFLW;
        for (int i = 0; i < 8; ++i) mask[i] = i;
        for (int i = 0; i < 4; ++i) mask[(lo ? 0 : 4) + i] = (lo ? 0 : 4) + int((s >> (2 * i)) & 3);
        setDst(b.CreateShuffleVector(a, mask));
        return true;
    }
    case ZYDIS_MNEMONIC_UNPCKLPS: interleave(f32, 4, false); return true;
    case ZYDIS_MNEMONIC_UNPCKHPS: interleave(f32, 4, true); return true;
    case ZYDIS_MNEMONIC_UNPCKLPD: interleave(f64, 2, false); return true;
    case ZYDIS_MNEMONIC_UNPCKHPD: interleave(f64, 2, true); return true;
    case ZYDIS_MNEMONIC_PUNPCKLBW: interleave(i8, 16, false); return true;
    case ZYDIS_MNEMONIC_PUNPCKHBW: interleave(i8, 16, true); return true;
    case ZYDIS_MNEMONIC_PUNPCKLWD: interleave(i16, 8, false); return true;
    case ZYDIS_MNEMONIC_PUNPCKHWD: interleave(i16, 8, true); return true;
    case ZYDIS_MNEMONIC_PUNPCKLDQ: interleave(i32, 4, false); return true;
    case ZYDIS_MNEMONIC_PUNPCKHDQ: interleave(i32, 4, true); return true;
    case ZYDIS_MNEMONIC_PUNPCKLQDQ: interleave(i64, 2, false); return true;
    case ZYDIS_MNEMONIC_PUNPCKHQDQ: interleave(i64, 2, true); return true;
    case ZYDIS_MNEMONIC_PADDB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_PADDW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_PADDD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_PADDQ: intBinary(i64, 2, [&](Value* a, Value* s) { return b.CreateAdd(a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBQ: intBinary(i64, 2, [&](Value* a, Value* s) { return b.CreateSub(a, s); }); return true;
    case ZYDIS_MNEMONIC_PMULLW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateMul(a, s); }); return true;
    case ZYDIS_MNEMONIC_PMULLD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateMul(a, s); }); return true;
    case ZYDIS_MNEMONIC_PMULHW:
    case ZYDIS_MNEMONIC_PMULHUW:
        intBinary(i16, 8, [&](Value* a, Value* s) {
            bool sg = m == ZYDIS_MNEMONIC_PMULHW;
            Type* wide = V(i32, 8);
            Value* p = b.CreateMul(sg ? b.CreateSExt(a, wide) : b.CreateZExt(a, wide), sg ? b.CreateSExt(s, wide) : b.CreateZExt(s, wide));
            return b.CreateTrunc(b.CreateLShr(p, b.CreateVectorSplat(8, b.getInt32(16))), V(i16, 8));
        });
        return true;
    case ZYDIS_MNEMONIC_PMULUDQ:
        intBinary(i64, 2, [&](Value* a, Value* s) {
            Value* lo = ConstantInt::get(V(i64, 2), 0xffffffffull);
            return b.CreateMul(b.CreateAnd(a, lo), b.CreateAnd(s, lo));
        });
        return true;
    case ZYDIS_MNEMONIC_PMADDWD:
        intBinary(i16, 8, [&](Value* a, Value* s) {
            Value* p = b.CreateMul(b.CreateSExt(a, V(i32, 8)), b.CreateSExt(s, V(i32, 8)));
            Value* ev = b.CreateShuffleVector(p, ArrayRef<int>{0, 2, 4, 6});
            Value* od = b.CreateShuffleVector(p, ArrayRef<int>{1, 3, 5, 7});
            return b.CreateAdd(ev, od);
        });
        return true;
    case ZYDIS_MNEMONIC_PADDUSB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::uadd_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PADDUSW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::uadd_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBUSB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::usub_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBUSW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::usub_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PADDSB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::sadd_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PADDSW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::sadd_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBSB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::ssub_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PSUBSW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::ssub_sat, a, s); }); return true;
    case ZYDIS_MNEMONIC_PAVGB:
    case ZYDIS_MNEMONIC_PAVGW: {
        Type* e = m == ZYDIS_MNEMONIC_PAVGB ? i8 : i16;
        unsigned n = e == i8 ? 16 : 8;
        intBinary(e, n, [&](Value* a, Value* s) {
            Type* wide = V(i32, n);
            Value* sum = b.CreateAdd(b.CreateAdd(b.CreateZExt(a, wide), b.CreateZExt(s, wide)), ConstantInt::get(wide, 1));
            return b.CreateTrunc(b.CreateLShr(sum, ConstantInt::get(wide, 1)), V(e, n));
        });
        return true;
    }
    case ZYDIS_MNEMONIC_PMINUB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::umin, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMAXUB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::umax, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMINSW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::smin, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMAXSW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::smax, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMINSD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::smin, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMAXSD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::smax, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMINUD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::umin, a, s); }); return true;
    case ZYDIS_MNEMONIC_PMAXUD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateBinaryIntrinsic(Intrinsic::umax, a, s); }); return true;
    case ZYDIS_MNEMONIC_PCMPEQB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpEQ(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PCMPEQW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpEQ(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PCMPEQD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpEQ(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PCMPEQQ: intBinary(i64, 2, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpEQ(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PCMPGTB: intBinary(i8, 16, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpSGT(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PCMPGTW: intBinary(i16, 8, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpSGT(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PCMPGTD: intBinary(i32, 4, [&](Value* a, Value* s) { return b.CreateSExt(b.CreateICmpSGT(a, s), a->getType()); }); return true;
    case ZYDIS_MNEMONIC_PSLLW: intShift(i16, 8, 0); return true;
    case ZYDIS_MNEMONIC_PSLLD: intShift(i32, 4, 0); return true;
    case ZYDIS_MNEMONIC_PSLLQ: intShift(i64, 2, 0); return true;
    case ZYDIS_MNEMONIC_PSRLW: intShift(i16, 8, 1); return true;
    case ZYDIS_MNEMONIC_PSRLD: intShift(i32, 4, 1); return true;
    case ZYDIS_MNEMONIC_PSRLQ: intShift(i64, 2, 1); return true;
    case ZYDIS_MNEMONIC_PSRAW: intShift(i16, 8, 2); return true;
    case ZYDIS_MNEMONIC_PSRAD: intShift(i32, 4, 2); return true;
    case ZYDIS_MNEMONIC_PSLLDQ:
    case ZYDIS_MNEMONIC_PSRLDQ: {
        uint64_t n = imm(1);
        Value* a = dst128();
        Value* r = n >= 16 ? (Value*)ConstantInt::get(i128, 0)
                           : (m == ZYDIS_MNEMONIC_PSLLDQ ? b.CreateShl(a, ConstantInt::get(i128, n * 8))
                                                          : b.CreateLShr(a, ConstantInt::get(i128, n * 8)));
        setDst(r);
        return true;
    }
    case ZYDIS_MNEMONIC_PACKSSDW: pack(i32, 4, i16, true); return true;
    case ZYDIS_MNEMONIC_PACKSSWB: pack(i16, 8, i8, true); return true;
    case ZYDIS_MNEMONIC_PACKUSWB: pack(i16, 8, i8, false); return true;
    case ZYDIS_MNEMONIC_PACKUSDW: pack(i32, 4, i16, false); return true;
    case ZYDIS_MNEMONIC_MOVMSKPS: movMask(i32, 4); return true;
    case ZYDIS_MNEMONIC_MOVMSKPD: movMask(i64, 2); return true;
    case ZYDIS_MNEMONIC_PMOVMSKB: movMask(i8, 16); return true;
    case ZYDIS_MNEMONIC_PINSRW:
    case ZYDIS_MNEMONIC_PINSRB:
    case ZYDIS_MNEMONIC_PINSRD:
    case ZYDIS_MNEMONIC_PINSRQ: {
        Type* e = m == ZYDIS_MNEMONIC_PINSRW ? i16 : m == ZYDIS_MNEMONIC_PINSRB ? i8 : m == ZYDIS_MNEMONIC_PINSRD ? i32 : i64;
        unsigned bits = unsigned(e->getPrimitiveSizeInBits());
        unsigned n = 128 / bits;
        Value* v = fit(read(d, 1, op1.type == ZYDIS_OPERAND_TYPE_MEMORY ? bits : op1.size), bits);
        setDst(b.CreateInsertElement(vec(dst128(), e, n), v, imm(2) & (n - 1)));
        return true;
    }
    case ZYDIS_MNEMONIC_PEXTRW:
    case ZYDIS_MNEMONIC_PEXTRB:
    case ZYDIS_MNEMONIC_PEXTRD:
    case ZYDIS_MNEMONIC_PEXTRQ:
    case ZYDIS_MNEMONIC_EXTRACTPS: {
        Type* e = m == ZYDIS_MNEMONIC_PEXTRW ? i16 : m == ZYDIS_MNEMONIC_PEXTRB ? i8 : m == ZYDIS_MNEMONIC_PEXTRQ ? i64 : i32;
        unsigned bits = unsigned(e->getPrimitiveSizeInBits());
        unsigned n = 128 / bits;
        Value* v = b.CreateExtractElement(vec(src128(), e, n), imm(2) & (n - 1));
        write(d, 0, op0.type == ZYDIS_OPERAND_TYPE_MEMORY ? v : fit(v, op0.size));
        return true;
    }
    case ZYDIS_MNEMONIC_INSERTPS: {
        uint64_t s = imm(2);
        Value* a = vec(dst128(), f32, 4);
        Value* v = isXmm(op1) ? b.CreateExtractElement(vec(src128(), f32, 4), (s >> 6) & 3)
                              : b.CreateBitCast(read(d, 1, 32), f32);
        a = b.CreateInsertElement(a, v, (s >> 4) & 3);
        for (unsigned i = 0; i < 4; ++i)
            if (s & (1u << i)) a = b.CreateInsertElement(a, ConstantFP::get(f32, 0.0), uint64_t(i));
        setDst(a);
        return true;
    }
    case ZYDIS_MNEMONIC_BLENDPS:
    case ZYDIS_MNEMONIC_BLENDPD:
    case ZYDIS_MNEMONIC_PBLENDW: {
        Type* e = m == ZYDIS_MNEMONIC_BLENDPS ? f32 : m == ZYDIS_MNEMONIC_BLENDPD ? f64 : i16;
        unsigned n = 128 / unsigned(e->getPrimitiveSizeInBits());
        uint64_t s = imm(2);
        SmallVector<int, 8> mask;
        for (unsigned i = 0; i < n; ++i) mask.push_back((s >> i) & 1 ? int(n + i) : int(i));
        setDst(b.CreateShuffleVector(vec(dst128(), e, n), vec(src128(), e, n), mask));
        return true;
    }
    case ZYDIS_MNEMONIC_BLENDVPS:
    case ZYDIS_MNEMONIC_BLENDVPD:
    case ZYDIS_MNEMONIC_PBLENDVB: {
        Type* e = m == ZYDIS_MNEMONIC_BLENDVPS ? i32 : m == ZYDIS_MNEMONIC_BLENDVPD ? i64 : i8;
        unsigned n = 128 / unsigned(e->getPrimitiveSizeInBits());
        Value* sel = b.CreateICmpSLT(vec(xmmGet(0), e, n), Constant::getNullValue(V(e, n)));
        setDst(b.CreateSelect(sel, vec(src128(), e, n), vec(dst128(), e, n)));
        return true;
    }
    case ZYDIS_MNEMONIC_PMOVZXBW:
    case ZYDIS_MNEMONIC_PMOVZXWD:
    case ZYDIS_MNEMONIC_PMOVZXDQ:
    case ZYDIS_MNEMONIC_PMOVSXBW:
    case ZYDIS_MNEMONIC_PMOVSXWD:
    case ZYDIS_MNEMONIC_PMOVSXDQ:
    case ZYDIS_MNEMONIC_PMOVZXBD:
    case ZYDIS_MNEMONIC_PMOVSXBD: {
        bool sg = m == ZYDIS_MNEMONIC_PMOVSXBW || m == ZYDIS_MNEMONIC_PMOVSXWD || m == ZYDIS_MNEMONIC_PMOVSXDQ ||
                  m == ZYDIS_MNEMONIC_PMOVSXBD;
        Type *from, *to;
        if (m == ZYDIS_MNEMONIC_PMOVZXBW || m == ZYDIS_MNEMONIC_PMOVSXBW) { from = i8; to = i16; }
        else if (m == ZYDIS_MNEMONIC_PMOVZXWD || m == ZYDIS_MNEMONIC_PMOVSXWD) { from = i16; to = i32; }
        else if (m == ZYDIS_MNEMONIC_PMOVZXBD || m == ZYDIS_MNEMONIC_PMOVSXBD) { from = i8; to = i32; }
        else { from = i32; to = i64; }
        unsigned n = 128 / unsigned(to->getPrimitiveSizeInBits());
        unsigned inBits = n * unsigned(from->getPrimitiveSizeInBits());
        Value* src = isXmm(op1) ? b.CreateTrunc(src128(), intTy(inBits)) : read(d, 1, inBits);
        Value* v = b.CreateBitCast(src, V(from, n));
        setDst(sg ? b.CreateSExt(v, V(to, n)) : b.CreateZExt(v, V(to, n)));
        return true;
    }
    case ZYDIS_MNEMONIC_PSHUFB: {
        Value* a = vec(dst128(), i8, 16);
        Value* s = vec(src128(), i8, 16);
        Value* r = Constant::getNullValue(V(i8, 16));
        for (unsigned i = 0; i < 16; ++i) {
            Value* c = b.CreateExtractElement(s, uint64_t(i));
            Value* idx = b.CreateAnd(c, cst(8, 15));
            Value* v = b.CreateExtractElement(a, idx);
            v = b.CreateSelect(b.CreateICmpSLT(c, cst(8, 0)), cst(8, 0), v);
            r = b.CreateInsertElement(r, v, uint64_t(i));
        }
        setDst(r);
        return true;
    }
    case ZYDIS_MNEMONIC_HADDPS:
    case ZYDIS_MNEMONIC_HSUBPS: {
        Value* a = vec(dst128(), f32, 4);
        Value* s = vec(src128(), f32, 4);
        Value* ev = b.CreateShuffleVector(a, s, ArrayRef<int>{0, 2, 4, 6});
        Value* od = b.CreateShuffleVector(a, s, ArrayRef<int>{1, 3, 5, 7});
        setDst(m == ZYDIS_MNEMONIC_HADDPS ? b.CreateFAdd(ev, od) : b.CreateFSub(ev, od));
        return true;
    }
    case ZYDIS_MNEMONIC_PTEST: {
        Value* a = dst128();
        Value* s = src128();
        Value* zero = ConstantInt::get(i128, 0);
        setFlag(fZF, b.CreateICmpEQ(b.CreateAnd(a, s), zero));
        setFlag(fCF, b.CreateICmpEQ(b.CreateAnd(b.CreateNot(a), s), zero));
        for (auto* f : {fOF, fSF, fPF}) setFlag(f, b.getFalse());
        return true;
    }
    default:
        break;
    }
    *handled = false;
    return false;
}

}
