#include "arctyx/linker/Linker.h"

#include "arctyx/compiler/Compiler.h"
#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/DebugInfo.h"
#include "arctyx/compiler/Section.h"
#include "arctyx/compiler/Symbol.h"
#include "arctyx/linker/ArctyxLib.h"

#include <ehs/io/Console.h>
#include <ehs/io/File.h>
#include <ehs/Util.h>

// ELF dynamic + Mach-O dylib linking for Extern "lib…" symbols.

static bool IsCompilerVTableSymbolName(const ehs::Str_8 &name)
{
	if (name == "$vtable_init" || name == "$vtables_ready")
		return true;
	return name.Size() > 8 && ehs::Str_8(&name[name.Size() - 8], 8) == ".$vtable";
}

static bool IsExternImportSymbol(const Symbol &sym)
{
	// Extern "lib" sets both IsExternal and parentName to the library id.
	if (!sym.IsExternal() || !sym.GetParentName().Size())
		return false;
	/* The parent name of an imported type is its base class, not a library. */
	if (sym.GetType() == SymbolType::CLASS || sym.GetType() == SymbolType::STRUCTURE ||
		sym.GetType() == SymbolType::MEMBER)
		return false;
	/* Enum / Const immediates live in library metadata, not as shared exports. */
	if (sym.GetType() == SymbolType::VARIABLE &&
		sym.GetAddress() == 18446744073709551615ull)
		return false;
	/* Vtables and $vtable_init belong to the image that defined the class. */
	if (IsCompilerVTableSymbolName(sym.GetName()))
		return false;
	return true;
}

/* Code calls an imported function through its stub in .text. It reads the address of an imported variable
   from the slot in .data that the loader fills. */
static ehs::UInt_64 ImportTarget(const Symbol &sym, ehs::UInt_64 stubOff, ehs::UInt_64 slotOff)
{
	return sym.GetType() == SymbolType::VARIABLE ? slotOff : stubOff;
}

static bool IsLiteralSymbolName(const ehs::Str_8 &name)
{
	return name.Size() >= 5 && name[0] == '$' && name[1] == 'l' && name[2] == 'i' && name[3] == 't' &&
		name[4] == '.';
}

static void AppendBytes(ehs::Vector<ehs::Byte> &dst, const ehs::Vector<ehs::Byte> &src)
{
	if (src.Size())
		dst.Push(&src[0], src.Size());
}

static void AppendSection(ehs::Vector<ehs::Byte> &dst, const Section *sect)
{
	if (!sect || !sect->Size())
		return;
	dst.Push(&(*sect)[0], sect->Size());
}

static void AppendU16(ehs::Vector<ehs::Byte> &out, ehs::UInt_16 v)
{
	out.Push((ehs::Byte)(v & 0xFF));
	out.Push((ehs::Byte)((v >> 8) & 0xFF));
}

static void AppendU32(ehs::Vector<ehs::Byte> &out, ehs::UInt_32 v)
{
	out.Push((ehs::Byte *)&v, sizeof(v));
}

static void AppendU64(ehs::Vector<ehs::Byte> &out, ehs::UInt_64 v)
{
	out.Push((ehs::Byte *)&v, sizeof(v));
}

static ehs::UInt_32 AlignUp32(ehs::UInt_32 value, ehs::UInt_32 align)
{
	return (value + align - 1) & ~(align - 1);
}

static ehs::UInt_64 AlignUp64(ehs::UInt_64 value, ehs::UInt_64 align)
{
	return (value + align - 1) & ~(align - 1);
}

static bool FindLinkedSymbol(const ehs::Array<Symbol> &syms, const ehs::Str_8 &name, Symbol &out)
{
	bool found = false;
	for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
	{
		const Symbol &sym = syms[i];
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::CONSTRUCTOR &&
			sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::VARIABLE && sym.GetType() != SymbolType::METHOD)
			continue;
		/* Relocations carry full names. A library and a program can both hold one template instance, and the
		   last one is used. */
		if (sym.GetName() == name)
		{
			out = sym;
			found = true;
		}
	}
	return found;
}

static void PatchRel32(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 dispOffset, ehs::SInt_32 rel)
{
	if (dispOffset + 4 > text.Size())
		return;
	ehs::UInt_32 value = (ehs::UInt_32)rel;
	text[dispOffset] = (ehs::Byte)(value & 0xFF);
	text[dispOffset + 1] = (ehs::Byte)((value >> 8) & 0xFF);
	text[dispOffset + 2] = (ehs::Byte)((value >> 16) & 0xFF);
	text[dispOffset + 3] = (ehs::Byte)((value >> 24) & 0xFF);
}

static bool ArchIsAArch64(const Compiler &compiler)
{
	return compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64();
}

static ehs::UInt_64 ImportThunkSize(bool aarch64)
{
	return aarch64 ? 12ull : 6ull;
}

static ehs::UInt_32 ElfJumpSlotReloc(bool aarch64)
{
	return aarch64 ? 1026u : 7u;
}

static ehs::UInt_32 ElfRelativeReloc(bool aarch64)
{
	return aarch64 ? 1027u : 8u;
}

static void PokeInsn32(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 at, ehs::UInt_32 insn)
{
	if (at + 4 > text.Size())
		return;
	text[at] = (ehs::Byte)(insn & 0xFF);
	text[at + 1] = (ehs::Byte)((insn >> 8) & 0xFF);
	text[at + 2] = (ehs::Byte)((insn >> 16) & 0xFF);
	text[at + 3] = (ehs::Byte)((insn >> 24) & 0xFF);
}

static void EmitImportThunk(ehs::Vector<ehs::Byte> &text, bool aarch64)
{
	if (aarch64)
	{
		AppendU32(text, 0);
		AppendU32(text, 0);
		AppendU32(text, 0);
		return;
	}
	text.Push(0xFF);
	text.Push(0x25);
	AppendU32(text, 0);
}

static void PatchImportThunk(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 thunkOff,
	ehs::UInt_64 thunkVA, ehs::UInt_64 slotVA, bool aarch64)
{
	if (!aarch64)
	{
		PatchRel32(text, thunkOff + 2, (ehs::SInt_32)(slotVA - (thunkVA + 6)));
		return;
	}
	ehs::SInt_64 pageDelta =
		((ehs::SInt_64)(slotVA & ~0xFFFull) - (ehs::SInt_64)(thunkVA & ~0xFFFull)) >> 12;
	ehs::UInt_32 immlo = (ehs::UInt_32)(pageDelta & 3);
	ehs::UInt_32 immhi = (ehs::UInt_32)((pageDelta >> 2) & 0x7FFFF);
	ehs::UInt_32 adrp = 0x90000000u | (immlo << 29) | (immhi << 5) | 16u;
	ehs::UInt_32 lo12 = (ehs::UInt_32)((slotVA & 0xFFFull) / 8ull);
	ehs::UInt_32 ldr = 0xF9400000u | (lo12 << 10) | (16u << 5) | 16u;
	PokeInsn32(text, thunkOff, adrp);
	PokeInsn32(text, thunkOff + 4, ldr);
	PokeInsn32(text, thunkOff + 8, 0xD61F0200u); // br x16
}

static void AppendMachUleb(ehs::Vector<ehs::Byte> &out, ehs::UInt_64 v)
{
	do
	{
		ehs::UInt_8 b = (ehs::UInt_8)(v & 0x7F);
		v >>= 7;
		if (v)
			b |= 0x80;
		out.Push(b);
	} while (v);
}

/* dyld rebase stream for 8-byte pointers in __DATA.
   An executable maps __PAGEZERO, __TEXT, __DATA. A dylib starts at __TEXT. */
static ehs::Vector<ehs::Byte> BuildMachRebase(const ehs::Vector<ehs::UInt_64> &dataOffs, ehs::UInt_8 dataSegment)
{
	ehs::Vector<ehs::Byte> rebase;
	if (!dataOffs.Size())
		return rebase;
	rebase.Push(0x11); // REBASE_OPCODE_SET_TYPE_IMM | POINTER
	for (ehs::UInt_64 i = 0; i < dataOffs.Size(); ++i)
	{
		rebase.Push((ehs::Byte)(0x20 | dataSegment)); // SET_SEGMENT_AND_OFFSET_ULEB
		AppendMachUleb(rebase, dataOffs[i]);
		rebase.Push(0x51); // DO_REBASE_IMM_TIMES | 1
	}
	rebase.Push(0x00);
	return rebase;
}

static void PushMachBindName(ehs::Vector<ehs::Byte> &bind, const ehs::Str_8 &name)
{
	if (!name.Size() || name[0] != '_')
		bind.Push((ehs::Byte)'_');
	if (name.Size())
		bind.Push((ehs::Byte *)&name[0], name.Size());
	bind.Push(0);
}

/* dyld looks up the Mach-O name, which carries the leading underscore. */
static ehs::Str_8 MachSymbolName(const ehs::Str_8 &name)
{
	if (!name.Size() || name[0] == '_')
		return name;
	return ehs::Str_8("_") + name;
}

static void CollectAlignedImagePointers(const ehs::Vector<ehs::Byte> &data, ehs::UInt_64 begin, ehs::UInt_64 end,
	ehs::UInt_64 imageLo, ehs::UInt_64 imageHi, ehs::Vector<ehs::UInt_64> &offs)
{
	if (end > data.Size())
		end = data.Size();
	for (ehs::UInt_64 off = begin; off + 8 <= end; off += 8)
	{
		ehs::UInt_64 v = 0;
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			v |= ((ehs::UInt_64)data[off + b]) << (8 * b);
		if (v >= imageLo && v < imageHi)
			offs.Push(off);
	}
}

/* x86_64 movabs of an absolute VA does not survive dyld slide. Replace each
   site with lea reg, [rip+disp32], which stays correct when the image moves. */
static void RewriteX64AbsToLea(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 unitTextBase,
	const ehs::Array<Relocation> &relocs, ehs::UInt_64 textVA)
{
	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
	{
		if (relocs[i].type != RelocType::ABS64)
			continue;
		ehs::UInt_64 immAt = unitTextBase + relocs[i].offset;
		if (immAt < 2 || immAt + 8 > text.Size())
			continue;
		ehs::UInt_64 insn = immAt - 2;
		ehs::UInt_8 rex = text[insn];
		ehs::UInt_8 op = text[insn + 1];
		if (op < 0xB8 || op > 0xBF)
		{
			ehs::Console::Write_8("Linker Error: macOS ABS64 site is not movabs.");
			continue;
		}
		ehs::UInt_8 reg = (ehs::UInt_8)(op - 0xB8);
		ehs::UInt_8 leaRex = 0x48;
		if (rex == 0x49)
		{
			reg = (ehs::UInt_8)(reg + 8);
			leaRex = 0x4C;
		}
		else if (rex != 0x48)
		{
			ehs::Console::Write_8("Linker Error: macOS ABS64 site has an unexpected REX prefix.");
			continue;
		}
		ehs::UInt_64 value = 0;
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			value |= ((ehs::UInt_64)text[immAt + b]) << (8 * b);
		ehs::SInt_64 disp = (ehs::SInt_64)value - (ehs::SInt_64)(textVA + insn + 7);
		if (disp < -2147483647ll - 1 || disp > 2147483647ll)
		{
			ehs::Console::Write_8("Linker Error: macOS RIP-relative address is out of range.");
			continue;
		}
		ehs::UInt_32 d = (ehs::UInt_32)disp;
		text[insn] = leaRex;
		text[insn + 1] = 0x8D;
		text[insn + 2] = (ehs::Byte)(((reg & 7) << 3) | 5);
		text[insn + 3] = (ehs::Byte)(d & 0xFF);
		text[insn + 4] = (ehs::Byte)((d >> 8) & 0xFF);
		text[insn + 5] = (ehs::Byte)((d >> 16) & 0xFF);
		text[insn + 6] = (ehs::Byte)((d >> 24) & 0xFF);
		text[insn + 7] = 0x90;
		text[insn + 8] = 0x90;
		text[insn + 9] = 0x90;
	}
}

static ehs::Str_8 MachDylibLoadName(const ehs::Str_8 &name)
{
	if (!name.Size())
		return name;
	if (name[0] == '/' || name[0] == '@')
		return name;
	return ehs::Str_8("@rpath/") + name;
}

/* AArch64 ABS64 is a movz/movk sequence, which cannot take an ELF RELATIVE
   or Mach-O rebase on the instruction stream. Rewrite each site to load from
   an 8-byte slot that the dynamic loader can slide. */
static void RewriteA64AbsLoads(ehs::Vector<ehs::Byte> &text, ehs::Vector<ehs::Byte> &data,
	ehs::UInt_64 unitTextBase, const ehs::Array<Relocation> &relocs,
	const ehs::Array<Symbol> &linkedSymbols, ehs::UInt_64 textVA, ehs::UInt_64 dataVA,
	ehs::Vector<ehs::UInt_64> *slotVAs, ehs::Vector<ehs::UInt_64> *slotValues)
{
	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
	{
		if (relocs[i].type != RelocType::ABS64)
			continue;
		Symbol target;
		if (!FindLinkedSymbol(linkedSymbols, relocs[i].symbolName, target))
			continue;
		ehs::UInt_64 at = unitTextBase + relocs[i].offset;
		if (at + 16 > text.Size())
			continue;
		ehs::UInt_8 xd = (ehs::UInt_8)(text[at] & 0x1F);
		ehs::UInt_64 base = (target.GetType() == SymbolType::VARIABLE) ? dataVA : textVA;
		ehs::UInt_64 value = base + target.GetAddress();

		ehs::UInt_64 slotOff = AlignUp64(data.Size(), 8);
		while (data.Size() < slotOff)
			data.Push(0);
		AppendU64(data, value);
		ehs::UInt_64 slotVA = dataVA + slotOff;

		ehs::UInt_64 pc = textVA + at;
		ehs::SInt_64 pageDelta =
			((ehs::SInt_64)(slotVA & ~0xFFFull) - (ehs::SInt_64)(pc & ~0xFFFull)) >> 12;
		ehs::UInt_32 immlo = (ehs::UInt_32)(pageDelta & 3);
		ehs::UInt_32 immhi = (ehs::UInt_32)((pageDelta >> 2) & 0x7FFFF);
		ehs::UInt_32 adrp = 0x90000000u | (immlo << 29) | (immhi << 5) | xd;
		ehs::UInt_32 lo12 = (ehs::UInt_32)((slotVA & 0xFFFull) / 8ull);
		ehs::UInt_32 ldr = 0xF9400000u | (lo12 << 10) | ((ehs::UInt_32)xd << 5) | xd;
		PokeInsn32(text, at, adrp);
		PokeInsn32(text, at + 4, ldr);
		PokeInsn32(text, at + 8, 0xD503201Fu); // nop
		PokeInsn32(text, at + 12, 0xD503201Fu);

		if (slotVAs)
			slotVAs->Push(slotVA);
		if (slotValues)
			slotValues->Push(value);
	}
}

static void PatchAbs64(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 offset, ehs::UInt_64 value)
{
	if (offset + 8 > text.Size())
		return;
	for (ehs::UInt_32 b = 0; b < 8; ++b)
		text[offset + b] = (ehs::Byte)((value >> (8 * b)) & 0xFF);
}

