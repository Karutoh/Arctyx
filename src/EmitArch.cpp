#include "arctyxLang/EmitArch.h"

#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/Section.h"

static bool g_a64 = false;

void SetEmitArchitecture(const Architecture *arch)
{
	g_a64 = arch && arch->IsAArch64();
}

bool EmitIsAArch64()
{
	return g_a64;
}

ehs::UInt_64 EmitCallSize() { return g_a64 ? 4ull : 5ull; }
ehs::UInt_64 EmitJmpSize() { return g_a64 ? 4ull : 5ull; }
ehs::UInt_64 EmitCondBrSize() { return g_a64 ? 4ull : 6ull; }

ehs::UInt_64 EmitCallRelocOffset(ehs::UInt_64 callAt)
{
	return g_a64 ? callAt : callAt + 1;
}

static void PatchU32Raw(Section *sect, ehs::UInt_64 at, ehs::UInt_32 value)
{
	(*sect)[at] = (ehs::Byte)(value & 0xFF);
	(*sect)[at + 1] = (ehs::Byte)((value >> 8) & 0xFF);
	(*sect)[at + 2] = (ehs::Byte)((value >> 16) & 0xFF);
	(*sect)[at + 3] = (ehs::Byte)((value >> 24) & 0xFF);
}

void A64_EmitInsn(Section *sect, ehs::UInt_32 insn)
{
	sect->Push((ehs::Byte *)&insn, sizeof(insn));
}

static ehs::UInt_32 Movz(ehs::UInt_8 xd, ehs::UInt_16 imm, ehs::UInt_8 hw)
{
	return 0xD2800000u | ((ehs::UInt_32)hw << 21) | ((ehs::UInt_32)imm << 5) | xd;
}

static ehs::UInt_32 Movk(ehs::UInt_8 xd, ehs::UInt_16 imm, ehs::UInt_8 hw)
{
	return 0xF2800000u | ((ehs::UInt_32)hw << 21) | ((ehs::UInt_32)imm << 5) | xd;
}

void A64_EmitMovXImm64(Section *sect, ehs::UInt_8 xd, ehs::UInt_64 imm)
{
	A64_EmitInsn(sect, Movz(xd, (ehs::UInt_16)(imm & 0xFFFF), 0));
	A64_EmitInsn(sect, Movk(xd, (ehs::UInt_16)((imm >> 16) & 0xFFFF), 1));
	A64_EmitInsn(sect, Movk(xd, (ehs::UInt_16)((imm >> 32) & 0xFFFF), 2));
	A64_EmitInsn(sect, Movk(xd, (ehs::UInt_16)((imm >> 48) & 0xFFFF), 3));
}

static void PatchMovXImm64(Section *sect, ehs::UInt_64 at, ehs::UInt_8 xd, ehs::UInt_64 imm)
{
	PatchU32Raw(sect, at + 0, Movz(xd, (ehs::UInt_16)(imm & 0xFFFF), 0));
	PatchU32Raw(sect, at + 4, Movk(xd, (ehs::UInt_16)((imm >> 16) & 0xFFFF), 1));
	PatchU32Raw(sect, at + 8, Movk(xd, (ehs::UInt_16)((imm >> 32) & 0xFFFF), 2));
	PatchU32Raw(sect, at + 12, Movk(xd, (ehs::UInt_16)((imm >> 48) & 0xFFFF), 3));
}

void PatchCallRel(Section *sect, ehs::UInt_64 callAt, ehs::UInt_64 targetAddr)
{
	if (g_a64)
	{
		ehs::SInt_64 delta = ((ehs::SInt_64)targetAddr - (ehs::SInt_64)callAt) / 4;
		ehs::UInt_32 insn = 0x94000000u | ((ehs::UInt_32)delta & 0x03FFFFFFu);
		PatchU32Raw(sect, callAt, insn);
		return;
	}
	ehs::SInt_32 rel = (ehs::SInt_32)targetAddr - (ehs::SInt_32)(callAt + 5);
	PatchU32Raw(sect, callAt + 1, (ehs::UInt_32)rel);
}

void PatchJmpRel(Section *sect, ehs::UInt_64 jmpAt, ehs::UInt_64 targetAddr)
{
	if (g_a64)
	{
		ehs::SInt_64 delta = ((ehs::SInt_64)targetAddr - (ehs::SInt_64)jmpAt) / 4;
		ehs::UInt_32 insn = 0x14000000u | ((ehs::UInt_32)delta & 0x03FFFFFFu);
		PatchU32Raw(sect, jmpAt, insn);
		return;
	}
	ehs::SInt_32 rel = (ehs::SInt_32)targetAddr - (ehs::SInt_32)(jmpAt + 5);
	PatchU32Raw(sect, jmpAt + 1, (ehs::UInt_32)rel);
}

