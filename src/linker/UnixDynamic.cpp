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

static bool IsExternImportSymbol(const Symbol &sym)
{
	// Extern "lib" sets both IsExternal and parentName to the library id.
	// Class inheritance also uses parentName, so require IsExternal.
	return sym.IsExternal() && sym.GetParentName().Size() != 0;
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

static bool NameEndsWith(const ehs::Str_8 &full, const ehs::Str_8 &suffix)
{
	if (suffix.Size() > full.Size())
		return false;
	for (ehs::UInt_64 i = 0; i < suffix.Size(); ++i)
		if (full[full.Size() - suffix.Size() + i] != suffix[i])
			return false;
	return true;
}

static bool FindLinkedSymbol(const ehs::Array<Symbol> &syms, const ehs::Str_8 &name, Symbol &out)
{
	bool found = false;
	for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
	{
		const Symbol &sym = syms[i];
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::CONSTRUCTOR &&
			sym.GetType() != SymbolType::VARIABLE)
			continue;
		ehs::Str_8 full = sym.GetName();
		if (full == name || NameEndsWith(full, "::" + name) || NameEndsWith(full, "." + name))
		{
			out = sym;
			found = true;
			/* keep scanning — last match wins (same short name in later namespaces) */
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

static void ApplyRelocs(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 unitTextBase, const ehs::Array<Relocation> &relocs,
	const ehs::Array<Symbol> &linkedSymbols, ehs::UInt_64 textVA, ehs::UInt_64 dataVA, bool aarch64)
{
	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
	{
		const Relocation &reloc = relocs[i];
		Symbol target;
		if (!FindLinkedSymbol(linkedSymbols, reloc.symbolName, target))
		{
			ehs::Console::Write_8("Linker Error: unresolved symbol \"" + reloc.symbolName + "\".");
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
		if (!IsExternImportSymbol(sym))
			return;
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
			if (IsExternImportSymbol(sym))
				continue;
			if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR)
				sym.SetAddress(libTextBases[li] + sym.GetAddress());
			else if (sym.GetType() == SymbolType::VARIABLE)
				sym.SetAddress(libDataBases[li] + sym.GetAddress());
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
		if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR)
			sym.SetAddress(mainTextBase + sym.GetAddress());
		else if (sym.GetType() == SymbolType::VARIABLE)
			sym.SetAddress(mainDataBase + sym.GetAddress());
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
	// Compiler bakes string/.data immediates at 0x402000; rebase if .text+PLT needs more than one page.
	constexpr ehs::UInt_64 bakedDataVA = 0x402000;
	const ehs::UInt_64 userDataSize = data.Size();

	// GOT lives right after .data in the writable segment.
	ehs::UInt_64 gotOff = AlignUp64(data.Size(), 8);
	while (data.Size() < gotOff)
		data.Push(0);

	// got[0]=_DYNAMIC (patched later), got[1]=0, got[2]=0, then one slot per import
	ehs::UInt_64 gotBase = data.Size();
	for (ehs::UInt_64 i = 0; i < 3 + importSyms.Size(); ++i)
		AppendU64(data, 0);

	// Place .data on the next page after .text+PLT so the RW LOAD cannot clobber PLT (NX SEGV).
	const ehs::UInt_64 pltBytes = importSyms.Size() * 6ull;
	const ehs::UInt_64 dataVA = AlignUp64(textVA + text.Size() + pltBytes, 0x1000);

	ehs::UInt_64 pltBase = text.Size();
	ehs::Vector<ehs::UInt_64> pltOff;
	pltOff.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		pltOff[i] = text.Size();
		text.Push(0xFF);
		text.Push(0x25);
		ehs::UInt_64 relAt = text.Size();
		AppendU32(text, 0);

		ehs::UInt_64 thunkVA = textVA + pltOff[i];
		ehs::UInt_64 slotVA = dataVA + gotBase + (3 + i) * 8;
		ehs::SInt_32 rel = (ehs::SInt_32)(slotVA - (thunkVA + 6));
		PatchRel32(text, relAt, rel);

		Symbol thunk = importSyms[i];
		thunk.SetExternal(false);
		thunk.SetParentName(ehs::Str_8());
		thunk.SetAddress(pltOff[i]);
		linkedSymbols.Push((Symbol &&)thunk);
	}

	const bool aarch64 = compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64();
	ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
		ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);

	if (dataVA != bakedDataVA && userDataSize)
	{
		const ehs::UInt_64 oldEnd = bakedDataVA + userDataSize;
		const ehs::UInt_64 textEnd = textVA + text.Size();
		const ehs::SInt_64 delta = (ehs::SInt_64)dataVA - (ehs::SInt_64)bakedDataVA;
		for (ehs::UInt_64 i = 0; i + 8 <= text.Size(); ++i)
		{
			ehs::UInt_64 v = 0;
			for (ehs::UInt_32 b = 0; b < 8; ++b)
				v |= ((ehs::UInt_64)text[i + b]) << (8 * b);
			/* FnAddr ABS64 values live in .text; once .text grows past 4KiB they
			 * overlap the historical baked .data window (0x402000..) and must
			 * not be treated as data pointers. */
			if (v >= textVA && v < textEnd)
				continue;
			if (v < bakedDataVA || v >= oldEnd)
				continue;
			ehs::UInt_64 nv = (ehs::UInt_64)((ehs::SInt_64)v + delta);
			for (ehs::UInt_32 b = 0; b < 8; ++b)
				text[i + b] = (ehs::Byte)((nv >> (8 * b)) & 0xFF);
			i += 7;
		}
	}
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
		const char *rp = "$ORIGIN/lib";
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
		ehs::UInt_64 info = ((i + 1) << 32) | 7; // R_X86_64_JUMP_SLOT
		AppendU64(rela, info);
		AppendU64(rela, 0);
	}

	const char *interp = "/lib64/ld-linux-x86-64.so.2";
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
		dwarf = compiler.GetDebugInfo().EmitDwarf4(textVA);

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

	if (!importSyms.Size())
	{
		// Freestanding macOS still needs dylib for dyld entry — require libSystem Extern or inject Exit.
		ehs::Console::Write_8("Linker Error: macOS link requires Extern imports (e.g. libSystem).");
		return false;
	}

	ehs::Array<ehs::Str_8> libNames;
	ehs::Array<ehs::Array<ehs::UInt_64>> libIndices;
	GroupByLibrary(importSyms, libNames, libIndices);

	// Mach-O prefers linked image at 0x100000000
	constexpr ehs::UInt_64 imageBase = 0x100000000ull;
	constexpr ehs::UInt_64 textVA = imageBase + 0x1000;
	// Data VA: keep compiler GetDataBaseVA for macOS at 0x402000 — mismatch.
	// Use imageBase+0x2000 for data and document that macOS GetDataBaseVA should match.
	constexpr ehs::UInt_64 dataVA = imageBase + 0x2000;

	ehs::UInt_64 gotOff = AlignUp64(data.Size(), 8);
	while (data.Size() < gotOff)
		data.Push(0);
	ehs::UInt_64 gotBase = data.Size();
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
		AppendU64(data, 0);

	ehs::Vector<ehs::UInt_64> stubOff;
	stubOff.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		stubOff[i] = text.Size();
		text.Push(0xFF);
		text.Push(0x25);
		ehs::UInt_64 relAt = text.Size();
		AppendU32(text, 0);
		ehs::UInt_64 stubVA = textVA + stubOff[i];
		ehs::UInt_64 slotVA = dataVA + gotBase + i * 8;
		PatchRel32(text, relAt, (ehs::SInt_32)(slotVA - (stubVA + 6)));

		Symbol thunk = importSyms[i];
		thunk.SetExternal(false);
		thunk.SetParentName(ehs::Str_8());
		thunk.SetAddress(stubOff[i]);
		linkedSymbols.Push((Symbol &&)thunk);
	}

	const bool aarch64 = compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64();
	ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
		ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);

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
			ehs::Str_8 name = importSyms[idx].GetName();
			if (name.Size())
				bind.Push((ehs::Byte *)&name[0], name.Size());
			bind.Push(0);
			bind.Push(0x71); // SET_TYPE_IMM = BIND_TYPE_POINTER

			// SET_SEGMENT_AND_OFFSET_ULEB: __DATA is segment index 1
			bind.Push(0x51);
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

	ehs::Vector<ehs::UInt_32> cmdDylibSize;
	cmdDylibSize.Resize(libNames.Size());
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
	{
		ehs::UInt_32 nameLen = (ehs::UInt_32)libNames[d].Size() + 1;
		cmdDylibSize[d] = AlignUp32(24 + nameLen, 8);
	}

	ncmds = 2 + 1 + (ehs::UInt_32)libNames.Size() + 1 + 1;
	sizeofcmds = cmdSegText + cmdSegData + cmdDylinker + cmdDyldInfo + cmdMain;
	for (ehs::UInt_64 d = 0; d < libNames.Size(); ++d)
		sizeofcmds += cmdDylibSize[d];

	ehs::UInt_32 headerSize = 32 + sizeofcmds; // mach_header_64
	ehs::UInt_32 textFileOff = AlignUp32(headerSize, 0x1000);
	ehs::UInt_32 dataFileOff = AlignUp32(textFileOff + (ehs::UInt_32)text.Size(), 0x1000);
	ehs::UInt_32 bindFileOff = dataFileOff + (ehs::UInt_32)data.Size();
	ehs::UInt_32 fileEnd = AlignUp32(bindFileOff + (ehs::UInt_32)bind.Size(), 0x1000);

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

	ehs::UInt_64 textVmsize = AlignUp64(text.Size(), 0x1000);
	ehs::UInt_64 dataVmsize = AlignUp64(data.Size(), 0x1000);
	cmdAt = 32;

	// __TEXT: from imageBase, includes header pages through text
	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, 72 + 80);
	const char *tseg = "__TEXT";
	for (ehs::UInt_32 i = 0; i < 16; ++i)
		out[cmdAt + 8 + i] = tseg[i] ? (ehs::Byte)tseg[i] : 0;
	poke64(cmdAt + 24, imageBase);
	poke64(cmdAt + 32, (ehs::UInt_64)textFileOff + textVmsize);
	poke64(cmdAt + 40, 0);
	poke64(cmdAt + 48, textFileOff + text.Size());
	poke32(cmdAt + 56, 5);
	poke32(cmdAt + 60, 5);
	poke32(cmdAt + 64, 1);
	poke32(cmdAt + 68, 0);
	ehs::UInt_32 s = cmdAt + 72;
	const char *tsect = "__text";
	for (ehs::UInt_32 i = 0; i < 16; ++i)
		out[s + i] = tsect[i] ? (ehs::Byte)tsect[i] : 0;
	for (ehs::UInt_32 i = 0; i < 16; ++i)
		out[s + 16 + i] = tseg[i] ? (ehs::Byte)tseg[i] : 0;
	poke64(s + 32, textVA);
	poke64(s + 40, text.Size());
	poke32(s + 48, textFileOff);
	poke32(s + 52, 4);
	poke32(s + 64, 0x80000400);
	cmdAt += 152;

	poke32(cmdAt, 0x19);
	poke32(cmdAt + 4, 72 + 80);
	const char *dseg = "__DATA";
	for (ehs::UInt_32 i = 0; i < 16; ++i)
		out[cmdAt + 8 + i] = dseg[i] ? (ehs::Byte)dseg[i] : 0;
	poke64(cmdAt + 24, dataVA);
	poke64(cmdAt + 32, dataVmsize);
	poke64(cmdAt + 40, dataFileOff);
	poke64(cmdAt + 48, data.Size());
	poke32(cmdAt + 56, 3);
	poke32(cmdAt + 60, 3);
	poke32(cmdAt + 64, 1);
	s = cmdAt + 72;
	const char *dsect = "__data";
	for (ehs::UInt_32 i = 0; i < 16; ++i)
		out[s + i] = dsect[i] ? (ehs::Byte)dsect[i] : 0;
	for (ehs::UInt_32 i = 0; i < 16; ++i)
		out[s + 16 + i] = dseg[i] ? (ehs::Byte)dseg[i] : 0;
	poke64(s + 32, dataVA);
	poke64(s + 40, data.Size());
	poke32(s + 48, dataFileOff);
	poke32(s + 52, 3);
	poke32(s + 64, 0);
	cmdAt += 152;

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
		ehs::Str_8 name = libNames[d];
		for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
			out[cmdAt + 24 + i] = (ehs::Byte)name[i];
		cmdAt += cmdDylibSize[d];
	}

	// LC_DYLD_INFO_ONLY
	poke32(cmdAt, 0x80000022);
	poke32(cmdAt + 4, 48);
	poke32(cmdAt + 8, 0); poke32(cmdAt + 12, 0); // rebase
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

	if (cmdAt != 32 + sizeofcmds)
	{
		// sizeofcmds may mismatch; patch header
		poke32(20, cmdAt - 32);
	}

	for (ehs::UInt_64 i = 0; i < text.Size(); ++i)
		out[textFileOff + i] = text[i];
	for (ehs::UInt_64 i = 0; i < data.Size(); ++i)
		out[dataFileOff + i] = data[i];
	for (ehs::UInt_64 i = 0; i < bind.Size(); ++i)
		out[bindFileOff + i] = bind[i];

	ehs::File f(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	f.Write(out.Size() ? &out[0] : nullptr, out.Size());
	f.Release();
	return true;
}