static void PatchAbs64AArch64Mov(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 at, ehs::UInt_64 value)
{
	if (at + 16 > text.Size())
		return;
	auto poke = [&](ehs::UInt_64 off, ehs::UInt_32 insn)
	{
		text[off] = (ehs::Byte)(insn & 0xFF);
		text[off + 1] = (ehs::Byte)((insn >> 8) & 0xFF);
		text[off + 2] = (ehs::Byte)((insn >> 16) & 0xFF);
		text[off + 3] = (ehs::Byte)((insn >> 24) & 0xFF);
	};
	ehs::UInt_8 xd = (ehs::UInt_8)(text[at] & 0x1F);
	poke(at + 0, 0xD2800000u | ((ehs::UInt_32)(value & 0xFFFF) << 5) | xd);
	poke(at + 4, 0xF2800000u | (1u << 21) | ((ehs::UInt_32)((value >> 16) & 0xFFFF) << 5) | xd);
	poke(at + 8, 0xF2800000u | (2u << 21) | ((ehs::UInt_32)((value >> 32) & 0xFFFF) << 5) | xd);
	poke(at + 12, 0xF2800000u | (3u << 21) | ((ehs::UInt_32)((value >> 48) & 0xFFFF) << 5) | xd);
}

/* Returns false when any symbol is missing; every missing one is reported. */
static bool ApplyRelocs(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 unitTextBase, const ehs::Array<Relocation> &relocs,
	const ehs::Array<Symbol> &linkedSymbols, ehs::UInt_64 textVA, ehs::UInt_64 dataVA, bool aarch64)
{
	bool resolved = true;
	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
	{
		const Relocation &reloc = relocs[i];
		Symbol target;
		if (!FindLinkedSymbol(linkedSymbols, reloc.symbolName, target))
		{
			ehs::Console::Write_8("Linker Error: unresolved symbol \"" + reloc.symbolName + "\".");
			resolved = false;
			continue;
		}

		ehs::UInt_64 at = unitTextBase + reloc.offset;
		if (reloc.type == RelocType::CALL_REL32)
		{
			if (aarch64)
			{
				ehs::UInt_64 callSite = textVA + at;
				ehs::SInt_64 delta = ((ehs::SInt_64)(textVA + target.GetAddress()) - (ehs::SInt_64)callSite) / 4;
				ehs::UInt_32 insn = 0x94000000u | ((ehs::UInt_32)delta & 0x03FFFFFFu);
				text[at] = (ehs::Byte)(insn & 0xFF);
				text[at + 1] = (ehs::Byte)((insn >> 8) & 0xFF);
				text[at + 2] = (ehs::Byte)((insn >> 16) & 0xFF);
				text[at + 3] = (ehs::Byte)((insn >> 24) & 0xFF);
			}
			else
			{
				ehs::UInt_64 callSite = textVA + at - 1;
				ehs::SInt_32 rel = (ehs::SInt_32)(textVA + target.GetAddress()) - (ehs::SInt_32)(callSite + 5);
				PatchRel32(text, at, rel);
			}
		}
		else if (reloc.type == RelocType::ABS64)
		{
			ehs::UInt_64 base = (target.GetType() == SymbolType::VARIABLE) ? dataVA : textVA;
			ehs::UInt_64 value = base + target.GetAddress();
			if (aarch64)
				PatchAbs64AArch64Mov(text, at, value);
			else
				PatchAbs64(text, at, value);
		}
	}
	return resolved;
}

static void CollectImage(const Compiler &compiler, ehs::Vector<ehs::Byte> &text, ehs::Vector<ehs::Byte> &data,
	ehs::Array<Symbol> &linkedSymbols, ehs::Array<Symbol> &importSyms,
	ehs::UInt_64 &mainTextBase, ehs::Vector<ehs::UInt_64> &libTextBases)
{
	const Section *textSect = compiler.GetSection(".text");
	const Section *dataSect = compiler.GetSection(".data");
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();

	ehs::Vector<ehs::UInt_64> libDataBases;
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		libDataBases.Push(data.Size());
		AppendBytes(data, (*libraries)[li].GetData());
	}
	ehs::UInt_64 mainDataBase = data.Size();
	AppendSection(data, dataSect);

	mainTextBase = 0;
	AppendSection(text, textSect);

	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		libTextBases.Push(text.Size());
		AppendBytes(text, (*libraries)[li].GetText());
	}

	auto considerImport = [&](const Symbol &sym)
	{
		if (!IsExternImportSymbol(sym) || IsLiteralSymbolName(sym.GetName()))
			return;
		const ehs::Array<Symbol> *localSyms = compiler.GetSymbols();
		for (ehs::UInt_64 i = 0; localSyms && i < localSyms->Size(); ++i)
		{
			const Symbol &local = (*localSyms)[i];
			if (!local.IsExternal() && local.GetName() == sym.GetName() &&
				(local.GetType() == SymbolType::FUNCTION || local.GetType() == SymbolType::CONSTRUCTOR ||
					local.GetType() == SymbolType::DESTRUCTOR ||
					local.GetType() == SymbolType::VARIABLE || local.GetType() == SymbolType::METHOD))
				return;
		}
		for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
			if (importSyms[i].GetName() == sym.GetName())
				return;
		importSyms.Push(sym);
	};

	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		const ArctyxLib &lib = (*libraries)[li];
		const ehs::Array<Symbol> &syms = lib.GetSymbols();
		for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
		{
			Symbol sym = syms[i];
			considerImport(sym);
			if (IsExternImportSymbol(sym) || IsCompilerVTableSymbolName(sym.GetName()))
				continue;
			if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR ||
				sym.GetType() == SymbolType::DESTRUCTOR ||
				sym.GetType() == SymbolType::METHOD)
				sym.SetAddress(libTextBases[li] + sym.GetAddress());
			else if (sym.GetType() == SymbolType::VARIABLE)
			{
				if (sym.GetAddress() == 18446744073709551615ull)
					continue;
				sym.SetAddress(libDataBases[li] + sym.GetAddress());
			}
			else
				continue;
			linkedSymbols.Push((Symbol &&)sym);
		}
	}

	const ehs::Array<Symbol> *symbols = compiler.GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol sym = (*symbols)[i];
		considerImport(sym);
		if (sym.IsExternal() || IsExternImportSymbol(sym))
			continue;
		if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR ||
			sym.GetType() == SymbolType::DESTRUCTOR ||
			sym.GetType() == SymbolType::METHOD)
			sym.SetAddress(mainTextBase + sym.GetAddress());
		else if (sym.GetType() == SymbolType::VARIABLE)
		{
			if (sym.GetAddress() == 18446744073709551615ull)
				continue;
			sym.SetAddress(mainDataBase + sym.GetAddress());
		}
		else
			continue;
		linkedSymbols.Push((Symbol &&)sym);
	}
}

static void GroupByLibrary(const ehs::Array<Symbol> &importSyms, ehs::Array<ehs::Str_8> &libNames,
	ehs::Array<ehs::Array<ehs::UInt_64>> &libIndices)
{
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		ehs::Str_8 lib = importSyms[i].GetParentName();
		ehs::SInt_64 at = -1;
		for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		{
			if (libNames[d] == lib)
			{
				at = (ehs::SInt_64)d;
				break;
			}
		}
		if (at < 0)
		{
			libNames.Push((ehs::Str_8 &&)lib);
			ehs::Array<ehs::UInt_64> idxs;
			idxs.Push(i);
			libIndices.Push((ehs::Array<ehs::UInt_64> &&)idxs);
		}
		else
			libIndices[(ehs::UInt_64)at].Push(i);
	}
}

