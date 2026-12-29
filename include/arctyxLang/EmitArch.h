#pragma once

#include <ehs/Types.h>

class Architecture;
class Section;

/// Selects x64 vs aarch64 machine-code emission for the current compile unit.
void SetEmitArchitecture(const Architecture *arch);

bool EmitIsAArch64();

/// Instruction sizes used when computing relative branches/calls.
ehs::UInt_64 EmitCallSize();
ehs::UInt_64 EmitJmpSize();
ehs::UInt_64 EmitCondBrSize();

/// Relocation payload offset for a call at `callAt` (x64: +1 after E8; a64: insn start).
ehs::UInt_64 EmitCallRelocOffset(ehs::UInt_64 callAt);

void PatchCallRel(Section *sect, ehs::UInt_64 callAt, ehs::UInt_64 targetAddr);
void PatchJmpRel(Section *sect, ehs::UInt_64 jmpAt, ehs::UInt_64 targetAddr);
void PatchCondBrRel(Section *sect, ehs::UInt_64 brAt, ehs::UInt_64 targetAddr);
void PatchFrameSub(Section *sect, ehs::UInt_64 subAt, ehs::UInt_32 frameBytes);

/// AArch64 emitters mirroring the x64 Emit* helpers in ArctyxCompiler.cpp.
void A64_EmitInsn(Section *sect, ehs::UInt_32 insn); // public for a few ABS/store sequences
void A64_EmitMovXImm64(Section *sect, ehs::UInt_8 xd, ehs::UInt_64 imm);
void A64_EmitPrologue(Section *sect);
void A64_EmitEpilogue(Section *sect);
void A64_EmitSubSpImm32(Section *sect, ehs::UInt_32 imm);
void A64_EmitAddSpImm32(Section *sect, ehs::UInt_32 imm);
void A64_EmitMovX0Imm64(Section *sect, ehs::UInt_64 imm);
void A64_EmitMovW0Imm32(Section *sect, ehs::UInt_32 imm);
void A64_EmitMovX0X0(Section *sect); // nop-ish: identity
void A64_EmitMovXnXm(Section *sect, ehs::UInt_8 xd, ehs::UInt_8 xm);
void A64_EmitXorX0(Section *sect);
void A64_EmitSyscall(Section *sect);
void A64_EmitDarwinSyscall(Section *sect);
void A64_EmitCallRel26(Section *sect, ehs::SInt_32 relInstr);
void A64_EmitBRel26(Section *sect, ehs::SInt_32 relInstr);
void A64_EmitBCond(Section *sect, ehs::UInt_8 cond, ehs::SInt_32 relInstr);
void A64_EmitLoadLocalZx(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size);
void A64_EmitStoreLocalFromX0(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size);
void A64_EmitStoreLocalImm(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size, ehs::UInt_64 value);
void A64_EmitLeaLocal(Section *sect, ehs::UInt_8 xd, ehs::UInt_32 offset);
void A64_EmitCmpX0Local(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size);
void A64_EmitIncLocal(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size);
void A64_EmitAddW0Imm32(Section *sect, ehs::UInt_32 imm);
void A64_EmitAddW0W1(Section *sect);
void A64_EmitTestX0(Section *sect);
void A64_EmitSetccW0(Section *sect, ehs::UInt_8 x86SetOpcode);
void A64_EmitCmpX0Imm64(Section *sect, ehs::UInt_64 value);
void A64_EmitMovX0ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex);
void A64_EmitMovImm64ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_64 imm);
void A64_EmitMovW0ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex);
void A64_EmitLeaArgLocal(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset);
void A64_EmitLoadArgLocal64(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset);
void A64_EmitStoreArgToLocal(Section *sect, bool sysv, ehs::UInt_8 argReg, ehs::UInt_32 offset, ehs::UInt_32 size);
void A64_EmitMovX0ToSyscallArg(Section *sect, ehs::UInt_8 argIndex);
void A64_EmitLoadGlobalAddrToX0(Section *sect);
void A64_EmitLoadDerefX0(Section *sect, ehs::UInt_8 size);
void A64_EmitStoreViaX0(Section *sect, ehs::UInt_8 size);
void A64_EmitLoadTypeIdFromX0(Section *sect);
void A64_EmitStoreTypeIdAtX0(Section *sect, ehs::UInt_64 typeId);
void A64_EmitStoreByteViaX0(Section *sect, ehs::UInt_8 disp, ehs::UInt_8 srcReg);
void A64_EmitLoadByteViaX0(Section *sect, ehs::UInt_8 disp, ehs::UInt_8 dstReg);

/// AArch64 floating-point helpers. Values travel in x0/w0 as IEEE bits (internal ABI).
void A64_EmitBitsToFp(Section *sect, ehs::UInt_8 width, ehs::UInt_8 fpReg);
void A64_EmitFpToBits(Section *sect, ehs::UInt_8 width, ehs::UInt_8 fpReg);
void A64_EmitFloatArith(Section *sect, ehs::UInt_8 width, const char *op);
void A64_EmitFloatCmp(Section *sect, ehs::UInt_8 width);
void A64_EmitCsetW0(Section *sect, ehs::UInt_8 cond);
void A64_EmitIntToFloat(Section *sect, ehs::UInt_8 width, bool uns, bool int64);
void A64_EmitFloatToInt(Section *sect, ehs::UInt_8 width, bool uns, bool int64);
void A64_EmitFloatCvt(Section *sect, ehs::UInt_8 fromW, ehs::UInt_8 toW);
void A64_EmitIntBinOp(Section *sect, bool wide, const char *op, bool isSigned = false);
void A64_EmitNegX0(Section *sect, bool wide);
void A64_EmitAndX0ImmSignClear(Section *sect, ehs::UInt_8 floatW);