void PatchCondBrRel(Section *sect, ehs::UInt_64 brAt, ehs::UInt_64 targetAddr)
{
	if (g_a64)
	{
		ehs::SInt_64 delta = ((ehs::SInt_64)targetAddr - (ehs::SInt_64)brAt) / 4;
		ehs::UInt_32 insn = 0;
		insn |= ((*sect)[brAt]) | ((*sect)[brAt + 1] << 8) | ((*sect)[brAt + 2] << 16) | ((*sect)[brAt + 3] << 24);
		ehs::UInt_8 cond = (ehs::UInt_8)(insn & 0x1F);
		insn = 0x54000000u | (((ehs::UInt_32)delta & 0x7FFFF) << 5) | cond;
		PatchU32Raw(sect, brAt, insn);
		return;
	}
	ehs::SInt_32 rel = (ehs::SInt_32)targetAddr - (ehs::SInt_32)(brAt + 6);
	PatchU32Raw(sect, brAt + 2, (ehs::UInt_32)rel);
}

void PatchFrameSub(Section *sect, ehs::UInt_64 subAt, ehs::UInt_32 frameBytes)
{
	if (g_a64)
	{
		PatchMovXImm64(sect, subAt, 9, frameBytes);
		return;
	}
	PatchU32Raw(sect, subAt + 3, frameBytes);
}

void A64_EmitPrologue(Section *sect)
{
	A64_EmitInsn(sect, 0xA9BF7BFD); // stp x29, x30, [sp, #-16]!
	A64_EmitInsn(sect, 0x910003FD); // mov x29, sp
}

void A64_EmitEpilogue(Section *sect)
{
	A64_EmitInsn(sect, 0xA8C17BFD); // ldp x29, x30, [sp], #16
	A64_EmitInsn(sect, 0xD65F03C0); // ret
}

void A64_EmitSubSpImm32(Section *sect, ehs::UInt_32 imm)
{
	A64_EmitMovXImm64(sect, 9, imm);
	A64_EmitInsn(sect, 0xCB0903FF); // sub sp, sp, x9
}

void A64_EmitAddSpImm32(Section *sect, ehs::UInt_32 imm)
{
	A64_EmitMovXImm64(sect, 9, imm);
	A64_EmitInsn(sect, 0x8B0903FF); // add sp, sp, x9
}

void A64_EmitMovX0Imm64(Section *sect, ehs::UInt_64 imm)
{
	A64_EmitMovXImm64(sect, 0, imm);
}

void A64_EmitMovW0Imm32(Section *sect, ehs::UInt_32 imm)
{
	A64_EmitInsn(sect, 0x52800000u | ((ehs::UInt_32)(imm & 0xFFFF) << 5)); // movz w0, #lo
	if (imm > 0xFFFF)
		A64_EmitInsn(sect, 0x72A00000u | ((ehs::UInt_32)((imm >> 16) & 0xFFFF) << 5)); // movk w0, #hi
}

void A64_EmitMovXnXm(Section *sect, ehs::UInt_8 xd, ehs::UInt_8 xm)
{
	// ORR xd, xzr, xm
	A64_EmitInsn(sect, 0xAA0003E0u | ((ehs::UInt_32)xm << 16) | xd);
}

void A64_EmitMovX0X0(Section *sect)
{
	(void)sect;
}

void A64_EmitXorX0(Section *sect)
{
	A64_EmitInsn(sect, 0xAA1F03E0); // mov x0, xzr
}

void A64_EmitSyscall(Section *sect)
{
	A64_EmitInsn(sect, 0xD4000001); // svc #0
}

void A64_EmitCallRel26(Section *sect, ehs::SInt_32 relInstr)
{
	A64_EmitInsn(sect, 0x94000000u | ((ehs::UInt_32)relInstr & 0x03FFFFFFu));
}

void A64_EmitBRel26(Section *sect, ehs::SInt_32 relInstr)
{
	A64_EmitInsn(sect, 0x14000000u | ((ehs::UInt_32)relInstr & 0x03FFFFFFu));
}

void A64_EmitBCond(Section *sect, ehs::UInt_8 cond, ehs::SInt_32 relInstr)
{
	A64_EmitInsn(sect, 0x54000000u | (((ehs::UInt_32)relInstr & 0x7FFFF) << 5) | cond);
}