bool Linker::LinkElf64Dynamic(const Compiler &compiler, const ehs::Str_8 &path)
{
	const Section *textSect = compiler.GetSection(".text");
	if (!textSect || !textSect->Size())
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> linkedSymbols;
	ehs::Array<Symbol> importSyms;
	ehs::UInt_64 mainTextBase = 0;
	ehs::Vector<ehs::UInt_64> libTextBases;
	CollectImage(compiler, text, data, linkedSymbols, importSyms, mainTextBase, libTextBases);

	if (!importSyms.Size())
	{
		ehs::Console::Write_8("Linker Error: dynamic ELF requested without Extern imports.");
		return false;
	}

	ehs::Array<ehs::Str_8> libNames;
	ehs::Array<ehs::Array<ehs::UInt_64>> libIndices;
	GroupByLibrary(importSyms, libNames, libIndices);

	constexpr ehs::UInt_64 textVA = 0x401000;

	// GOT lives right after .data in the writable segment.
	ehs::UInt_64 gotOff = AlignUp64(data.Size(), 8);
	while (data.Size() < gotOff)
		data.Push(0);

	// got[0]=_DYNAMIC (patched later), got[1]=0, got[2]=0, then one slot per import
	ehs::UInt_64 gotBase = data.Size();
	for (ehs::UInt_64 i = 0; i < 3 + importSyms.Size(); ++i)
		AppendU64(data, 0);

	const bool aarch64 = ArchIsAArch64(compiler);

	// Place .data on the next page after .text+PLT so the RW LOAD cannot clobber PLT (NX SEGV).
	const ehs::UInt_64 pltBytes = importSyms.Size() * ImportThunkSize(aarch64);
	const ehs::UInt_64 dataVA = AlignUp64(textVA + text.Size() + pltBytes, 0x1000);

	ehs::UInt_64 pltBase = text.Size();
	ehs::Vector<ehs::UInt_64> pltOff;
	pltOff.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		pltOff[i] = text.Size();
		EmitImportThunk(text, aarch64);

		ehs::UInt_64 thunkVA = textVA + pltOff[i];
		ehs::UInt_64 slotVA = dataVA + gotBase + (3 + i) * 8;
		PatchImportThunk(text, pltOff[i], thunkVA, slotVA, aarch64);

		Symbol thunk = importSyms[i];
		thunk.SetExternal(false);
		thunk.SetParentName(ehs::Str_8());
		thunk.SetAddress(ImportTarget(thunk, pltOff[i], gotBase + (3 + i) * 8));
		linkedSymbols.Push((Symbol &&)thunk);
	}

	bool resolved = ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
		resolved = ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64) && resolved;
	if (!resolved)
		return false;

	(void)pltBase;

	// --- Build dynstr / dynsym / rela.plt / dynamic ---
	ehs::Vector<ehs::Byte> dynstr;
	dynstr.Push(0);

	ehs::Vector<ehs::UInt_32> neededOff;
	neededOff.Resize(libNames.Size());
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		neededOff[d] = (ehs::UInt_32)dynstr.Size();
		ehs::Str_8 n = libNames[d];
		if (n.Size())
			dynstr.Push((ehs::Byte *)&n[0], n.Size());
		dynstr.Push(0);
	}

	// $ORIGIN/lib so the executable finds sibling shared libs without LD_LIBRARY_PATH.
	ehs::UInt_32 runpathOff = (ehs::UInt_32)dynstr.Size();
	{
		const char *rp = "$ORIGIN:$ORIGIN/lib";
		while (*rp)
			dynstr.Push((ehs::Byte)*rp++);
		dynstr.Push(0);
	}

	ehs::Vector<ehs::UInt_32> symNameOff;
	symNameOff.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		symNameOff[i] = (ehs::UInt_32)dynstr.Size();
		ehs::Str_8 n = importSyms[i].GetName();
		if (n.Size())
			dynstr.Push((ehs::Byte *)&n[0], n.Size());
		dynstr.Push(0);
	}

	ehs::Vector<ehs::Byte> dynsym;
	// null symbol
	for (ehs::UInt_32 i = 0; i < 24; ++i)
		dynsym.Push(0);

	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		AppendU32(dynsym, symNameOff[i]);
		dynsym.Push(0x12); // STB_GLOBAL STT_FUNC
		dynsym.Push(0);
		AppendU16(dynsym, 0); // SHN_UNDEF
		AppendU64(dynsym, 0);
		AppendU64(dynsym, 0);
	}

	ehs::Vector<ehs::Byte> rela;
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		AppendU64(rela, dataVA + gotBase + (3 + i) * 8);
		ehs::UInt_64 info = ((i + 1) << 32) | ElfJumpSlotReloc(aarch64);
		AppendU64(rela, info);
		AppendU64(rela, 0);
	}

	const char *interp = aarch64 ? "/lib/ld-linux-aarch64.so.1" : "/lib64/ld-linux-x86-64.so.2";
	ehs::UInt_32 interpLen = 0;
	while (interp[interpLen])
		++interpLen;
	++interpLen; // NUL

	constexpr ehs::UInt_32 phNum = 5;
	constexpr ehs::UInt_64 ehdrSize = 64;
	constexpr ehs::UInt_64 phdrSize = 56;
	ehs::UInt_64 phoff = ehdrSize;
	ehs::UInt_64 interpOff = phoff + phNum * phdrSize;
	ehs::UInt_64 textFile = 0x1000;
	ehs::UInt_64 dataFile = AlignUp64(textFile + text.Size(), 0x1000);
	if (dataFile < textFile + 0x1000)
		dataFile = textFile + 0x1000;

	// Place dynsym, dynstr, rela, dynamic after user+got data in file (same VA region as data)
	ehs::UInt_64 dynsymOffFile = dataFile + data.Size();
	ehs::UInt_64 dynstrOffFile = dynsymOffFile + dynsym.Size();
	ehs::UInt_64 relaOffFile = dynstrOffFile + dynstr.Size();
	ehs::UInt_64 dynamicOffFile = AlignUp64(relaOffFile + rela.Size(), 8);

	ehs::UInt_64 dynsymVA = dataVA + (dynsymOffFile - dataFile);
	ehs::UInt_64 dynstrVA = dataVA + (dynstrOffFile - dataFile);
	ehs::UInt_64 relaVA = dataVA + (relaOffFile - dataFile);
	ehs::UInt_64 dynamicVA = dataVA + (dynamicOffFile - dataFile);
	ehs::UInt_64 gotVA = dataVA + gotBase;

	// Patch got[0] = _DYNAMIC
	for (ehs::UInt_32 b = 0; b < 8; ++b)
		data[gotBase + b] = (ehs::Byte)((dynamicVA >> (8 * b)) & 0xFF);

	ehs::Vector<ehs::Byte> dynamic;
	auto dt = [&](ehs::UInt_64 tag, ehs::UInt_64 val)
	{
		AppendU64(dynamic, tag);
		AppendU64(dynamic, val);
	};

	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		dt(1, neededOff[d]); // DT_NEEDED
	dt(5, dynstrVA); // DT_STRTAB
	dt(10, dynstr.Size()); // DT_STRSZ
	dt(6, dynsymVA); // DT_SYMTAB
	dt(11, 24); // DT_SYMENT
	dt(3, gotVA); // DT_PLTGOT
	dt(2, rela.Size()); // DT_PLTRELSZ
	dt(20, 7); // DT_PLTREL = DT_RELA
	dt(23, relaVA); // DT_JMPREL
	dt(7, relaVA); // DT_RELA
	dt(8, rela.Size()); // DT_RELASZ
	dt(9, 24); // DT_RELAENT
	dt(0x1d, runpathOff); // DT_RUNPATH → "$ORIGIN/lib"
	dt(30, 8); // DT_FLAGS = DF_BIND_NOW (bit 3) — use FLAGS_1
	dt(0x6ffffffb, 1); // DT_FLAGS_1 = DF_1_NOW
	dt(0, 0); // DT_NULL

	ehs::UInt_64 fileSize = dynamicOffFile + dynamic.Size();
	ehs::UInt_64 shoff = AlignUp64(fileSize, 8);

	// Minimal section headers not strictly required for loading; skip for loader simplicity.
	ehs::Vector<ehs::Byte> file;
	file.Resize(fileSize);
	for (ehs::UInt_64 i = 0; i < file.Size(); ++i)
		file[i] = 0;

	auto pokeU16 = [&](ehs::UInt_64 at, ehs::UInt_16 v)
	{
		file[at] = (ehs::Byte)(v & 0xFF);
		file[at + 1] = (ehs::Byte)((v >> 8) & 0xFF);
	};
	auto pokeU32 = [&](ehs::UInt_64 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			file[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto pokeU64 = [&](ehs::UInt_64 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			file[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	// ELF header
	file[0] = 0x7F; file[1] = 'E'; file[2] = 'L'; file[3] = 'F';
	file[4] = 2; file[5] = 1; file[6] = 1;
	pokeU16(16, 2); // ET_EXEC
	ehs::UInt_16 elfMachine = (compiler.GetArchitecture() && compiler.GetArchitecture()->GetElfMachine())
		? compiler.GetArchitecture()->GetElfMachine() : 0x3E;
	pokeU16(18, elfMachine);
	pokeU32(20, 1);
	pokeU64(24, textVA); // entry
	pokeU64(32, phoff);
	pokeU64(40, 0); // no section headers
	pokeU32(48, 0);
	pokeU16(52, 64);
	pokeU16(54, 56);
	pokeU16(56, phNum);
	pokeU16(58, 64);
	pokeU16(60, 0);
	pokeU16(62, 0);

	auto writePhdr = [&](ehs::UInt_64 at, ehs::UInt_32 type, ehs::UInt_32 flags, ehs::UInt_64 off,
		ehs::UInt_64 va, ehs::UInt_64 filesz, ehs::UInt_64 memsz, ehs::UInt_64 align)
	{
		pokeU32(at + 0, type);
		pokeU32(at + 4, flags);
		pokeU64(at + 8, off);
		pokeU64(at + 16, va);
		pokeU64(at + 24, va);
		pokeU64(at + 32, filesz);
		pokeU64(at + 40, memsz);
		pokeU64(at + 48, align);
	};

	// PT_PHDR
	writePhdr(phoff + 0 * 56, 6, 4, phoff, 0x400000 + phoff, phNum * 56, phNum * 56, 8);
	// PT_INTERP
	writePhdr(phoff + 1 * 56, 3, 4, interpOff, 0x400000 + interpOff, interpLen, interpLen, 1);
	// PT_LOAD headers+interp (R)
	writePhdr(phoff + 2 * 56, 1, 4, 0, 0x400000, textFile, textFile, 0x1000);
	// PT_LOAD text (R+E)
	writePhdr(phoff + 3 * 56, 1, 5, textFile, textVA, text.Size(), text.Size(), 0x1000);
	// PT_LOAD data+got+dynamic (R+W)
	ehs::UInt_64 dataSegFilesz = (dynamicOffFile + dynamic.Size()) - dataFile;
	writePhdr(phoff + 4 * 56, 1, 6, dataFile, dataVA, dataSegFilesz, dataSegFilesz, 0x1000);

	// Need PT_DYNAMIC - expand to 6 phdrs. Rebuild with 6.
	// Simpler: put DYNAMIC as 6th - fix phNum. Recreate file header phnum=6.
	// For now embed DYNAMIC inside RW LOAD; add 6th phdr by rewriting.

	// Actually we declared phNum=5. Add PT_DYNAMIC by changing approach:
	// Use phNum=6 and rewrite. Easiest fix: increase and rewrite phdrs.

	(void)shoff;

	// Rewrite with 6 program headers
	const ehs::UInt_32 phNum6 = 6;
	interpOff = ehdrSize + phNum6 * phdrSize;
	file.Resize(fileSize < interpOff + interpLen ? interpOff + interpLen + fileSize : fileSize);
	// Recalculate is messy — build fresh.

	ehs::Vector<ehs::Byte> out;
	ehs::UInt_64 outInterp = ehdrSize + phNum6 * phdrSize;
	ehs::UInt_64 outText = 0x1000;
	ehs::UInt_64 outData = AlignUp64(outText + text.Size(), 0x1000);
	if (outData < outText + 0x1000)
		outData = outText + 0x1000;

	ehs::UInt_64 outDynsym = outData + data.Size();
	ehs::UInt_64 outDynstr = outDynsym + dynsym.Size();
	ehs::UInt_64 outRela = outDynstr + dynstr.Size();
	ehs::UInt_64 outDynamic = AlignUp64(outRela + rela.Size(), 8);
	ehs::UInt_64 outEnd = outDynamic + dynamic.Size();

	// Recompute VAs for dyn* based on outData
	dynsymVA = dataVA + (outDynsym - outData);
	dynstrVA = dataVA + (outDynstr - outData);
	relaVA = dataVA + (outRela - outData);
	dynamicVA = dataVA + (outDynamic - outData);

	// Rebuild dynamic with correct VAs
	dynamic.Clear();
	auto dt2 = [&](ehs::UInt_64 tag, ehs::UInt_64 val)
	{
		AppendU64(dynamic, tag);
		AppendU64(dynamic, val);
	};
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		dt2(1, neededOff[d]);
	dt2(5, dynstrVA);
	dt2(10, dynstr.Size());
	dt2(6, dynsymVA);
	dt2(11, 24);
	dt2(3, gotVA);
	dt2(2, rela.Size());
	dt2(20, 7);
	dt2(23, relaVA);
	dt2(7, relaVA);
	dt2(8, rela.Size());
	dt2(9, 24);
	dt2(0x1d, runpathOff); // DT_RUNPATH
	dt2(0x6ffffffb, 1);
	dt2(0, 0);

	outEnd = outDynamic + dynamic.Size();

	DwarfSections dwarf;
	bool haveDwarf = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarf)
		dwarf = compiler.GetDebugInfo().EmitDwarf4(textVA,
			compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64());

	ehs::UInt_64 dbgAbbrevOff = AlignUp64(outEnd, 8);
	ehs::UInt_64 dbgInfoOff = dbgAbbrevOff + (haveDwarf ? dwarf.abbrev.Size() : 0);
	ehs::UInt_64 dbgStrOff = dbgInfoOff + (haveDwarf ? dwarf.info.Size() : 0);
	ehs::UInt_64 dbgLineOff = dbgStrOff + (haveDwarf ? dwarf.str.Size() : 0);
	ehs::UInt_64 shstrOff = AlignUp64(dbgLineOff + (haveDwarf ? dwarf.line.Size() : 0), 8);

	// Minimal .shstrtab: null + named sections used by Studio's DWARF reader / readelf.
	ehs::Vector<ehs::Byte> shstr;
	shstr.Push(0);
	auto shName = [&](const char *s) -> ehs::UInt_32
	{
		ehs::UInt_32 off = (ehs::UInt_32)shstr.Size();
		while (*s)
			shstr.Push((ehs::Byte)*s++);
		shstr.Push(0);
		return off;
	};
	ehs::UInt_32 nText = shName(".text");
	ehs::UInt_32 nData = shName(".data");
	ehs::UInt_32 nDynstr = shName(".dynstr");
	ehs::UInt_32 nDynsym = shName(".dynsym");
	ehs::UInt_32 nDynamic = shName(".dynamic");
	ehs::UInt_32 nShstr = shName(".shstrtab");
	ehs::UInt_32 nAbbrev = haveDwarf ? shName(".debug_abbrev") : 0;
	ehs::UInt_32 nInfo = haveDwarf ? shName(".debug_info") : 0;
	ehs::UInt_32 nDstr = haveDwarf ? shName(".debug_str") : 0;
	ehs::UInt_32 nLine = haveDwarf ? shName(".debug_line") : 0;

	ehs::UInt_16 shnum = haveDwarf ? 11 : 7; // null + text/data/dynstr/dynsym/dynamic/shstrtab [+4 debug]
	ehs::UInt_64 shdrOff = AlignUp64(shstrOff + shstr.Size(), 8);
	ehs::UInt_64 fileEnd = shdrOff + (ehs::UInt_64)shnum * 64;

	out.Resize(fileEnd);
	for (ehs::UInt_64 i = 0; i < out.Size(); ++i)
		out[i] = 0;

	auto poke16 = [&](ehs::UInt_64 at, ehs::UInt_16 v)
	{
		out[at] = (ehs::Byte)(v & 0xFF);
		out[at + 1] = (ehs::Byte)((v >> 8) & 0xFF);
	};
	auto poke32 = [&](ehs::UInt_64 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto poke64 = [&](ehs::UInt_64 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	out[0] = 0x7F; out[1] = 'E'; out[2] = 'L'; out[3] = 'F';
	out[4] = 2; out[5] = 1; out[6] = 1;
	poke16(16, 2);
	poke16(18, elfMachine);
	poke32(20, 1);
	poke64(24, textVA);
	poke64(32, ehdrSize);
	poke64(40, shdrOff);
	poke32(48, 0);
	poke16(52, 64);
	poke16(54, 56);
	poke16(56, phNum6);
	poke16(58, 64);
	poke16(60, shnum);
	poke16(62, 6); // .shstrtab index (see shdr layout below)

	auto ph = [&](ehs::UInt_32 idx, ehs::UInt_32 type, ehs::UInt_32 flags, ehs::UInt_64 off,
		ehs::UInt_64 va, ehs::UInt_64 filesz, ehs::UInt_64 memsz, ehs::UInt_64 align)
	{
		ehs::UInt_64 at = ehdrSize + idx * 56;
		poke32(at + 0, type);
		poke32(at + 4, flags);
		poke64(at + 8, off);
		poke64(at + 16, va);
		poke64(at + 24, va);
		poke64(at + 32, filesz);
		poke64(at + 40, memsz);
		poke64(at + 48, align);
	};

	ph(0, 6, 4, ehdrSize, 0x400040, phNum6 * 56, phNum6 * 56, 8);
	ph(1, 3, 4, outInterp, 0x400000 + outInterp, interpLen, interpLen, 1);
	ph(2, 1, 4, 0, 0x400000, outText, outText, 0x1000);
	ph(3, 1, 5, outText, textVA, text.Size(), text.Size(), 0x1000);
	ph(4, 1, 6, outData, dataVA, outEnd - outData, outEnd - outData, 0x1000);
	ph(5, 2, 6, outDynamic, dynamicVA, dynamic.Size(), dynamic.Size(), 8);

	for (ehs::UInt_32 i = 0; i < interpLen; ++i)
		out[outInterp + i] = (ehs::Byte)interp[i];

	for (ehs::UInt_32 b = 0; b < 8; ++b)
		data[gotBase + b] = (ehs::Byte)((dynamicVA >> (8 * b)) & 0xFF);

	for (ehs::UInt_64 i = 0; i < text.Size(); ++i)
		out[outText + i] = text[i];
	for (ehs::UInt_64 i = 0; i < data.Size(); ++i)
		out[outData + i] = data[i];
	for (ehs::UInt_64 i = 0; i < dynsym.Size(); ++i)
		out[outDynsym + i] = dynsym[i];
	for (ehs::UInt_64 i = 0; i < dynstr.Size(); ++i)
		out[outDynstr + i] = dynstr[i];
	for (ehs::UInt_64 i = 0; i < rela.Size(); ++i)
		out[outRela + i] = rela[i];
	for (ehs::UInt_64 i = 0; i < dynamic.Size(); ++i)
		out[outDynamic + i] = dynamic[i];

	if (haveDwarf)
	{
		for (ehs::UInt_64 i = 0; i < dwarf.abbrev.Size(); ++i)
			out[dbgAbbrevOff + i] = dwarf.abbrev[i];
		for (ehs::UInt_64 i = 0; i < dwarf.info.Size(); ++i)
			out[dbgInfoOff + i] = dwarf.info[i];
		for (ehs::UInt_64 i = 0; i < dwarf.str.Size(); ++i)
			out[dbgStrOff + i] = dwarf.str[i];
		for (ehs::UInt_64 i = 0; i < dwarf.line.Size(); ++i)
			out[dbgLineOff + i] = dwarf.line[i];
	}
	for (ehs::UInt_64 i = 0; i < shstr.Size(); ++i)
		out[shstrOff + i] = shstr[i];

	// Write ELF64 section headers via raw pointer (avoid Vector[] edge cases at high offsets).
	ehs::Byte *base = out.Size() ? &out[0] : nullptr;
	auto w32 = [&](ehs::UInt_64 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			base[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto w64 = [&](ehs::UInt_64 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			base[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto shdr = [&](ehs::UInt_16 idx, ehs::UInt_32 nameOff, ehs::UInt_32 type, ehs::UInt_64 flags,
		ehs::UInt_64 addr, ehs::UInt_64 offset, ehs::UInt_64 sectSize, ehs::UInt_32 link,
		ehs::UInt_32 shInfo, ehs::UInt_64 align, ehs::UInt_64 entsize)
	{
		ehs::UInt_64 at = shdrOff + (ehs::UInt_64)idx * 64ull;
		w32(at + 0, nameOff);
		w32(at + 4, type);
		w64(at + 8, flags);
		w64(at + 16, addr);
		w64(at + 24, offset);
		w64(at + 32, sectSize);
		w32(at + 40, link);
		w32(at + 44, shInfo);
		w64(at + 48, align);
		w64(at + 56, entsize);
	};

	shdr(0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0);
	shdr(1, nText, 1, 6, textVA, outText, text.Size(), 0, 0, 16, 0);
	shdr(2, nData, 1, 3, dataVA, outData, data.Size(), 0, 0, 8, 0);
	shdr(3, nDynstr, 3, 2, dynstrVA, outDynstr, dynstr.Size(), 0, 0, 1, 0);
	shdr(4, nDynsym, 11, 2, dynsymVA, outDynsym, dynsym.Size(), 3, 1, 8, 24);
	shdr(5, nDynamic, 6, 3, dynamicVA, outDynamic, dynamic.Size(), 3, 0, 8, 16);
	shdr(6, nShstr, 3, 0, 0, shstrOff, shstr.Size(), 0, 0, 1, 0);
	if (haveDwarf)
	{
		shdr(7, nAbbrev, 1, 0, 0, dbgAbbrevOff, dwarf.abbrev.Size(), 0, 0, 1, 0);
		shdr(8, nInfo, 1, 0, 0, dbgInfoOff, dwarf.info.Size(), 0, 0, 1, 0);
		shdr(9, nDstr, 1, 0, 0, dbgStrOff, dwarf.str.Size(), 0, 0, 1, 0);
		shdr(10, nLine, 1, 0, 0, dbgLineOff, dwarf.line.Size(), 0, 0, 1, 0);
	}

	ehs::File f(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	f.Write(out.Size() ? &out[0] : nullptr, out.Size());
	f.Release();
	return true;
}

/* Mach-O segname/sectname fields are 16 bytes and must be zero-padded.
   Reading past the terminating NUL pulls in adjacent string literals, and
   DWARF consumers compare the whole 16-byte name. */
static void WriteMachName16(ehs::Byte *dst, const char *name)
{
	ehs::UInt_32 i = 0;
	while (i < 16 && name && name[i])
	{
		dst[i] = (ehs::Byte)name[i];
		++i;
	}
	while (i < 16)
	{
		dst[i] = 0;
		++i;
	}
}

bool Linker::LinkMachO64(const Compiler &compiler, const ehs::Str_8 &path)
{
	const Section *textSect = compiler.GetSection(".text");
	if (!textSect || !textSect->Size())
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> linkedSymbols;
	ehs::Array<Symbol> importSyms;
	ehs::UInt_64 mainTextBase = 0;
	ehs::Vector<ehs::UInt_64> libTextBases;
	CollectImage(compiler, text, data, linkedSymbols, importSyms, mainTextBase, libTextBases);

	ehs::Array<ehs::Str_8> libNames;
	ehs::Array<ehs::Array<ehs::UInt_64>> libIndices;
	GroupByLibrary(importSyms, libNames, libIndices);

	// Mach-O prefers linked image at 0x100000000. __DATA must sit after __TEXT;
	// a fixed data VA of imageBase+0x2000 overlaps any program larger than one page.
	constexpr ehs::UInt_64 imageBase = 0x100000000ull;
	const bool aarch64 = ArchIsAArch64(compiler);
	const ehs::UInt_32 machPage = aarch64 ? 0x4000u : 0x1000u;
	ehs::UInt_32 sizeofcmdsEarly = 72 + (72 + 80) + (72 + 80) + 72; // PAGEZERO, TEXT, DATA, LINKEDIT
	const bool haveDwarfEarly = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarfEarly)
		sizeofcmdsEarly += 72 + 80 * 4;
	{
		const char *dy = "/usr/lib/dyld";
		ehs::UInt_32 dyLen = 0;
		while (dy[dyLen])
			++dyLen;
		sizeofcmdsEarly += AlignUp32(12 + dyLen + 1, 8);
		sizeofcmdsEarly += 48 + 24;
		const char *rp = "@loader_path";
		ehs::UInt_32 rpLen = 0;
		while (rp[rpLen])
			++rpLen;
		sizeofcmdsEarly += AlignUp32(12 + rpLen + 1, 8);
		for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		{
			ehs::Str_8 loadName = MachDylibLoadName(libNames[d]);
			sizeofcmdsEarly += AlignUp32(24 + (ehs::UInt_32)loadName.Size() + 1, 8);
		}
	}
	ehs::UInt_32 textFileOffEarly = AlignUp32(32 + sizeofcmdsEarly, machPage);
	ehs::UInt_64 textVA = imageBase + textFileOffEarly;

	ehs::UInt_64 gotOff = AlignUp64(data.Size(), 8);
	while (data.Size() < gotOff)
		data.Push(0);
	ehs::UInt_64 gotBase = data.Size();
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
		AppendU64(data, 0);

	const ehs::UInt_64 stubBytes = importSyms.Size() * ImportThunkSize(aarch64);
	ehs::UInt_64 dataVA = AlignUp64(textVA + text.Size() + stubBytes, machPage);
	ehs::Vector<ehs::UInt_64> stubOff;
	stubOff.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		stubOff[i] = text.Size();
		EmitImportThunk(text, aarch64);
		ehs::UInt_64 stubVA = textVA + stubOff[i];
		ehs::UInt_64 slotVA = dataVA + gotBase + i * 8;
		PatchImportThunk(text, stubOff[i], stubVA, slotVA, aarch64);

		Symbol thunk = importSyms[i];
		thunk.SetExternal(false);
		thunk.SetParentName(ehs::Str_8());
		thunk.SetAddress(ImportTarget(thunk, stubOff[i], gotBase + i * 8));
		linkedSymbols.Push((Symbol &&)thunk);
	}

	bool resolved = ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
		resolved = ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64) && resolved;
	if (!resolved)
		return false;
	if (aarch64)
	{
		RewriteA64AbsLoads(text, data, mainTextBase, *compiler.GetRelocs(), linkedSymbols,
			textVA, dataVA, nullptr, nullptr);
		for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
			RewriteA64AbsLoads(text, data, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols,
				textVA, dataVA, nullptr, nullptr);
	}
	else
	{
		RewriteX64AbsToLea(text, mainTextBase, *compiler.GetRelocs(), textVA);
		for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
			RewriteX64AbsToLea(text, libTextBases[li], (*libraries)[li].GetRelocs(), textVA);
	}

	ehs::Vector<ehs::UInt_64> rebaseOffs;
	// Code fills pointers in .data at run time, so only the aarch64 slots hold addresses here.
	if (aarch64)
	{
		ehs::UInt_64 slotBegin = AlignUp64(gotBase + importSyms.Size() * 8, 8);
		CollectAlignedImagePointers(data, slotBegin, data.Size(), imageBase,
			dataVA + AlignUp64(data.Size(), machPage), rebaseOffs);
	}
	ehs::Vector<ehs::Byte> rebase = BuildMachRebase(rebaseOffs, 2);

	// Build dyld bind opcodes (BIND_OPCODE_SET_DYLIB_ORDINAL_IMM, SET_SYMBOL_TRAILING, DO_BIND, DONE)
	ehs::Vector<ehs::Byte> bind;
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		ehs::UInt_8 ord = (ehs::UInt_8)(d + 1); // 1-based
		if (ord <= 15)
			bind.Push((ehs::Byte)(0x10 | ord)); // SET_DYLIB_ORDINAL_IMM
		else
		{
			bind.Push(0x20); // SET_DYLIB_ORDINAL_ULEB
			bind.Push(ord);
		}

		for (ehs::UInt_64 n = 0; n < libIndices[d].Size(); ++n)
		{
			ehs::UInt_64 idx = libIndices[d][n];
			bind.Push(0x40); // SET_SYMBOL_TRAILING_FLAGS_IMM
			PushMachBindName(bind, importSyms[idx].GetName());
			bind.Push(0x51); // SET_TYPE_IMM | BIND_TYPE_POINTER

			// SET_SEGMENT_AND_OFFSET_ULEB | __DATA (segment 2 after PAGEZERO/TEXT)
			bind.Push(0x72);
			ehs::UInt_64 off = gotBase + idx * 8;
			// uleb128
			do
			{
				ehs::UInt_8 byte = (ehs::UInt_8)(off & 0x7F);
				off >>= 7;
				if (off)
					byte |= 0x80;
				bind.Push(byte);
			} while (off);

			bind.Push(0x90); // DO_BIND
		}
	}
	bind.Push(0x00); // DONE

	// Symbol strings for LC_SYMTAB (optional for dyld bind-only)
	ehs::Vector<ehs::Byte> strtab;
	strtab.Push(0);

	const char *dylinker = "/usr/lib/dyld";
	ehs::UInt_32 dylinkerLen = 0;
	while (dylinker[dylinkerLen])
		++dylinkerLen;

	// Load commands sizing
	ehs::UInt_32 ncmds = 0;
	ehs::UInt_32 sizeofcmds = 0;

	// We'll assemble header + commands then write segments.
	// LC_SEGMENT_64 __TEXT, LC_SEGMENT_64 __DATA, LC_SYMTAB, LC_DYSYMTAB,
	// LC_LOAD_DYLINKER, LC_LOAD_DYLIB * N, LC_DYLD_INFO_ONLY, LC_MAIN

	ehs::UInt_32 cmdSegText = 72 + 80;
	ehs::UInt_32 cmdSegData = 72 + 80;
	ehs::UInt_32 cmdDylinker = AlignUp32(12 + dylinkerLen + 1, 8);
	ehs::UInt_32 cmdMain = 24;
	ehs::UInt_32 cmdDyldInfo = 48;
	const char *rpath = "@loader_path";
	ehs::UInt_32 rpathLen = 0;
	while (rpath[rpathLen])
		++rpathLen;
	ehs::UInt_32 cmdRpath = AlignUp32(12 + rpathLen + 1, 8);

	ehs::Vector<ehs::UInt_32> cmdDylibSize;
	cmdDylibSize.Resize(libNames.Size());
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		ehs::Str_8 loadName = MachDylibLoadName(libNames[d]);
		ehs::UInt_32 nameLen = (ehs::UInt_32)loadName.Size() + 1;
		cmdDylibSize[d] = AlignUp32(24 + nameLen, 8);
	}

	ehs::UInt_32 cmdSegZero = 72;
	ehs::UInt_32 cmdSegLink = 72;
	ncmds = 4 + 1 + (ehs::UInt_32)libNames.Size() + 1 + 1 + 1;
	sizeofcmds = cmdSegZero + cmdSegText + cmdSegData + cmdSegLink + cmdDylinker + cmdDyldInfo + cmdMain + cmdRpath;
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		sizeofcmds += cmdDylibSize[d];
	DwarfSections dwarf;
	const bool haveDwarf = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarf)
	{
		dwarf = compiler.GetDebugInfo().EmitDwarf4(textVA,
			compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64());
		ncmds += 1;
		sizeofcmds += 72 + 80 * 4;
	}

	ehs::UInt_32 headerSize = 32 + sizeofcmds; // mach_header_64
	ehs::UInt_32 textFileOff = AlignUp32(headerSize, machPage);
	ehs::UInt_32 dataFileOff = AlignUp32(textFileOff + (ehs::UInt_32)text.Size(), machPage);
	ehs::UInt_32 dataFileSize = AlignUp32(data.Size() ? (ehs::UInt_32)data.Size() : 1, machPage);
	ehs::UInt_32 dwarfFileOff = dataFileOff + dataFileSize;
	ehs::UInt_32 dwarfAbbrevOff = dwarfFileOff;
	ehs::UInt_32 dwarfInfoOff = dwarfAbbrevOff + (ehs::UInt_32)dwarf.abbrev.Size();
	ehs::UInt_32 dwarfStrOff = dwarfInfoOff + (ehs::UInt_32)dwarf.info.Size();
	ehs::UInt_32 dwarfLineOff = dwarfStrOff + (ehs::UInt_32)dwarf.str.Size();
	ehs::UInt_32 dwarfEnd = dwarfLineOff + (ehs::UInt_32)dwarf.line.Size();
	ehs::UInt_32 linkeditFileOff = AlignUp32(haveDwarf ? dwarfEnd : (dataFileOff + dataFileSize), machPage);
	ehs::UInt_32 rebaseFileOff = linkeditFileOff;
	ehs::UInt_32 bindFileOff = rebaseFileOff + (ehs::UInt_32)rebase.Size();
	ehs::UInt_32 linkeditEnd = bindFileOff + (ehs::UInt_32)bind.Size();
	ehs::UInt_32 fileEnd = AlignUp32(linkeditEnd ? linkeditEnd : linkeditFileOff + 1, machPage);

	ehs::Vector<ehs::Byte> out;
	out.Resize(fileEnd);
	for (ehs::UInt_64 i = 0; i < out.Size(); ++i)
		out[i] = 0;

	auto poke32 = [&](ehs::UInt_32 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto poke64 = [&](ehs::UInt_32 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	// mach_header_64
	poke32(0, 0xFEEDFACF);
	ehs::UInt_32 cpuType = (compiler.GetArchitecture() && compiler.GetArchitecture()->GetMachCpuType())
		? compiler.GetArchitecture()->GetMachCpuType() : 0x01000007;
	ehs::UInt_32 cpuSub = (compiler.GetArchitecture())
		? compiler.GetArchitecture()->GetMachCpuSubtype() : 0x80000003;
	if (!cpuSub && cpuType == 0x01000007) cpuSub = 0x80000003;
	poke32(4, cpuType);
	poke32(8, cpuSub);
	poke32(12, 2); // MH_EXECUTE
	poke32(16, ncmds);
	poke32(20, sizeofcmds);
	poke32(24, 0x00200085); // NOUNDEFS DYLDLINK TWOLEVEL PIE
	poke32(28, 0);

	ehs::UInt_32 cmdAt = 32;

	ehs::UInt_64 textVmsize = dataFileOff;
	ehs::UInt_64 dataVmsize = dataFileSize;
	ehs::UInt_64 linkeditFileSize = fileEnd - linkeditFileOff;
	ehs::UInt_64 linkeditVA = dataVA + dataVmsize;
	cmdAt = 32;

	// __PAGEZERO
	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, 72);
	WriteMachName16(&out[cmdAt + 8], "__PAGEZERO");
	poke64(cmdAt + 24, 0);
	poke64(cmdAt + 32, imageBase);
	poke64(cmdAt + 40, 0);
	poke64(cmdAt + 48, 0);
	poke32(cmdAt + 56, 0);
	poke32(cmdAt + 60, 0);
	poke32(cmdAt + 64, 0);
	poke32(cmdAt + 68, 0);
	cmdAt += 72;

	// __TEXT: from imageBase, includes header pages through text
	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, 72 + 80);
	const char *tseg = "__TEXT";
	WriteMachName16(&out[cmdAt + 8], tseg);
	poke64(cmdAt + 24, imageBase);
	poke64(cmdAt + 32, textVmsize);
	poke64(cmdAt + 40, 0);
	poke64(cmdAt + 48, dataFileOff);
	poke32(cmdAt + 56, 5);
	poke32(cmdAt + 60, 5);
	poke32(cmdAt + 64, 1);
	poke32(cmdAt + 68, 0);
	ehs::UInt_32 s = cmdAt + 72;
	const char *tsect = "__text";
	WriteMachName16(&out[s], tsect);
	WriteMachName16(&out[s + 16], tseg);
	poke64(s + 32, textVA);
	poke64(s + 40, text.Size());
	poke32(s + 48, textFileOff);
	poke32(s + 52, 4);
	poke32(s + 64, 0x80000400);
	cmdAt += 152;

	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, 72 + 80);
	const char *dseg = "__DATA";
	WriteMachName16(&out[cmdAt + 8], dseg);
	poke64(cmdAt + 24, dataVA);
	poke64(cmdAt + 32, dataVmsize);
	poke64(cmdAt + 40, dataFileOff);
	poke64(cmdAt + 48, dataFileSize);
	poke32(cmdAt + 56, 3);
	poke32(cmdAt + 60, 3);
	poke32(cmdAt + 64, 1);
	s = cmdAt + 72;
	const char *dsect = "__data";
	WriteMachName16(&out[s], dsect);
	WriteMachName16(&out[s + 16], dseg);
	poke64(s + 32, dataVA);
	poke64(s + 40, data.Size());
	poke32(s + 48, dataFileOff);
	poke32(s + 52, 3);
	poke32(s + 64, 0);
	cmdAt += 152;

	// __LINKEDIT must be last so codesign can append a signature.
	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, 72);
	WriteMachName16(&out[cmdAt + 8], "__LINKEDIT");
	poke64(cmdAt + 24, linkeditVA);
	poke64(cmdAt + 32, AlignUp64(linkeditFileSize, machPage));
	poke64(cmdAt + 40, linkeditFileOff);
	poke64(cmdAt + 48, linkeditFileSize);
	poke32(cmdAt + 56, 1);
	poke32(cmdAt + 60, 1);
	poke32(cmdAt + 64, 0);
	poke32(cmdAt + 68, 0);
	cmdAt += 72;

	// LC_LOAD_DYLINKER
	poke32(cmdAt, 0xE);
	poke32(cmdAt + 4, cmdDylinker);
	poke32(cmdAt + 8, 12);
	for (ehs::UInt_32 i = 0; i < dylinkerLen; ++i)
		out[cmdAt + 12 + i] = (ehs::Byte)dylinker[i];
	cmdAt += cmdDylinker;

	// LC_LOAD_DYLIB
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		poke32(cmdAt, 0xC);
		poke32(cmdAt + 4, cmdDylibSize[d]);
		poke32(cmdAt + 8, 24);
		poke32(cmdAt + 12, 0);
		poke32(cmdAt + 16, 0x10000);
		poke32(cmdAt + 20, 0x10000);
		ehs::Str_8 name = MachDylibLoadName(libNames[d]);
		for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
			out[cmdAt + 24 + i] = (ehs::Byte)name[i];
		cmdAt += cmdDylibSize[d];
	}

	// LC_RPATH
	poke32(cmdAt, 0x8000001C);
	poke32(cmdAt + 4, cmdRpath);
	poke32(cmdAt + 8, 12);
	for (ehs::UInt_32 i = 0; i < rpathLen; ++i)
		out[cmdAt + 12 + i] = (ehs::Byte)rpath[i];
	cmdAt += cmdRpath;

	// LC_DYLD_INFO_ONLY
	poke32(cmdAt, 0x80000022);
	poke32(cmdAt + 4, 48);
	poke32(cmdAt + 8, rebase.Size() ? rebaseFileOff : 0);
	poke32(cmdAt + 12, (ehs::UInt_32)rebase.Size());
	poke32(cmdAt + 16, bindFileOff);
	poke32(cmdAt + 20, (ehs::UInt_32)bind.Size());
	poke32(cmdAt + 24, 0); poke32(cmdAt + 28, 0); // weak
	poke32(cmdAt + 32, 0); poke32(cmdAt + 36, 0); // lazy
	poke32(cmdAt + 40, 0); poke32(cmdAt + 44, 0); // export
	cmdAt += 48;

	// LC_MAIN
	poke32(cmdAt, 0x80000028);
	poke32(cmdAt + 4, 24);
	poke64(cmdAt + 8, textFileOff); // entryoff from start of __TEXT file — should be offset of entry in binary
	// entryoff is file offset of entry point relative to start of file... actually relative to mach-o header start = textFileOff + 0 for _start at text begin
	poke64(cmdAt + 8, textFileOff);
	poke64(cmdAt + 16, 0);
	cmdAt += 24;

	if (haveDwarf)
	{
		auto pokeName = [&](ehs::UInt_32 at, const char *name)
		{
			WriteMachName16(&out[at], name);
		};
		const ehs::UInt_32 dwarfCmd = 72 + 80 * 4;
		poke32(cmdAt, 0x19);
		poke32(cmdAt + 4, dwarfCmd);
		pokeName(cmdAt + 8, "__DWARF");
		poke64(cmdAt + 24, 0);
		poke64(cmdAt + 32, 0);
		poke64(cmdAt + 40, dwarfFileOff);
		poke64(cmdAt + 48, dwarfEnd - dwarfFileOff);
		poke32(cmdAt + 56, 0);
		poke32(cmdAt + 60, 0);
		poke32(cmdAt + 64, 4);
		poke32(cmdAt + 68, 0);
		const char *dbgNames[4] = {"__debug_abbrev", "__debug_info", "__debug_str", "__debug_line"};
		ehs::UInt_32 dbgOffs[4] = {dwarfAbbrevOff, dwarfInfoOff, dwarfStrOff, dwarfLineOff};
		ehs::UInt_32 dbgSizes[4] = {
			(ehs::UInt_32)dwarf.abbrev.Size(), (ehs::UInt_32)dwarf.info.Size(),
			(ehs::UInt_32)dwarf.str.Size(), (ehs::UInt_32)dwarf.line.Size()};
		for (ehs::UInt_32 di = 0; di < 4; ++di)
		{
			ehs::UInt_32 s = cmdAt + 72 + di * 80;
			pokeName(s, dbgNames[di]);
			pokeName(s + 16, "__DWARF");
			poke64(s + 32, 0);
			poke64(s + 40, dbgSizes[di]);
			poke32(s + 48, dbgOffs[di]);
			poke32(s + 52, 0);
			poke32(s + 56, 0);
			poke32(s + 60, 0);
			poke32(s + 64, 0);
		}
		cmdAt += dwarfCmd;
	}

	if (cmdAt != 32 + sizeofcmds)
	{
		// sizeofcmds may mismatch; patch header
		poke32(20, cmdAt - 32);
	}

	for (ehs::UInt_64 i = 0; i < text.Size(); ++i)
		out[textFileOff + i] = text[i];
	for (ehs::UInt_64 i = 0; i < data.Size(); ++i)
		out[dataFileOff + i] = data[i];
	for (ehs::UInt_64 i = 0; i < rebase.Size(); ++i)
		out[rebaseFileOff + i] = rebase[i];
	for (ehs::UInt_64 i = 0; i < bind.Size(); ++i)
		out[bindFileOff + i] = bind[i];
	if (haveDwarf)
	{
		for (ehs::UInt_64 i = 0; i < dwarf.abbrev.Size(); ++i)
			out[dwarfAbbrevOff + i] = dwarf.abbrev[i];
		for (ehs::UInt_64 i = 0; i < dwarf.info.Size(); ++i)
			out[dwarfInfoOff + i] = dwarf.info[i];
		for (ehs::UInt_64 i = 0; i < dwarf.str.Size(); ++i)
			out[dwarfStrOff + i] = dwarf.str[i];
		for (ehs::UInt_64 i = 0; i < dwarf.line.Size(); ++i)
			out[dwarfLineOff + i] = dwarf.line[i];
	}

	ehs::File f(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	f.Write(out.Size() ? &out[0] : nullptr, out.Size());
	f.Release();
	return true;
}

static ehs::UInt_32 ElfHash(const ehs::Str_8 &name)
{
	ehs::UInt_32 h = 0;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
	{
		h = (h << 4) + (ehs::UInt_8)name[i];
		ehs::UInt_32 g = h & 0xF0000000u;
		if (g)
			h ^= g >> 24;
		h &= ~g;
	}
	return h;
}

static ehs::Str_8 SharedBaseName(const ehs::Str_8 &path)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
		if (path[i] == '/' || path[i] == '\\')
			cut = i + 1;
	if (cut >= path.Size())
		return path;
	return ehs::Str_8(&path[cut], path.Size() - cut);
}

static void CollectSharedMetadata(const Compiler &compiler, ArctyxLib &meta)
{
	const ehs::Array<Symbol> *symbols = compiler.GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		const Symbol &sym = (*symbols)[i];
		if (sym.IsExternal() || IsLiteralSymbolName(sym.GetName()))
			continue;
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::VARIABLE &&
			sym.GetType() != SymbolType::CONSTRUCTOR && sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::CLASS &&
			sym.GetType() != SymbolType::STRUCTURE && sym.GetType() != SymbolType::MEMBER &&
			sym.GetType() != SymbolType::METHOD)
			continue;
		meta.AddSymbol(sym);
	}

	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
	{
		if (!(*libraries)[li].GetText().Size())
			continue;
		const ehs::Array<Symbol> &syms = (*libraries)[li].GetSymbols();
		for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
		{
			if (!syms[i].IsExternal() && !IsLiteralSymbolName(syms[i].GetName()))
				meta.AddSymbol(syms[i]);
		}
	}
	meta.SetTemplates(compiler.GetTemplateSource());
}

static bool DeserializeSharedMeta(const ehs::Vector<ehs::Byte> &bytes, ehs::UInt_64 off, ehs::UInt_64 size, ArctyxLib &lib)
{
	if (!size || off + size > bytes.Size())
		return false;
	ehs::Serializer<ehs::UInt_64> in(ehs::Endianness::LE, &bytes[off], size);
	return lib.Deserialize(in);
}