static void EmitAddrOfLocal(Section *sect, ehs::UInt_8 xd, ehs::UInt_32 offset)
{
	ehs::UInt_32 imm = offset; // locals are [fp - offset]
	if (imm <= 4095)
		A64_EmitInsn(sect, 0xD1000000u | (imm << 10) | (29u << 5) | xd); // sub xd, x29, #imm
	else
	{
		A64_EmitMovXImm64(sect, 9, imm);
		A64_EmitInsn(sect, 0xCB000000u | (9u << 16) | (29u << 5) | xd); // sub xd, x29, x9
	}
}

void A64_EmitLeaLocal(Section *sect, ehs::UInt_8 xd, ehs::UInt_32 offset)
{
	EmitAddrOfLocal(sect, xd, offset);
}

void A64_EmitLoadLocalZx(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	EmitAddrOfLocal(sect, 9, offset);
	if (size == 1)
		A64_EmitInsn(sect, 0x39400120); // ldrb w0, [x9]
	else if (size == 2)
		A64_EmitInsn(sect, 0x79400120); // ldrh w0, [x9]
	else if (size == 4)
		A64_EmitInsn(sect, 0xB9400120); // ldr w0, [x9]
	else
		A64_EmitInsn(sect, 0xF9400120); // ldr x0, [x9]
}

void A64_EmitStoreLocalFromX0(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	EmitAddrOfLocal(sect, 9, offset);
	if (size == 1)
		A64_EmitInsn(sect, 0x39000120); // strb w0, [x9]
	else if (size == 2)
		A64_EmitInsn(sect, 0x79000120); // strh w0, [x9]
	else if (size == 4)
		A64_EmitInsn(sect, 0xB9000120); // str w0, [x9]
	else
		A64_EmitInsn(sect, 0xF9000120); // str x0, [x9]
}

void A64_EmitStoreLocalImm(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size, ehs::UInt_64 value)
{
	if (size == 8)
		A64_EmitMovX0Imm64(sect, value);
	else
		A64_EmitMovW0Imm32(sect, (ehs::UInt_32)value);
	A64_EmitStoreLocalFromX0(sect, offset, size);
}

void A64_EmitCmpX0Local(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	EmitAddrOfLocal(sect, 9, offset);
	if (size == 1)
	{
		A64_EmitInsn(sect, 0x39400121); // ldrb w1, [x9]
		A64_EmitInsn(sect, 0x6B01001F); // cmp w0, w1
	}
	else
	{
		A64_EmitInsn(sect, 0xB9400121); // ldr w1, [x9]
		A64_EmitInsn(sect, 0x6B01001F); // cmp w0, w1
	}
}

void A64_EmitIncLocal(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	A64_EmitLoadLocalZx(sect, offset, size);
	if (size == 1 || size == 4)
		A64_EmitInsn(sect, 0x11000400); // add w0, w0, #1
	else
		A64_EmitInsn(sect, 0x91000400); // add x0, x0, #1
	A64_EmitStoreLocalFromX0(sect, offset, size);
}

void A64_EmitAddW0Imm32(Section *sect, ehs::UInt_32 imm)
{
	if (imm <= 4095)
		A64_EmitInsn(sect, 0x11000000u | (imm << 10)); // add w0, w0, #imm
	else
	{
		A64_EmitMovXImm64(sect, 1, imm);
		A64_EmitInsn(sect, 0x0B010000); // add w0, w0, w1
	}
}

void A64_EmitAddW0W1(Section *sect)
{
	A64_EmitInsn(sect, 0x0B010000); // add w0, w0, w1
}

void A64_EmitTestX0(Section *sect)
{
	A64_EmitInsn(sect, 0xEA1F001F); // tst x0, x0  (ands xzr, x0, x0)
}

void A64_EmitSetccW0(Section *sect, ehs::UInt_8 x86SetOpcode)
{
	// Map x86 setcc opcodes to A64 cond: setz=0x94->EQ, setnz=0x95->NE, setb=0x92->LO,
	// setae=0x93->HS, setbe=0x96->LS, seta=0x97->HI
	ehs::UInt_8 cond = 0;
	switch (x86SetOpcode)
	{
	case 0x94: cond = 0x0; break; // EQ
	case 0x95: cond = 0x1; break; // NE
	case 0x92: cond = 0x3; break; // LO/CC
	case 0x93: cond = 0x2; break; // HS/CS
	case 0x96: cond = 0x9; break; // LS
	case 0x97: cond = 0x8; break; // HI
	default: cond = 0x0; break;
	}
	A64_EmitInsn(sect, 0x1A9F07E0u | ((ehs::UInt_32)cond << 12)); // cset w0, cond
}