static bool ReadPeSharedMetadata(const ehs::Vector<ehs::Byte> &bytes, ArctyxLib &lib)
{
	if (bytes.Size() < 0x40 || bytes[0] != 'M' || bytes[1] != 'Z')
		return false;
	auto u16 = [&](ehs::UInt_64 at) -> ehs::UInt_16
	{
		return (ehs::UInt_16)(bytes[at] | (bytes[at + 1] << 8));
	};
	auto u32 = [&](ehs::UInt_64 at) -> ehs::UInt_32
	{
		ehs::UInt_32 v = 0;
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			v |= ((ehs::UInt_32)bytes[at + b]) << (8 * b);
		return v;
	};
	ehs::UInt_32 lfanew = u32(0x3C);
	if (lfanew + 24 > bytes.Size() || bytes[lfanew] != 'P' || bytes[lfanew + 1] != 'E')
		return false;
	ehs::UInt_16 sections = u16(lfanew + 6);
	ehs::UInt_16 optSize = u16(lfanew + 20);
	ehs::UInt_32 sec = lfanew + 24 + optSize;
	for (ehs::UInt_16 i = 0; i < sections; ++i)
	{
		ehs::UInt_32 at = sec + (ehs::UInt_32)i * 40;
		if (at + 40 > bytes.Size())
			return false;
		if (bytes[at] == '.' && bytes[at + 1] == 'a' && bytes[at + 2] == 'r' && bytes[at + 3] == 'c' &&
			bytes[at + 4] == 't' && bytes[at + 5] == 'y' && bytes[at + 6] == 'x')
		{
			ehs::UInt_32 rawSize = u32(at + 16);
			ehs::UInt_32 rawPtr = u32(at + 20);
			ehs::UInt_32 virtSize = u32(at + 8);
			ehs::UInt_32 size = virtSize && virtSize < rawSize ? virtSize : rawSize;
			return DeserializeSharedMeta(bytes, rawPtr, size, lib);
		}
	}
	return false;
}

static bool MachNameEq(const ehs::Byte *name, const char *want)
{
	for (ehs::UInt_32 i = 0; i < 16; ++i)
	{
		ehs::Byte a = name[i];
		ehs::Byte b = (ehs::Byte)want[i];
		if (a != b)
			return false;
		if (!b)
			return true;
	}
	return want[16] == 0;
}

static bool ReadMachSharedMetadata(const ehs::Vector<ehs::Byte> &bytes, ArctyxLib &lib)
{
	if (bytes.Size() < 32)
		return false;
	auto u32 = [&](ehs::UInt_64 at) -> ehs::UInt_32
	{
		ehs::UInt_32 v = 0;
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			v |= ((ehs::UInt_32)bytes[at + b]) << (8 * b);
		return v;
	};
	auto u64 = [&](ehs::UInt_64 at) -> ehs::UInt_64
	{
		ehs::UInt_64 v = 0;
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			v |= ((ehs::UInt_64)bytes[at + b]) << (8 * b);
		return v;
	};
	if (u32(0) != 0xFEEDFACF)
		return false;
	ehs::UInt_32 ncmds = u32(16);
	ehs::UInt_32 cmdAt = 32;
	for (ehs::UInt_32 c = 0; c < ncmds; ++c)
	{
		if (cmdAt + 8 > bytes.Size())
			return false;
		ehs::UInt_32 cmd = u32(cmdAt);
		ehs::UInt_32 cmdsize = u32(cmdAt + 4);
		if (cmdsize < 8 || cmdAt + cmdsize > bytes.Size())
			return false;
		if (cmd == 0x19 && cmdsize >= 72)
		{
			ehs::UInt_32 nsects = u32(cmdAt + 64);
			ehs::UInt_32 s = cmdAt + 72;
			for (ehs::UInt_32 i = 0; i < nsects; ++i)
			{
				if (s + 80 > cmdAt + cmdsize)
					return false;
				if (MachNameEq(&bytes[s], "__arctyx"))
				{
					ehs::UInt_64 size = u64(s + 40);
					ehs::UInt_32 off = u32(s + 48);
					return DeserializeSharedMeta(bytes, off, size, lib);
				}
				s += 80;
			}
		}
		cmdAt += cmdsize;
	}
	return false;
}

bool Linker::ReadSharedMetadata(const ehs::Str_8 &path, ArctyxLib &lib)
{
	ehs::File file(path, ehs::Mode::READ, ehs::Disposition::OPEN);
	if (!file.Size())
	{
		file.Release();
		return false;
	}
	ehs::Vector<ehs::Byte> bytes;
	bytes.Resize(file.Size());
	file.Read(&bytes[0], bytes.Size());
	file.Release();

	if (bytes.Size() >= 2 && bytes[0] == 'M' && bytes[1] == 'Z')
		return ReadPeSharedMetadata(bytes, lib);
	if (bytes.Size() >= 4 && bytes[0] == 0xCF && bytes[1] == 0xFA && bytes[2] == 0xED && bytes[3] == 0xFE)
		return ReadMachSharedMetadata(bytes, lib);

	if (bytes.Size() < 64 || bytes[0] != 0x7F || bytes[1] != 'E' || bytes[2] != 'L' || bytes[3] != 'F')
		return false;

	auto u16 = [&](ehs::UInt_64 at) -> ehs::UInt_16
	{
		return (ehs::UInt_16)(bytes[at] | (bytes[at + 1] << 8));
	};
	auto u32 = [&](ehs::UInt_64 at) -> ehs::UInt_32
	{
		ehs::UInt_32 v = 0;
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			v |= ((ehs::UInt_32)bytes[at + b]) << (8 * b);
		return v;
	};
	auto u64 = [&](ehs::UInt_64 at) -> ehs::UInt_64
	{
		ehs::UInt_64 v = 0;
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			v |= ((ehs::UInt_64)bytes[at + b]) << (8 * b);
		return v;
	};

	ehs::UInt_64 shoff = u64(40);
	ehs::UInt_16 shentsize = u16(58);
	ehs::UInt_16 shnum = u16(60);
	ehs::UInt_16 shstrndx = u16(62);
	if (!shoff || shentsize < 64 || shstrndx >= shnum)
		return false;
	if (shoff + (ehs::UInt_64)shnum * shentsize > bytes.Size())
		return false;

	ehs::UInt_64 strOff = u64(shoff + (ehs::UInt_64)shstrndx * shentsize + 24);
	ehs::UInt_64 strSize = u64(shoff + (ehs::UInt_64)shstrndx * shentsize + 32);
	if (strOff + strSize > bytes.Size())
		return false;

	for (ehs::UInt_16 i = 0; i < shnum; ++i)
	{
		ehs::UInt_64 sh = shoff + (ehs::UInt_64)i * shentsize;
		ehs::UInt_32 nameOff = u32(sh);
		if (nameOff + 8 > strSize)
			continue;
		const ehs::Byte *name = &bytes[strOff + nameOff];
		if (!(name[0] == '.' && name[1] == 'a' && name[2] == 'r' && name[3] == 'c' &&
			name[4] == 't' && name[5] == 'y' && name[6] == 'x' && name[7] == 0))
			continue;

		ehs::UInt_64 off = u64(sh + 24);
		ehs::UInt_64 size = u64(sh + 32);
		if (!size || off + size > bytes.Size())
			return false;
		ehs::Serializer<ehs::UInt_64> in(ehs::Endianness::LE, &bytes[off], size);
		return lib.Deserialize(in);
	}
	return false;
}

bool Linker::LinkElf64Shared(const Compiler &compiler, const ehs::Str_8 &path)
{
	const Section *textSect = compiler.GetSection(".text");
	if (!textSect || !textSect->Size())
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> linkedSymbols;
	ehs::Array<Symbol> importSyms;
	ehs::UInt_64 mainTextBase = 0;
	ehs::Vector<ehs::UInt_64> libTextBases;
	CollectImage(compiler, text, data, linkedSymbols, importSyms, mainTextBase, libTextBases);

	constexpr ehs::UInt_64 textVA = 0x1000;
	ehs::UInt_64 gotBase = 0;
	const bool aarch64 = ArchIsAArch64(compiler);
	const ehs::UInt_64 thunkSize = ImportThunkSize(aarch64);

	if (importSyms.Size())
	{
		ehs::UInt_64 gotOff = AlignUp64(data.Size(), 8);
		while (data.Size() < gotOff)
			data.Push(0);
		gotBase = data.Size();
		for (ehs::UInt_64 i = 0; i < 3 + importSyms.Size(); ++i)
			AppendU64(data, 0);
	}

	ehs::UInt_64 pltStart = text.Size();
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		EmitImportThunk(text, aarch64);
		Symbol thunk = importSyms[i];
		thunk.SetExternal(false);
		thunk.SetParentName(ehs::Str_8());
		thunk.SetAddress(ImportTarget(thunk, pltStart + i * thunkSize, gotBase + (3 + i) * 8));
		linkedSymbols.Push((Symbol &&)thunk);
	}

	const ehs::UInt_64 dataVA = AlignUp64(textVA + text.Size(), 0x1000);
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		ehs::UInt_64 thunkVA = textVA + pltStart + i * thunkSize;
		ehs::UInt_64 slotVA = dataVA + gotBase + (3 + i) * 8;
		PatchImportThunk(text, pltStart + i * thunkSize, thunkVA, slotVA, aarch64);
	}

	bool resolved = ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
		resolved = ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64) && resolved;
	if (!resolved)
		return false;

	ehs::Vector<ehs::UInt_64> relOffsets;
	ehs::Vector<ehs::UInt_64> relAddends;
	if (aarch64)
	{
		RewriteA64AbsLoads(text, data, mainTextBase, *compiler.GetRelocs(), linkedSymbols,
			textVA, dataVA, &relOffsets, &relAddends);
		for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
			RewriteA64AbsLoads(text, data, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols,
				textVA, dataVA, &relOffsets, &relAddends);
	}
	else
	{
		auto noteAbs = [&](ehs::UInt_64 unitBase, const ehs::Array<Relocation> &relocs)
		{
			for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
			{
				if (relocs[i].type != RelocType::ABS64)
					continue;
				ehs::UInt_64 at = unitBase + relocs[i].offset;
				if (at + 8 > text.Size())
					continue;
				ehs::UInt_64 value = 0;
				for (ehs::UInt_32 b = 0; b < 8; ++b)
					value |= ((ehs::UInt_64)text[at + b]) << (8 * b);
				relOffsets.Push(textVA + at);
				relAddends.Push(value);
			}
		};
		noteAbs(mainTextBase, *compiler.GetRelocs());
		for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
			noteAbs(libTextBases[li], (*libraries)[li].GetRelocs());
	}

	ehs::Vector<ehs::Byte> dynstr;
	dynstr.Push(0);
	ehs::Str_8 soname = SharedBaseName(path);
	ehs::UInt_32 sonameOff = (ehs::UInt_32)dynstr.Size();
	if (soname.Size())
		dynstr.Push((ehs::Byte *)&soname[0], soname.Size());
	dynstr.Push(0);

	ehs::Array<ehs::Str_8> needed;
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		ehs::Str_8 libName = importSyms[i].GetParentName();
		bool seen = false;
		for (ehs::UInt_64 n = 0; n < needed.Size(); ++n)
			if (needed[n] == libName)
				seen = true;
		if (!seen && libName.Size())
			needed.Push(libName);
	}
	ehs::Vector<ehs::UInt_32> neededOff;
	for (ehs::UInt_64 n = 0; n < needed.Size(); ++n)
	{
		neededOff.Push((ehs::UInt_32)dynstr.Size());
		if (needed[n].Size())
			dynstr.Push((ehs::Byte *)&needed[n][0], needed[n].Size());
		dynstr.Push(0);
	}

	ehs::UInt_32 runpathOff = (ehs::UInt_32)dynstr.Size();
	{
		const char *rp = "$ORIGIN:$ORIGIN/lib";
		while (*rp)
			dynstr.Push((ehs::Byte)*rp++);
		dynstr.Push(0);
	}

	struct DynSym
	{
		ehs::Str_8 name;
		ehs::UInt_64 value;
		ehs::UInt_64 size;
		ehs::UInt_16 shndx;
		ehs::UInt_8 info;
	};
	ehs::Vector<DynSym> dynsyms;
	for (ehs::UInt_64 i = 0; i < linkedSymbols.Size(); ++i)
	{
		const Symbol &sym = linkedSymbols[i];
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::CONSTRUCTOR &&
			sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::VARIABLE && sym.GetType() != SymbolType::METHOD)
			continue;
		if (IsLiteralSymbolName(sym.GetName()) || sym.IsHiddenFromShared())
			continue;
		bool importThunk = false;
		for (ehs::UInt_64 n = 0; n < importSyms.Size(); ++n)
			if (importSyms[n].GetName() == sym.GetName())
				importThunk = true;
		if (importThunk)
			continue;
		DynSym ds;
		ds.name = sym.GetName();
		ds.size = sym.GetSize();
		if (sym.GetType() == SymbolType::VARIABLE)
		{
			if (sym.GetAddress() == 18446744073709551615ull)
				continue;
			ds.value = dataVA + sym.GetAddress();
			ds.shndx = 2;
			ds.info = 0x11;
		}
		else
		{
			ds.value = textVA + sym.GetAddress();
			ds.shndx = 1;
			ds.info = 0x12;
		}
		dynsyms.Push((DynSym &&)ds);
	}
	ehs::UInt_64 firstImport = dynsyms.Size();
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		DynSym ds;
		ds.name = importSyms[i].GetName();
		ds.value = 0;
		ds.size = 0;
		ds.shndx = 0;
		ds.info = 0x12;
		dynsyms.Push((DynSym &&)ds);
	}

	ehs::Vector<ehs::UInt_32> symNameOff;
	for (ehs::UInt_64 i = 0; i < dynsyms.Size(); ++i)
	{
		symNameOff.Push((ehs::UInt_32)dynstr.Size());
		if (dynsyms[i].name.Size())
			dynstr.Push((ehs::Byte *)&dynsyms[i].name[0], dynsyms[i].name.Size());
		dynstr.Push(0);
	}

	ehs::Vector<ehs::Byte> dynsym;
	for (ehs::UInt_32 z = 0; z < 24; ++z)
		dynsym.Push(0);
	for (ehs::UInt_64 i = 0; i < dynsyms.Size(); ++i)
	{
		AppendU32(dynsym, symNameOff[i]);
		dynsym.Push(dynsyms[i].info);
		dynsym.Push(0);
		AppendU16(dynsym, dynsyms[i].shndx);
		AppendU64(dynsym, dynsyms[i].value);
		AppendU64(dynsym, dynsyms[i].size);
	}

	const ehs::UInt_32 nbucket = 17;
	ehs::Vector<ehs::UInt_32> buckets;
	ehs::Vector<ehs::UInt_32> chains;
	for (ehs::UInt_32 i = 0; i < nbucket; ++i)
		buckets.Push(0);
	for (ehs::UInt_64 i = 0; i < dynsyms.Size() + 1; ++i)
		chains.Push(0);
	for (ehs::UInt_64 i = 0; i < dynsyms.Size(); ++i)
	{
		ehs::UInt_32 symIndex = (ehs::UInt_32)(i + 1);
		ehs::UInt_32 bucket = ElfHash(dynsyms[i].name) % nbucket;
		chains[symIndex] = buckets[bucket];
		buckets[bucket] = symIndex;
	}
	ehs::Vector<ehs::Byte> hash;
	AppendU32(hash, nbucket);
	AppendU32(hash, (ehs::UInt_32)chains.Size());
	for (ehs::UInt_32 i = 0; i < nbucket; ++i)
		AppendU32(hash, buckets[i]);
	for (ehs::UInt_64 i = 0; i < chains.Size(); ++i)
		AppendU32(hash, chains[i]);

	ehs::Vector<ehs::Byte> relaDyn;
	for (ehs::UInt_64 i = 0; i < relOffsets.Size(); ++i)
	{
		AppendU64(relaDyn, relOffsets[i]);
		AppendU64(relaDyn, ElfRelativeReloc(aarch64));
		AppendU64(relaDyn, relAddends[i]);
	}

	ehs::Vector<ehs::Byte> relaPlt;
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		AppendU64(relaPlt, dataVA + gotBase + (3 + i) * 8);
		ehs::UInt_64 symIndex = firstImport + i + 1;
		AppendU64(relaPlt, (symIndex << 32) | ElfJumpSlotReloc(aarch64));
		AppendU64(relaPlt, 0);
	}

	ArctyxLib meta;
	CollectSharedMetadata(compiler, meta);
	ehs::Serializer<ehs::UInt_64> metaBytes = meta.Serialize();

	DwarfSections dwarf;
	const bool haveDwarf = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarf)
		dwarf = compiler.GetDebugInfo().EmitDwarf4(textVA + mainTextBase, aarch64);

	ehs::Vector<ehs::Byte> shstr;
	shstr.Push(0);
	auto shName = [&](const char *s) -> ehs::UInt_32
	{
		ehs::UInt_32 off = (ehs::UInt_32)shstr.Size();
		while (*s)
			shstr.Push((ehs::Byte)*s++);
		shstr.Push(0);
		return off;
	};
	ehs::UInt_32 nText = shName(".text");
	ehs::UInt_32 nData = shName(".data");
	ehs::UInt_32 nHash = shName(".hash");
	ehs::UInt_32 nDynsym = shName(".dynsym");
	ehs::UInt_32 nDynstr = shName(".dynstr");
	ehs::UInt_32 nRela = shName(".rela.dyn");
	ehs::UInt_32 nPlt = shName(".rela.plt");
	ehs::UInt_32 nDynamic = shName(".dynamic");
	ehs::UInt_32 nMeta = shName(".arctyx");
	ehs::UInt_32 nShstr = shName(".shstrtab");
	ehs::UInt_32 nAbbrev = haveDwarf ? shName(".debug_abbrev") : 0;
	ehs::UInt_32 nInfo = haveDwarf ? shName(".debug_info") : 0;
	ehs::UInt_32 nDstr = haveDwarf ? shName(".debug_str") : 0;
	ehs::UInt_32 nLine = haveDwarf ? shName(".debug_line") : 0;

	const ehs::UInt_64 relaDynReserve = relaDyn.Size() + (importSyms.Size() ? 24 : 0);
	const ehs::UInt_64 dynamicSize = (needed.Size() + 24) * 16;
	ehs::UInt_64 textFile = 0x1000;
	ehs::UInt_64 dataFile = AlignUp64(textFile + text.Size(), 0x1000);
	ehs::UInt_64 cursor = dataFile + data.Size();
	auto place = [&](ehs::UInt_64 size, ehs::UInt_64 align) -> ehs::UInt_64
	{
		cursor = AlignUp64(cursor, align);
		ehs::UInt_64 at = cursor;
		cursor += size;
		return at;
	};
	ehs::UInt_64 hashFile = place(hash.Size(), 4);
	ehs::UInt_64 dynsymFile = place(dynsym.Size(), 8);
	ehs::UInt_64 dynstrFile = place(dynstr.Size(), 1);
	ehs::UInt_64 relaDynFile = place(relaDynReserve, 8);
	ehs::UInt_64 relaPltFile = place(relaPlt.Size(), 8);
	ehs::UInt_64 dynamicFile = place(dynamicSize, 8);
	ehs::UInt_64 metaFile = place(metaBytes.Size(), 8);
	/* Debug sections stay outside the load segments. */
	ehs::UInt_64 abbrevFile = place(dwarf.abbrev.Size(), 1);
	ehs::UInt_64 infoFile = place(dwarf.info.Size(), 1);
	ehs::UInt_64 dstrFile = place(dwarf.str.Size(), 1);
	ehs::UInt_64 lineFile = place(dwarf.line.Size(), 1);
	ehs::UInt_64 shstrFile = place(shstr.Size(), 1);
	ehs::UInt_64 shdrFile = AlignUp64(cursor, 8);
	const ehs::UInt_16 shnum = haveDwarf ? 15 : 11;

	auto vaOf = [&](ehs::UInt_64 fileOff) -> ehs::UInt_64
	{
		return dataVA + (fileOff - dataFile);
	};
	ehs::UInt_64 dynamicVA = vaOf(dynamicFile);

	if (importSyms.Size())
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			data[gotBase + b] = (ehs::Byte)((dynamicVA >> (8 * b)) & 0xFF);
		AppendU64(relaDyn, dataVA + gotBase);
		AppendU64(relaDyn, ElfRelativeReloc(aarch64));
		AppendU64(relaDyn, dynamicVA);
	}

	ehs::Vector<ehs::Byte> dynamic;
	auto dt = [&](ehs::UInt_64 tag, ehs::UInt_64 val)
	{
		AppendU64(dynamic, tag);
		AppendU64(dynamic, val);
	};
	for (ehs::UInt_64 n = 0; n < needed.Size(); ++n)
		dt(1, neededOff[n]);
	dt(14, sonameOff);
	dt(5, vaOf(dynstrFile));
	dt(10, dynstr.Size());
	dt(6, vaOf(dynsymFile));
	dt(11, 24);
	dt(4, vaOf(hashFile));
	if (relaDyn.Size())
	{
		dt(7, vaOf(relaDynFile));
		dt(8, relaDyn.Size());
		dt(9, 24);
	}
	if (relaPlt.Size())
	{
		dt(3, dataVA + gotBase);
		dt(2, relaPlt.Size());
		dt(20, 7);
		dt(23, vaOf(relaPltFile));
	}
	dt(0x1d, runpathOff);
	dt(30, 8);
	dt(0x6ffffffb, 1);
	if (relOffsets.Size())
		dt(22, 0);
	dt(0, 0);
	while (dynamic.Size() < dynamicSize)
		dynamic.Push(0);

	ehs::Vector<ehs::Byte> out;
	out.Resize(shdrFile + (ehs::UInt_64)shnum * 64);
	for (ehs::UInt_64 i = 0; i < out.Size(); ++i)
		out[i] = 0;

	auto poke16 = [&](ehs::UInt_64 at, ehs::UInt_16 v)
	{
		out[at] = (ehs::Byte)(v & 0xFF);
		out[at + 1] = (ehs::Byte)((v >> 8) & 0xFF);
	};
	auto poke32 = [&](ehs::UInt_64 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto poke64 = [&](ehs::UInt_64 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	out[0] = 0x7F; out[1] = 'E'; out[2] = 'L'; out[3] = 'F';
	out[4] = 2; out[5] = 1; out[6] = 1;
	poke16(16, 3);
	ehs::UInt_16 elfMachine = (compiler.GetArchitecture() && compiler.GetArchitecture()->GetElfMachine())
		? compiler.GetArchitecture()->GetElfMachine() : 0x3E;
	poke16(18, elfMachine);
	poke32(20, 1);
	poke64(24, 0);
	poke64(32, 64);
	poke64(40, shdrFile);
	poke16(52, 64);
	poke16(54, 56);
	poke16(56, 5);
	poke16(58, 64);
	poke16(60, shnum);
	poke16(62, 10);

	auto ph = [&](ehs::UInt_32 idx, ehs::UInt_32 type, ehs::UInt_32 flags, ehs::UInt_64 off,
		ehs::UInt_64 va, ehs::UInt_64 filesz, ehs::UInt_64 memsz, ehs::UInt_64 align)
	{
		ehs::UInt_64 at = 64 + (ehs::UInt_64)idx * 56;
		poke32(at + 0, type);
		poke32(at + 4, flags);
		poke64(at + 8, off);
		poke64(at + 16, va);
		poke64(at + 24, va);
		poke64(at + 32, filesz);
		poke64(at + 40, memsz);
		poke64(at + 48, align);
	};
	ehs::UInt_64 loadEnd = dynamicFile + dynamic.Size();
	ph(0, 6, 4, 64, 64, 5 * 56, 5 * 56, 8);
	ph(1, 1, 7, 0, 0, textFile + text.Size(), textFile + text.Size(), 0x1000);
	ph(2, 1, 6, dataFile, dataVA, loadEnd - dataFile, loadEnd - dataFile, 0x1000);
	ph(3, 2, 6, dynamicFile, dynamicVA, dynamic.Size(), dynamic.Size(), 8);
	ph(4, 0x6474e551, 6, 0, 0, 0, 0, 16);

	for (ehs::UInt_64 i = 0; i < text.Size(); ++i)
		out[textFile + i] = text[i];
	for (ehs::UInt_64 i = 0; i < data.Size(); ++i)
		out[dataFile + i] = data[i];
	for (ehs::UInt_64 i = 0; i < hash.Size(); ++i)
		out[hashFile + i] = hash[i];
	for (ehs::UInt_64 i = 0; i < dynsym.Size(); ++i)
		out[dynsymFile + i] = dynsym[i];
	for (ehs::UInt_64 i = 0; i < dynstr.Size(); ++i)
		out[dynstrFile + i] = dynstr[i];
	for (ehs::UInt_64 i = 0; i < relaDyn.Size(); ++i)
		out[relaDynFile + i] = relaDyn[i];
	for (ehs::UInt_64 i = 0; i < relaPlt.Size(); ++i)
		out[relaPltFile + i] = relaPlt[i];
	for (ehs::UInt_64 i = 0; i < dynamic.Size(); ++i)
		out[dynamicFile + i] = dynamic[i];
	for (ehs::UInt_64 i = 0; i < metaBytes.Size(); ++i)
		out[metaFile + i] = metaBytes[i];
	auto copySection = [&](ehs::UInt_64 at, const ehs::Vector<ehs::Byte> &bytes)
	{
		for (ehs::UInt_64 i = 0; i < bytes.Size(); ++i)
			out[at + i] = bytes[i];
	};
	copySection(abbrevFile, dwarf.abbrev);
	copySection(infoFile, dwarf.info);
	copySection(dstrFile, dwarf.str);
	copySection(lineFile, dwarf.line);
	copySection(shstrFile, shstr);

	auto shdr = [&](ehs::UInt_16 idx, ehs::UInt_32 name, ehs::UInt_32 type, ehs::UInt_64 flags,
		ehs::UInt_64 addr, ehs::UInt_64 off, ehs::UInt_64 size, ehs::UInt_32 link, ehs::UInt_32 info,
		ehs::UInt_64 align, ehs::UInt_64 entsize)
	{
		ehs::UInt_64 at = shdrFile + (ehs::UInt_64)idx * 64;
		poke32(at + 0, name);
		poke32(at + 4, type);
		poke64(at + 8, flags);
		poke64(at + 16, addr);
		poke64(at + 24, off);
		poke64(at + 32, size);
		poke32(at + 40, link);
		poke32(at + 44, info);
		poke64(at + 48, align);
		poke64(at + 56, entsize);
	};
	shdr(1, nText, 1, 6, textVA, textFile, text.Size(), 0, 0, 16, 0);
	shdr(2, nData, 1, 3, dataVA, dataFile, data.Size(), 0, 0, 8, 0);
	shdr(3, nHash, 5, 2, vaOf(hashFile), hashFile, hash.Size(), 4, 0, 4, 4);
	shdr(4, nDynsym, 11, 2, vaOf(dynsymFile), dynsymFile, dynsym.Size(), 5, 1, 8, 24);
	shdr(5, nDynstr, 3, 2, vaOf(dynstrFile), dynstrFile, dynstr.Size(), 0, 0, 1, 0);
	shdr(6, nRela, 4, 2, relaDyn.Size() ? vaOf(relaDynFile) : 0, relaDynFile, relaDyn.Size(), 4, 0, 8, 24);
	shdr(7, nPlt, 4, 2, relaPlt.Size() ? vaOf(relaPltFile) : 0, relaPltFile, relaPlt.Size(), 4, 0, 8, 24);
	shdr(8, nDynamic, 6, 3, dynamicVA, dynamicFile, dynamic.Size(), 5, 0, 8, 16);
	shdr(9, nMeta, 1, 0, 0, metaFile, metaBytes.Size(), 0, 0, 8, 0);
	shdr(10, nShstr, 3, 0, 0, shstrFile, shstr.Size(), 0, 0, 1, 0);
	if (haveDwarf)
	{
		shdr(11, nAbbrev, 1, 0, 0, abbrevFile, dwarf.abbrev.Size(), 0, 0, 1, 0);
		shdr(12, nInfo, 1, 0, 0, infoFile, dwarf.info.Size(), 0, 0, 1, 0);
		shdr(13, nDstr, 1, 0, 0, dstrFile, dwarf.str.Size(), 0, 0, 1, 0);
		shdr(14, nLine, 1, 0, 0, lineFile, dwarf.line.Size(), 0, 0, 1, 0);
	}

	ehs::File sharedFile(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	sharedFile.Write(out.Size() ? &out[0] : nullptr, out.Size());
	sharedFile.Release();
	return true;
}

static void AppendUleb(ehs::Vector<ehs::Byte> &out, ehs::UInt_64 v)
{
	do
	{
		ehs::UInt_8 b = (ehs::UInt_8)(v & 0x7F);
		v >>= 7;
		if (v)
			b |= 0x80;
		out.Push(b);
	} while (v);
}

static ehs::UInt_32 UlebSize(ehs::UInt_64 v)
{
	ehs::UInt_32 n = 1;
	while (v >= 0x80)
	{
		v >>= 7;
		++n;
	}
	return n;
}

struct MachExportNode
{
	bool terminal;
	ehs::UInt_64 address;
	ehs::Vector<ehs::UInt_8> edge;
	ehs::Vector<ehs::UInt_32> child;
};

static ehs::UInt_32 MachExportChild(ehs::Vector<MachExportNode> &nodes, ehs::UInt_32 at, ehs::UInt_8 edge)
{
	for (ehs::UInt_64 i = 0; i < nodes[at].edge.Size(); ++i)
	{
		if (nodes[at].edge[i] == edge)
			return nodes[at].child[i];
	}
	MachExportNode child;
	child.terminal = false;
	child.address = 0;
	ehs::UInt_32 index = (ehs::UInt_32)nodes.Size();
	nodes.Push((MachExportNode &&)child);
	nodes[at].edge.Push(edge);
	nodes[at].child.Push(index);
	return index;
}

static void SortMachExportChildren(MachExportNode &node)
{
	for (ehs::UInt_64 i = 0; i < node.edge.Size(); ++i)
	{
		for (ehs::UInt_64 j = i + 1; j < node.edge.Size(); ++j)
		{
			if (node.edge[j] < node.edge[i])
			{
				ehs::UInt_8 edge = node.edge[i];
				node.edge[i] = node.edge[j];
				node.edge[j] = edge;
				ehs::UInt_32 child = node.child[i];
				node.child[i] = node.child[j];
				node.child[j] = child;
			}
		}
	}
}

static ehs::UInt_32 MachExportNodeSize(const MachExportNode &node, const ehs::Vector<ehs::UInt_32> &offsets)
{
	ehs::UInt_32 size = 0;
	if (node.terminal)
	{
		ehs::UInt_32 body = UlebSize(0) + UlebSize(node.address);
		size += UlebSize(body) + body;
	}
	else
		size += UlebSize(0);
	size += 1;
	for (ehs::UInt_64 i = 0; i < node.child.Size(); ++i)
		size += 2 + UlebSize(offsets[node.child[i]]);
	return size;
}

static ehs::Vector<ehs::Byte> BuildMachExportTrie(const ehs::Array<ehs::Str_8> &names,
	const ehs::Array<ehs::UInt_64> &addrs)
{
	ehs::Vector<ehs::Byte> trie;
	if (!names.Size())
	{
		trie.Push(0);
		trie.Push(0);
		return trie;
	}

	ehs::Vector<MachExportNode> nodes;
	MachExportNode root;
	root.terminal = false;
	root.address = 0;
	nodes.Push((MachExportNode &&)root);
	for (ehs::UInt_64 i = 0; i < names.Size(); ++i)
	{
		ehs::UInt_32 at = 0;
		for (ehs::UInt_64 c = 0; c < names[i].Size(); ++c)
			at = MachExportChild(nodes, at, (ehs::UInt_8)names[i][c]);
		nodes[at].terminal = true;
		nodes[at].address = addrs[i];
	}
	for (ehs::UInt_64 i = 0; i < nodes.Size(); ++i)
		SortMachExportChildren(nodes[i]);

	ehs::Vector<ehs::UInt_32> offsets;
	offsets.Resize(nodes.Size());
	for (ehs::UInt_32 iter = 0; iter < 8; ++iter)
	{
		ehs::UInt_32 at = 0;
		for (ehs::UInt_64 i = 0; i < nodes.Size(); ++i)
		{
			offsets[i] = at;
			at += MachExportNodeSize(nodes[i], offsets);
		}
	}

	for (ehs::UInt_64 i = 0; i < nodes.Size(); ++i)
	{
		const MachExportNode &node = nodes[i];
		if (node.terminal)
		{
			ehs::UInt_32 body = UlebSize(0) + UlebSize(node.address);
			AppendUleb(trie, body);
			AppendUleb(trie, 0);
			AppendUleb(trie, node.address);
		}
		else
			AppendUleb(trie, 0);
		trie.Push((ehs::Byte)node.child.Size());
		for (ehs::UInt_64 c = 0; c < node.child.Size(); ++c)
		{
			trie.Push(node.edge[c]);
			trie.Push(0);
			AppendUleb(trie, offsets[node.child[c]]);
		}
	}
	return trie;
}

bool Linker::LinkMachO64Shared(const Compiler &compiler, const ehs::Str_8 &path)
{
	const Section *textSect = compiler.GetSection(".text");
	if (!textSect || !textSect->Size())
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> linkedSymbols;
	ehs::Array<Symbol> importSyms;
	ehs::UInt_64 mainTextBase = 0;
	ehs::Vector<ehs::UInt_64> libTextBases;
	CollectImage(compiler, text, data, linkedSymbols, importSyms, mainTextBase, libTextBases);

	ehs::Array<ehs::Str_8> libNames;
	ehs::Array<ehs::Array<ehs::UInt_64>> libIndices;
	GroupByLibrary(importSyms, libNames, libIndices);

	constexpr ehs::UInt_64 imageBase = 0x100000000ull;
	const bool aarch64 = ArchIsAArch64(compiler);
	const ehs::UInt_32 machPage = aarch64 ? 0x4000u : 0x1000u;
	ehs::Str_8 installEarly = ehs::Str_8("@rpath/") + SharedBaseName(path);
	ehs::UInt_32 sizeofcmdsEarly = (72 + 80) * 3 + 72; // TEXT, DATA, ARCTYX, LINKEDIT
	const bool haveDwarfEarly = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarfEarly)
		sizeofcmdsEarly += 72 + 80 * 4;
	{
		const char *dy = "/usr/lib/dyld";
		ehs::UInt_32 dyLen = 0;
		while (dy[dyLen])
			++dyLen;
		sizeofcmdsEarly += AlignUp32(12 + dyLen + 1, 8);
		sizeofcmdsEarly += AlignUp32(24 + (ehs::UInt_32)installEarly.Size() + 1, 8);
		sizeofcmdsEarly += 48;
		const char *rp = "@loader_path";
		ehs::UInt_32 rpLen = 0;
		while (rp[rpLen])
			++rpLen;
		sizeofcmdsEarly += AlignUp32(12 + rpLen + 1, 8);
		for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		{
			ehs::Str_8 loadName = MachDylibLoadName(libNames[d]);
			sizeofcmdsEarly += AlignUp32(24 + (ehs::UInt_32)loadName.Size() + 1, 8);
		}
	}
	ehs::UInt_32 textFileOffEarly = AlignUp32(32 + sizeofcmdsEarly, machPage);
	ehs::UInt_64 textVA = imageBase + textFileOffEarly;

	ehs::UInt_64 gotOff = AlignUp64(data.Size(), 8);
	while (data.Size() < gotOff)
		data.Push(0);
	ehs::UInt_64 gotBase = data.Size();
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
		AppendU64(data, 0);

	const ehs::UInt_64 stubBytes = importSyms.Size() * ImportThunkSize(aarch64);
	ehs::UInt_64 dataVA = AlignUp64(textVA + text.Size() + stubBytes, machPage);
	ehs::Vector<ehs::UInt_64> stubOff;
	stubOff.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		stubOff[i] = text.Size();
		EmitImportThunk(text, aarch64);
		PatchImportThunk(text, stubOff[i], textVA + stubOff[i], dataVA + gotBase + i * 8, aarch64);
		Symbol thunk = importSyms[i];
		thunk.SetExternal(false);
		thunk.SetParentName(ehs::Str_8());
		thunk.SetAddress(ImportTarget(thunk, stubOff[i], gotBase + i * 8));
		linkedSymbols.Push((Symbol &&)thunk);
	}

	bool resolved = ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
		resolved = ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64) && resolved;
	if (!resolved)
		return false;
	if (aarch64)
	{
		RewriteA64AbsLoads(text, data, mainTextBase, *compiler.GetRelocs(), linkedSymbols,
			textVA, dataVA, nullptr, nullptr);
		for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
			RewriteA64AbsLoads(text, data, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols,
				textVA, dataVA, nullptr, nullptr);
	}
	else
	{
		RewriteX64AbsToLea(text, mainTextBase, *compiler.GetRelocs(), textVA);
		for (ehs::UInt_64 li = 0; libraries && li < libraries->Size(); ++li)
			RewriteX64AbsToLea(text, libTextBases[li], (*libraries)[li].GetRelocs(), textVA);
	}

	ehs::Vector<ehs::UInt_64> rebaseOffs;
	// Code fills pointers in .data at run time, so only the aarch64 slots hold addresses here.
	if (aarch64)
	{
		ehs::UInt_64 slotBegin = AlignUp64(gotBase + importSyms.Size() * 8, 8);
		CollectAlignedImagePointers(data, slotBegin, data.Size(), imageBase,
			dataVA + AlignUp64(data.Size() ? data.Size() : 1, machPage), rebaseOffs);
	}
	ehs::Vector<ehs::Byte> rebase = BuildMachRebase(rebaseOffs, 1);

	ehs::Vector<ehs::Byte> bind;
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		ehs::UInt_8 ord = (ehs::UInt_8)(d + 1);
		if (ord <= 15)
			bind.Push((ehs::Byte)(0x10 | ord));
		else
		{
			bind.Push(0x20);
			bind.Push(ord);
		}
		for (ehs::UInt_64 n = 0; n < libIndices[d].Size(); ++n)
		{
			ehs::UInt_64 idx = libIndices[d][n];
			bind.Push(0x40);
			PushMachBindName(bind, importSyms[idx].GetName());
			bind.Push(0x51);
			// A dylib has no __PAGEZERO, so __DATA is segment 1.
			bind.Push(0x71);
			ehs::UInt_64 off = gotBase + idx * 8;
			do
			{
				ehs::UInt_8 byte = (ehs::UInt_8)(off & 0x7F);
				off >>= 7;
				if (off)
					byte |= 0x80;
				bind.Push(byte);
			} while (off);
			bind.Push(0x90);
		}
	}
	bind.Push(0x00);

	ehs::Array<ehs::Str_8> exportNames;
	ehs::Array<ehs::UInt_64> exportAddrs;
	for (ehs::UInt_64 i = 0; i < linkedSymbols.Size(); ++i)
	{
		const Symbol &sym = linkedSymbols[i];
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::CONSTRUCTOR &&
			sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::VARIABLE &&
			sym.GetType() != SymbolType::METHOD)
			continue;
		if (sym.GetType() == SymbolType::VARIABLE &&
			sym.GetAddress() == 18446744073709551615ull)
			continue;
		if (IsLiteralSymbolName(sym.GetName()) || sym.IsHiddenFromShared())
			continue;
		bool importThunk = false;
		for (ehs::UInt_64 n = 0; n < importSyms.Size(); ++n)
			if (importSyms[n].GetName() == sym.GetName())
				importThunk = true;
		if (importThunk)
			continue;
		exportNames.Push(MachSymbolName(sym.GetName()));
		if (sym.GetType() == SymbolType::VARIABLE)
			exportAddrs.Push((dataVA + sym.GetAddress()) - imageBase);
		else
			exportAddrs.Push((textVA + sym.GetAddress()) - imageBase);
	}
	ehs::Vector<ehs::Byte> exports = BuildMachExportTrie(exportNames, exportAddrs);

	ArctyxLib meta;
	CollectSharedMetadata(compiler, meta);
	ehs::Serializer<ehs::UInt_64> metaBytes = meta.Serialize();

	const char *dylinker = "/usr/lib/dyld";
	ehs::UInt_32 dylinkerLen = 0;
	while (dylinker[dylinkerLen])
		++dylinkerLen;
	const char *rpath = "@loader_path";
	ehs::UInt_32 rpathLen = 0;
	while (rpath[rpathLen])
		++rpathLen;
	ehs::Str_8 install = ehs::Str_8("@rpath/") + SharedBaseName(path);

	ehs::UInt_32 cmdSegText = 72 + 80;
	ehs::UInt_32 cmdSegData = 72 + 80;
	ehs::UInt_32 cmdSegMeta = 72 + 80;
	ehs::UInt_32 cmdDylinker = AlignUp32(12 + dylinkerLen + 1, 8);
	ehs::UInt_32 cmdId = AlignUp32(24 + (ehs::UInt_32)install.Size() + 1, 8);
	ehs::UInt_32 cmdRpath = AlignUp32(12 + rpathLen + 1, 8);
	ehs::UInt_32 cmdDyldInfo = 48;
	ehs::Vector<ehs::UInt_32> cmdDylibSize;
	cmdDylibSize.Resize(libNames.Size());
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		ehs::Str_8 loadName = MachDylibLoadName(libNames[d]);
		cmdDylibSize[d] = AlignUp32(24 + (ehs::UInt_32)loadName.Size() + 1, 8);
	}

	ehs::UInt_32 cmdSegLink = 72;
	ehs::UInt_32 ncmds = 4 + 1 + 1 + 1 + (ehs::UInt_32)libNames.Size() + 1;
	ehs::UInt_32 sizeofcmds = cmdSegText + cmdSegData + cmdSegMeta + cmdSegLink + cmdDylinker + cmdId + cmdRpath + cmdDyldInfo;
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		sizeofcmds += cmdDylibSize[d];
	DwarfSections dwarf;
	const bool haveDwarf = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarf)
	{
		dwarf = compiler.GetDebugInfo().EmitDwarf4(textVA,
			compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64());
		ncmds += 1;
		sizeofcmds += 72 + 80 * 4;
	}

	ehs::UInt_32 headerSize = 32 + sizeofcmds;
	ehs::UInt_32 textFileOff = AlignUp32(headerSize, machPage);
	ehs::UInt_32 dataFileOff = AlignUp32(textFileOff + (ehs::UInt_32)text.Size(), machPage);
	ehs::UInt_32 dataFileSize = AlignUp32(data.Size() ? (ehs::UInt_32)data.Size() : 1, machPage);
	ehs::UInt_32 metaFileOff = AlignUp32(dataFileOff + dataFileSize, machPage);
	ehs::UInt_32 metaFileSize = AlignUp32(metaBytes.Size() ? (ehs::UInt_32)metaBytes.Size() : 1, machPage);
	ehs::UInt_32 dwarfFileOff = metaFileOff + metaFileSize;
	ehs::UInt_32 dwarfAbbrevOff = dwarfFileOff;
	ehs::UInt_32 dwarfInfoOff = dwarfAbbrevOff + (ehs::UInt_32)dwarf.abbrev.Size();
	ehs::UInt_32 dwarfStrOff = dwarfInfoOff + (ehs::UInt_32)dwarf.info.Size();
	ehs::UInt_32 dwarfLineOff = dwarfStrOff + (ehs::UInt_32)dwarf.str.Size();
	ehs::UInt_32 dwarfEnd = dwarfLineOff + (ehs::UInt_32)dwarf.line.Size();
	// __LINKEDIT stays last so codesign can append a signature.
	ehs::UInt_32 linkeditFileOff = AlignUp32(haveDwarf ? dwarfEnd : (metaFileOff + metaFileSize), machPage);
	ehs::UInt_32 rebaseFileOff = linkeditFileOff;
	ehs::UInt_32 bindFileOff = rebaseFileOff + (ehs::UInt_32)rebase.Size();
	ehs::UInt_32 exportFileOff = AlignUp32(bindFileOff + (ehs::UInt_32)bind.Size(), 8);
	ehs::UInt_32 linkeditEnd = exportFileOff + (ehs::UInt_32)exports.Size();
	ehs::UInt_32 fileEnd = AlignUp32(linkeditEnd > linkeditFileOff ? linkeditEnd : linkeditFileOff + 1, machPage);

	ehs::Vector<ehs::Byte> out;
	out.Resize(fileEnd);
	for (ehs::UInt_64 i = 0; i < out.Size(); ++i)
		out[i] = 0;

	auto poke32 = [&](ehs::UInt_32 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto poke64 = [&](ehs::UInt_32 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			out[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	poke32(0, 0xFEEDFACF);
	ehs::UInt_32 cpuType = (compiler.GetArchitecture() && compiler.GetArchitecture()->GetMachCpuType())
		? compiler.GetArchitecture()->GetMachCpuType() : 0x01000007;
	ehs::UInt_32 cpuSub = compiler.GetArchitecture()
		? compiler.GetArchitecture()->GetMachCpuSubtype() : 0x80000003;
	if (!cpuSub && cpuType == 0x01000007) cpuSub = 0x80000003;
	poke32(4, cpuType);
	poke32(8, cpuSub);
	poke32(12, 6); // MH_DYLIB
	poke32(16, ncmds);
	poke32(20, sizeofcmds);
	poke32(24, 0x00000085); // NOUNDEFS DYLDLINK TWOLEVEL
	poke32(28, 0);

	ehs::UInt_32 cmdAt = 32;
	ehs::UInt_64 textVmsize = AlignUp64(text.Size(), machPage);
	ehs::UInt_64 dataVmsize = AlignUp64(data.Size() ? data.Size() : 1, machPage);
	ehs::UInt_64 metaVA = dataVA + dataVmsize;

	auto writeSeg = [&](const char *seg, const char *sect, ehs::UInt_64 vmaddr, ehs::UInt_64 vmsize,
		ehs::UInt_32 fileoff, ehs::UInt_64 filesize, ehs::UInt_32 maxprot, ehs::UInt_32 initprot,
		ehs::UInt_64 sectAddr, ehs::UInt_64 sectSize, ehs::UInt_32 sectOff, ehs::UInt_32 sectFlags)
	{
		poke32(cmdAt, 0x19);
		poke32(cmdAt + 4, 72 + 80);
		WriteMachName16(&out[cmdAt + 8], seg);
		poke64(cmdAt + 24, vmaddr);
		poke64(cmdAt + 32, vmsize);
		poke64(cmdAt + 40, fileoff);
		poke64(cmdAt + 48, filesize);
		poke32(cmdAt + 56, maxprot);
		poke32(cmdAt + 60, initprot);
		poke32(cmdAt + 64, 1);
		ehs::UInt_32 s = cmdAt + 72;
		WriteMachName16(&out[s], sect);
		WriteMachName16(&out[s + 16], seg);
		poke64(s + 32, sectAddr);
		poke64(s + 40, sectSize);
		poke32(s + 48, sectOff);
		poke32(s + 52, 3);
		poke32(s + 64, sectFlags);
		cmdAt += 152;
	};

	writeSeg("__TEXT", "__text", imageBase, dataFileOff, 0,
		dataFileOff, 5, 5, textVA, text.Size(), textFileOff, 0x80000400);
	writeSeg("__DATA", "__data", dataVA, dataVmsize, dataFileOff, dataFileSize, 3, 3,
		dataVA, data.Size(), dataFileOff, 0);
	writeSeg("__ARCTYX", "__arctyx", metaVA, metaFileSize, metaFileOff, metaFileSize, 1, 1,
		metaVA, metaBytes.Size(), metaFileOff, 0);

	// Segment vmaddrs must increase in load-command order. ARM64 dyld rejects a
	// __DWARF vmaddr that falls back to __TEXT, so __DWARF sits between __ARCTYX
	// and __LINKEDIT in both the file and the VM map. __LINKEDIT stays last.
	ehs::UInt_64 dwarfFileSize = haveDwarf ? (ehs::UInt_64)(dwarfEnd - dwarfFileOff) : 0;
	ehs::UInt_64 dwarfVM = metaVA + metaFileSize;
	ehs::UInt_64 dwarfVMSize = haveDwarf ? AlignUp64(dwarfFileSize ? dwarfFileSize : 1, machPage) : 0;
	if (haveDwarf)
	{
		auto pokeName = [&](ehs::UInt_32 at, const char *name)
		{
			WriteMachName16(&out[at], name);
		};
		const ehs::UInt_32 dwarfCmd = 72 + 80 * 4;
		poke32(cmdAt, 0x19);
		poke32(cmdAt + 4, dwarfCmd);
		pokeName(cmdAt + 8, "__DWARF");
		poke64(cmdAt + 24, dwarfVM);
		poke64(cmdAt + 32, dwarfVMSize);
		poke64(cmdAt + 40, dwarfFileOff);
		poke64(cmdAt + 48, dwarfFileSize);
		poke32(cmdAt + 56, 1);
		poke32(cmdAt + 60, 1);
		poke32(cmdAt + 64, 4);
		poke32(cmdAt + 68, 0);
		const char *dbgNames[4] = {"__debug_abbrev", "__debug_info", "__debug_str", "__debug_line"};
		ehs::UInt_32 dbgOffs[4] = {dwarfAbbrevOff, dwarfInfoOff, dwarfStrOff, dwarfLineOff};
		ehs::UInt_32 dbgSizes[4] = {
			(ehs::UInt_32)dwarf.abbrev.Size(), (ehs::UInt_32)dwarf.info.Size(),
			(ehs::UInt_32)dwarf.str.Size(), (ehs::UInt_32)dwarf.line.Size()};
		ehs::UInt_64 dbgAddr = dwarfVM;
		for (ehs::UInt_32 di = 0; di < 4; ++di)
		{
			ehs::UInt_32 s = cmdAt + 72 + di * 80;
			pokeName(s, dbgNames[di]);
			pokeName(s + 16, "__DWARF");
			poke64(s + 32, dbgAddr);
			poke64(s + 40, dbgSizes[di]);
			poke32(s + 48, dbgOffs[di]);
			poke32(s + 52, 0);
			poke32(s + 64, 0);
			dbgAddr += dbgSizes[di];
		}
		cmdAt += dwarfCmd;
	}

	ehs::UInt_64 linkeditFileSize = fileEnd - linkeditFileOff;
	ehs::UInt_64 linkeditVA = dwarfVM + dwarfVMSize;
	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, cmdSegLink);
	WriteMachName16(&out[cmdAt + 8], "__LINKEDIT");
	poke64(cmdAt + 24, linkeditVA);
	poke64(cmdAt + 32, AlignUp64(linkeditFileSize, machPage));
	poke64(cmdAt + 40, linkeditFileOff);
	poke64(cmdAt + 48, linkeditFileSize);
	poke32(cmdAt + 56, 1);
	poke32(cmdAt + 60, 1);
	poke32(cmdAt + 64, 0);
	poke32(cmdAt + 68, 0);
	cmdAt += cmdSegLink;

	poke32(cmdAt, 0xE);
	poke32(cmdAt + 4, cmdDylinker);
	poke32(cmdAt + 8, 12);
	for (ehs::UInt_32 i = 0; i < dylinkerLen; ++i)
		out[cmdAt + 12 + i] = (ehs::Byte)dylinker[i];
	cmdAt += cmdDylinker;

	poke32(cmdAt, 0xD); // LC_ID_DYLIB
	poke32(cmdAt + 4, cmdId);
	poke32(cmdAt + 8, 24);
	poke32(cmdAt + 12, 0);
	poke32(cmdAt + 16, 0x10000);
	poke32(cmdAt + 20, 0x10000);
	for (ehs::UInt_64 i = 0; i < install.Size(); ++i)
		out[cmdAt + 24 + i] = (ehs::Byte)install[i];
	cmdAt += cmdId;

	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		poke32(cmdAt, 0xC);
		poke32(cmdAt + 4, cmdDylibSize[d]);
		poke32(cmdAt + 8, 24);
		poke32(cmdAt + 12, 0);
		poke32(cmdAt + 16, 0x10000);
		poke32(cmdAt + 20, 0x10000);
		ehs::Str_8 name = MachDylibLoadName(libNames[d]);
		for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
			out[cmdAt + 24 + i] = (ehs::Byte)name[i];
		cmdAt += cmdDylibSize[d];
	}

	poke32(cmdAt, 0x8000001C);
	poke32(cmdAt + 4, cmdRpath);
	poke32(cmdAt + 8, 12);
	for (ehs::UInt_32 i = 0; i < rpathLen; ++i)
		out[cmdAt + 12 + i] = (ehs::Byte)rpath[i];
	cmdAt += cmdRpath;

	poke32(cmdAt, 0x80000022);
	poke32(cmdAt + 4, 48);
	poke32(cmdAt + 8, rebase.Size() ? rebaseFileOff : 0);
	poke32(cmdAt + 12, (ehs::UInt_32)rebase.Size());
	poke32(cmdAt + 16, bind.Size() ? bindFileOff : 0);
	poke32(cmdAt + 20, (ehs::UInt_32)bind.Size());
	poke32(cmdAt + 40, exports.Size() ? exportFileOff : 0);
	poke32(cmdAt + 44, (ehs::UInt_32)exports.Size());
	cmdAt += 48;

	if (cmdAt != 32 + sizeofcmds)
	{
		poke32(16, ncmds);
		poke32(20, cmdAt - 32);
	}

	for (ehs::UInt_64 i = 0; i < text.Size(); ++i)
		out[textFileOff + i] = text[i];
	for (ehs::UInt_64 i = 0; i < data.Size(); ++i)
		out[dataFileOff + i] = data[i];
	for (ehs::UInt_64 i = 0; i < metaBytes.Size(); ++i)
		out[metaFileOff + i] = metaBytes[i];
	for (ehs::UInt_64 i = 0; i < rebase.Size(); ++i)
		out[rebaseFileOff + i] = rebase[i];
	for (ehs::UInt_64 i = 0; i < bind.Size(); ++i)
		out[bindFileOff + i] = bind[i];
	for (ehs::UInt_64 i = 0; i < exports.Size(); ++i)
		out[exportFileOff + i] = exports[i];
	if (haveDwarf)
	{
		for (ehs::UInt_64 i = 0; i < dwarf.abbrev.Size(); ++i)
			out[dwarfAbbrevOff + i] = dwarf.abbrev[i];
		for (ehs::UInt_64 i = 0; i < dwarf.info.Size(); ++i)
			out[dwarfInfoOff + i] = dwarf.info[i];
		for (ehs::UInt_64 i = 0; i < dwarf.str.Size(); ++i)
			out[dwarfStrOff + i] = dwarf.str[i];
		for (ehs::UInt_64 i = 0; i < dwarf.line.Size(); ++i)
			out[dwarfLineOff + i] = dwarf.line[i];
	}

	ehs::File f(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	f.Write(out.Size() ? &out[0] : nullptr, out.Size());
	f.Release();
	return true;
}