void A64_EmitCmpX0Imm64(Section *sect, ehs::UInt_64 value)
{
	A64_EmitMovXImm64(sect, 1, value);
	A64_EmitInsn(sect, 0xEB01001F); // cmp x0, x1
}

static ehs::UInt_8 ArgReg(bool sysv, ehs::UInt_8 argIndex)
{
	if (sysv)
	{
		static const ehs::UInt_8 regs[] = {0, 1, 2, 3, 4, 5};
		return argIndex < 6 ? regs[argIndex] : 0;
	}
	// Windows ARM64: x0-x7
	static const ehs::UInt_8 wregs[] = {0, 1, 2, 3};
	return argIndex < 4 ? wregs[argIndex] : 0;
}

void A64_EmitMovX0ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex)
{
	ehs::UInt_8 rd = ArgReg(sysv, argIndex);
	if (rd == 0)
		return;
	A64_EmitMovXnXm(sect, rd, 0);
}

void A64_EmitMovW0ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex)
{
	A64_EmitMovX0ToArg(sect, sysv, argIndex);
}

void A64_EmitMovImm64ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_64 imm)
{
	A64_EmitMovXImm64(sect, ArgReg(sysv, argIndex), imm);
}

void A64_EmitLeaArgLocal(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset)
{
	A64_EmitLeaLocal(sect, ArgReg(sysv, argIndex), offset);
}

void A64_EmitLoadArgLocal64(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset)
{
	EmitAddrOfLocal(sect, 9, offset);
	A64_EmitInsn(sect, 0xF9400120u | ArgReg(sysv, argIndex)); // ldr xd, [x9]
}

void A64_EmitStoreArgToLocal(Section *sect, bool sysv, ehs::UInt_8 argReg, ehs::UInt_32 offset, ehs::UInt_32 size)
{
	ehs::UInt_8 rs = ArgReg(sysv, argReg);
	EmitAddrOfLocal(sect, 9, offset);
	if (size == 8)
		A64_EmitInsn(sect, 0xF9000120u | rs); // str xs, [x9]
	else if (size == 4)
		A64_EmitInsn(sect, 0xB9000120u | rs);
	else
		A64_EmitInsn(sect, 0x39000120u | rs);
}

void A64_EmitMovX0ToSyscallArg(Section *sect, ehs::UInt_8 argIndex)
{
	// Linux AArch64: x0-x5 args; syscall number in x8
	static const ehs::UInt_8 regs[] = {0, 1, 2, 3, 4, 5};
	if (argIndex < 6 && regs[argIndex] != 0)
		A64_EmitMovXnXm(sect, regs[argIndex], 0);
}

void A64_EmitLoadGlobalAddrToX0(Section *sect)
{
	A64_EmitMovX0Imm64(sect, 0); // patched via ABS64 on first movz.. sequence — use 4-insn slot
}

void A64_EmitLoadDerefX0(Section *sect, ehs::UInt_8 size)
{
	if (size == 1)
		A64_EmitInsn(sect, 0x39400000); // ldrb w0, [x0]
	else if (size == 2)
		A64_EmitInsn(sect, 0x79400000);
	else if (size == 4)
		A64_EmitInsn(sect, 0xB9400000);
	else
		A64_EmitInsn(sect, 0xF9400000);
}

void A64_EmitStoreViaX0(Section *sect, ehs::UInt_8 size)
{
	// value in x1, address in x0
	if (size == 1)
		A64_EmitInsn(sect, 0x39000001); // strb w1, [x0]
	else if (size == 2)
		A64_EmitInsn(sect, 0x79000001);
	else if (size == 4)
		A64_EmitInsn(sect, 0xB9000001);
	else
		A64_EmitInsn(sect, 0xF9000001);
}

void A64_EmitLoadTypeIdFromX0(Section *sect)
{
	A64_EmitInsn(sect, 0xF9400000); // ldr x0, [x0]
}

void A64_EmitStoreTypeIdAtX0(Section *sect, ehs::UInt_64 typeId)
{
	A64_EmitMovXImm64(sect, 1, typeId);
	A64_EmitInsn(sect, 0xF9000001); // str x1, [x0]
}

void A64_EmitStoreByteViaX0(Section *sect, ehs::UInt_8 disp, ehs::UInt_8 srcReg)
{
	// strb ws, [x0, #disp]
	A64_EmitInsn(sect, 0x39000000u | ((ehs::UInt_32)disp << 10) | srcReg);
}

void A64_EmitLoadByteViaX0(Section *sect, ehs::UInt_8 disp, ehs::UInt_8 dstReg)
{
	A64_EmitInsn(sect, 0x39400000u | ((ehs::UInt_32)disp << 10) | dstReg);
}
