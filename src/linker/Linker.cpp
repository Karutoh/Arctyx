#include "arctyx/linker/Linker.h"

#include "arctyx/compiler/Compiler.h"
#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/DebugInfo.h"
#include "arctyx/compiler/Section.h"
#include "arctyx/compiler/Symbol.h"
#include "arctyx/linker/ArctyxLib.h"
#include "arctyx/linker/formats/ELF.h"
#include "arctyx/linker/formats/ELF_Sym.h"

#include <ehs/io/Console.h>
#include <ehs/io/File.h>
#include <ehs/Util.h>

static void CopySectionData(ELF_Section &dst, const ehs::Vector<ehs::Byte> &src)
{
	if (!src.Size())
		return;

	ehs::Serializer<ehs::UInt_64> data(ehs::Endianness::LE, src.Size());
	data.Resize(src.Size());
	ehs::Util::Copy(&data[0], &src[0], src.Size());
	data.SetOffset(src.Size());
	dst.SetData((ehs::Serializer<ehs::UInt_64> &&)data);
}

static void AppendDwarfElfSections(ELF &executable, const Compiler &compiler, ehs::UInt_64 textVA)
{
	if (!compiler.IsDebugEnabled() || compiler.GetDebugInfo().Empty())
		return;

	DwarfSections dwarf = compiler.GetDebugInfo().EmitDwarf4(textVA);

	// fileOffset 0 → serializer packs after previous section contents (after .symtab).
	auto addDebug = [&](const ehs::Str_8 &name, const ehs::Vector<ehs::Byte> &bytes)
	{
		if (!bytes.Size())
			return;
		ELF_Section sect(name, 0, SECH_TYPE_PROGBITS, 0, 0, 1);
		CopySectionData(sect, bytes);
		executable.AddSection((ELF_Section &&)sect);
	};

	addDebug(".debug_abbrev", dwarf.abbrev);
	addDebug(".debug_info", dwarf.info);
	addDebug(".debug_str", dwarf.str);
	addDebug(".debug_line", dwarf.line);
}

static void AppendBytes(ehs::Vector<ehs::Byte> &dst, const ehs::Vector<ehs::Byte> &src)
{
	if (src.Size())
		dst.Push(&src[0], src.Size());
}

static void AppendSection(ehs::Vector<ehs::Byte> &dst, const Section *src)
{
	if (!src || !src->Size())
		return;
	dst.Push(&(*src)[0], src->Size());
}

static void WriteSizedStr(ehs::Serializer<ehs::UInt_64> &out, const ehs::Str_8 &str)
{
	if (str.Size())
		out.WriteArray(&str[0], str.Size());
	else
		out.Write<ehs::UInt_64>(0);
}

static void WriteSymbolMeta(ehs::Serializer<ehs::UInt_64> &out, const Symbol &sym)
{
	out.Write<ehs::UInt_8>((ehs::UInt_8)sym.GetType());
	WriteSizedStr(out, sym.GetName());
	out.Write(sym.GetLine());
	out.Write(sym.GetAddress());
	out.Write(sym.GetSize());
	WriteSizedStr(out, sym.GetValueType());
	WriteSizedStr(out, sym.GetParentName());
	out.Write<ehs::UInt_64>(sym.GetParams().Size());
	for (ehs::UInt_64 i = 0; i < sym.GetParams().Size(); ++i)
	{
		WriteSizedStr(out, sym.GetParams()[i].typeName);
		WriteSizedStr(out, sym.GetParams()[i].name);
		out.Write<ehs::UInt_8>(sym.GetParams()[i].pointer ? 1 : 0);
	}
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
			sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::VARIABLE)
			continue;

		ehs::Str_8 full = sym.GetName();
		if (full == name || NameEndsWith(full, "::" + name) || NameEndsWith(full, "." + name))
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

static bool FindImportVarIat(const ehs::Array<ehs::Str_8> *names, const ehs::Array<ehs::UInt_64> *vas,
	const ehs::Str_8 &name, ehs::UInt_64 &va)
{
	if (!names || !vas)
		return false;
	for (ehs::UInt_64 i = 0; i < names->Size(); ++i)
	{
		if ((*names)[i] == name)
		{
			va = (*vas)[i];
			return true;
		}
	}
	return false;
}

static void ApplyRelocs(ehs::Vector<ehs::Byte> &text, ehs::UInt_64 unitTextBase, const ehs::Array<Relocation> &relocs,
	const ehs::Array<Symbol> &linkedSymbols, ehs::UInt_64 textVA, ehs::UInt_64 dataVA, bool aarch64,
	const ehs::Array<ehs::Str_8> *importVarNames = nullptr, const ehs::Array<ehs::UInt_64> *importVarIats = nullptr)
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
			ehs::UInt_64 value = 0;
			if (!FindImportVarIat(importVarNames, importVarIats, reloc.symbolName, value) &&
				!FindImportVarIat(importVarNames, importVarIats, target.GetName(), value))
			{
				ehs::UInt_64 base = (target.GetType() == SymbolType::VARIABLE) ? dataVA : textVA;
				value = base + target.GetAddress();
			}
			if (aarch64)
				PatchAbs64AArch64Mov(text, at, value);
			else
				PatchAbs64(text, at, value);
		}
	}
}

bool Linker::WriteArclib(const Compiler &compiler, const ehs::Str_8 &path)
{
	ehs::Console::Write_8("  Packing arclib " + path + "...");
	const Section *textSect = compiler.GetSection(".text");
	const Section *dataSect = compiler.GetSection(".data");
	if (!textSect || (!textSect->Size() && !compiler.GetTemplateSource().Size()))
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	ArctyxLib lib;
	lib.SetTemplates(compiler.GetTemplateSource());
	ehs::Vector<ehs::Byte> text;
	AppendSection(text, textSect);
	lib.SetText((ehs::Vector<ehs::Byte> &&)text);

	if (dataSect && dataSect->Size())
	{
		ehs::Vector<ehs::Byte> data;
		AppendSection(data, dataSect);
		lib.SetData((ehs::Vector<ehs::Byte> &&)data);
	}

	const ehs::Array<Symbol> *symbols = compiler.GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		const Symbol &sym = (*symbols)[i];
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::VARIABLE &&
			sym.GetType() != SymbolType::CONSTRUCTOR && sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::CLASS &&
			sym.GetType() != SymbolType::STRUCTURE && sym.GetType() != SymbolType::MEMBER)
			continue;
		// Keep Extern imports (external + dll parent) and defined symbols.
		lib.AddSymbol(sym);
	}

	const ehs::Array<Relocation> *relocs = compiler.GetRelocs();
	for (ehs::UInt_64 i = 0; i < relocs->Size(); ++i)
		lib.AddReloc((*relocs)[i]);

	return lib.WriteFile(path);
}

bool Linker::LinkExecutable(const Compiler &compiler, const ehs::Str_8 &path)
{
	TargetOS os = compiler.GetTargetOS();
	if (os == TargetOS::Linux)
	{
		bool hasExtern = false;
		const ehs::Array<Symbol> *syms = compiler.GetSymbols();
		for (ehs::UInt_64 i = 0; i < syms->Size(); ++i)
			if ((*syms)[i].IsExternal() && (*syms)[i].GetParentName().Size())
				hasExtern = true;
		const ehs::Array<ArctyxLib> *libs = compiler.GetLibraries();
		for (ehs::UInt_64 li = 0; !hasExtern && li < libs->Size(); ++li)
		{
			const ehs::Array<Symbol> &ls = (*libs)[li].GetSymbols();
			for (ehs::UInt_64 i = 0; i < ls.Size(); ++i)
				if (ls[i].IsExternal() && ls[i].GetParentName().Size())
					hasExtern = true;
		}
		ehs::Console::Write_8(hasExtern
			? "  Emitting ELF64 dynamic " + path + "..."
			: "  Emitting ELF64 " + path + "...");
		return hasExtern ? LinkElf64Dynamic(compiler, path) : LinkElf64(compiler, path);
	}

	if (os == TargetOS::Windows)
	{
		ehs::Console::Write_8("  Emitting PE64 " + path + "...");
		return LinkPe64(compiler, path);
	}

	if (os == TargetOS::MacOS)
	{
		ehs::Console::Write_8("  Emitting Mach-O64 " + path + "...");
		return LinkMachO64(compiler, path);
	}

	ehs::Console::Write_8("Unknown --target; use linux, windows, or macos.");
	return false;
}

bool Linker::LinkShared(const Compiler &compiler, const ehs::Str_8 &path)
{
	if (compiler.GetTargetOS() == TargetOS::Linux)
		return LinkElf64Shared(compiler, path);
	if (compiler.GetTargetOS() == TargetOS::Windows)
	{
		ehs::Console::Write_8("  Emitting PE64 DLL " + path + "...");
		return LinkPe64(compiler, path);
	}
	if (compiler.GetTargetOS() == TargetOS::MacOS)
	{
		ehs::Console::Write_8("  Emitting Mach-O64 dylib " + path + "...");
		return LinkMachO64Shared(compiler, path);
	}

	ehs::Console::Write_8("Unknown --target; use linux, windows, or macos.");
	return false;
}

bool Linker::LinkElf64(const Compiler &compiler, const ehs::Str_8 &path)
{
	const Section *textSect = compiler.GetSection(".text");
	if (!textSect || !textSect->Size())
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	const Section *dataSect = compiler.GetSection(".data");
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();

	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> linkedSymbols;

	// .data: libraries first so absolute addresses baked at 0x402000 stay valid.
	ehs::Vector<ehs::UInt_64> libDataBases;
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		libDataBases.Push(data.Size());
		AppendBytes(data, (*libraries)[li].GetData());
	}
	ehs::UInt_64 mainDataBase = data.Size();
	AppendSection(data, dataSect);

	// .text: main first so e_entry at textVA hits _start; libraries follow.
	ehs::UInt_64 mainTextBase = 0;
	AppendSection(text, textSect);

	ehs::Vector<ehs::UInt_64> libTextBases;
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		libTextBases.Push(text.Size());
		AppendBytes(text, (*libraries)[li].GetText());
	}

	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		const ArctyxLib &lib = (*libraries)[li];
		const ehs::Array<Symbol> &syms = lib.GetSymbols();
		for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
		{
			Symbol sym = syms[i];
			if (sym.IsExternal() && sym.GetParentName().Size())
				continue;
			if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR || sym.GetType() == SymbolType::DESTRUCTOR)
				sym.SetAddress(libTextBases[li] + sym.GetAddress());
			else if (sym.GetType() == SymbolType::VARIABLE)
			{
				/* Enum / Const immediates use address sentinel — not in .data. */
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
		if (sym.IsExternal())
			continue;

		if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR || sym.GetType() == SymbolType::DESTRUCTOR)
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

	constexpr ehs::UInt_64 textFileOff = 0x1000;
	constexpr ehs::UInt_64 textVA = 0x401000;
	constexpr ehs::UInt_64 bakedDataVA = 0x402000;
	const ehs::UInt_64 userDataSize = data.Size();
	// Keep .data off the executable pages when .text grows past 4KiB.
	const ehs::UInt_64 dataVA = (textVA + text.Size() + 0xFFFull) & ~0xFFFull;

	const bool aarch64 = compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64();
	ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
		ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64);

	if (!aarch64 && dataVA != bakedDataVA && userDataSize)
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

	ehs::UInt_16 elfArch = (compiler.GetArchitecture() && compiler.GetArchitecture()->GetElfMachine())
		? compiler.GetArchitecture()->GetElfMachine() : ELF_ARCH_X86_64;
	ELF executable(ELF_BIT_DEPTH_64, ELF_END_LE, ELFH_ABI_SYSTEMV, ELFH_TYPE_EXEC, elfArch);

	ehs::UInt_64 headerLoadSize = executable.GetLastSegmentOffset();

	ELF_Section textSection(".text", textFileOff, SECH_TYPE_PROGBITS, SECH_FLAG_ALLOC | SECH_FLAG_EXEC, textVA, 16);
	CopySectionData(textSection, text);
	executable.AddSection((ELF_Section &&)textSection);

	ehs::UInt_64 dataFileOff = 0;
	ehs::UInt_64 dataSize = data.Size();
	if (dataSize)
	{
		dataFileOff = (textFileOff + text.Size() + 0xFFF) & ~0xFFFull;
		if (dataFileOff < textFileOff + 0x1000)
			dataFileOff = textFileOff + 0x1000;

		ELF_Section dataSection(".data", dataFileOff, SECH_TYPE_PROGBITS, SECH_FLAG_WRITE | SECH_FLAG_ALLOC, dataVA, 8);
		CopySectionData(dataSection, data);
		executable.AddSection((ELF_Section &&)dataSection);
	}

	// Signature metadata (not loaded). Place after loaded image bytes.
	ehs::UInt_64 metaFileOff = dataSize ? dataFileOff + dataSize : textFileOff + text.Size();
	ELF_Section metaSection(".arctyx_meta", metaFileOff, SECH_TYPE_PROGBITS, 0, 0, 1);
	ehs::Serializer<ehs::UInt_64> &metaData = metaSection.GetData();
	metaData.Write<ehs::UInt_64>(linkedSymbols.Size());
	for (ehs::UInt_64 i = 0; i < linkedSymbols.Size(); ++i)
		WriteSymbolMeta(metaData, linkedSymbols[i]);
	executable.AddSection((ELF_Section &&)metaSection);

	ELF_Section strTab(".strtab", 0, SECH_TYPE_STRTAB, 0, 0, 1);
	ehs::Serializer<ehs::UInt_64> &strTabData = strTab.GetData();

	ehs::Str_8 names;
	names.Push('\0');
	names.Push("_start", 6);
	names.Push('\0');

	ehs::Vector<ehs::UInt_32> nameOffsets;
	nameOffsets.Push(1); // _start

	for (ehs::UInt_64 i = 0; i < linkedSymbols.Size(); ++i)
	{
		const Symbol &sym = linkedSymbols[i];
		if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::CONSTRUCTOR &&
			sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::VARIABLE)
			continue;

		nameOffsets.Push((ehs::UInt_32)names.Size());
		names.Push(sym.GetName());
		names.Push('\0');
	}

	strTabData.Resize(names.Size());
	ehs::Util::Copy(&strTabData[0], &names[0], names.Size());
	strTabData.SetOffset(names.Size());
	executable.AddSection((ELF_Section &&)strTab);

	ELF_Section symTab(".symtab", 0, SECH_TYPE_SYMTAB, 0, 0, 8);
	// Indices after InitializeSections: 0 null, 1 .shstrtab, then user sections in add order.
	// With data: 2 .text, 3 .data, 4 .arctyx_meta, 5 .strtab, 6 .symtab
	// Without:   2 .text, 3 .arctyx_meta, 4 .strtab, 5 .symtab
	ehs::UInt_16 strTabIndex = dataSize ? 5 : 4;
	ehs::UInt_16 textIndex = 2;
	ehs::UInt_16 dataIndex = 3;
	symTab.SetLink(strTabIndex);
	symTab.SetInfo(1);
	symTab.SetEntries(SYMH_SIZE);
	ehs::Serializer<ehs::UInt_64> &symTabData = symTab.GetData();

	ELF_Sym nullSym;
	nullSym.Serialize(symTabData);

	ELF_Sym startSym(1, SYM_INFO(SYM_BIND_GLOBAL, SYM_TYPE_FUNC), SYM_VIS_DEFAULT, textIndex, textVA + mainTextBase, 0);
	startSym.Serialize(symTabData);

	ehs::UInt_32 nameIdx = 1;
	for (ehs::UInt_64 i = 0; i < linkedSymbols.Size(); ++i)
	{
		const Symbol &sym = linkedSymbols[i];
		if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR || sym.GetType() == SymbolType::DESTRUCTOR)
		{
			ELF_Sym elfSym(nameOffsets[nameIdx++], SYM_INFO(SYM_BIND_GLOBAL, SYM_TYPE_FUNC), SYM_VIS_DEFAULT, textIndex,
				textVA + sym.GetAddress(), sym.GetSize());
			elfSym.Serialize(symTabData);
		}
		else if (sym.GetType() == SymbolType::VARIABLE && dataSize)
		{
			ELF_Sym elfSym(nameOffsets[nameIdx++], SYM_INFO(SYM_BIND_GLOBAL, SYM_TYPE_OBJECT), SYM_VIS_DEFAULT, dataIndex,
				dataVA + sym.GetAddress(), sym.GetSize());
			elfSym.Serialize(symTabData);
		}
	}

	executable.AddSection((ELF_Section &&)symTab);

	AppendDwarfElfSections(executable, compiler, textVA);

	executable.AddProgram({PRGH_TYPE_LOAD, PRGH_FLAG_READ, 0, 0x400000, headerLoadSize, 0, 0x1000});
	executable.AddProgram({PRGH_TYPE_LOAD, PRGH_FLAG_EXEC | PRGH_FLAG_READ, textFileOff, textVA, text.Size(), 0, 0x1000});

	if (dataSize)
		executable.AddProgram({PRGH_TYPE_LOAD, PRGH_FLAG_WRITE | PRGH_FLAG_READ, dataFileOff, dataVA, dataSize, 0, 0x1000});

	executable.SetEntryPoint(1);

	ehs::File out(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	if (!out.IsValid())
	{
		ehs::Console::Write_8("Linker Error: could not write \"" + path + "\".");
		return false;
	}
	out.WriteSerializer_64(executable.Serialize());
	out.Release();

	return true;
}

static bool IsCompilerVTableSymbolName(const ehs::Str_8 &name)
{
	if (name == "$vtable_init" || name == "$vtables_ready")
		return true;
	return name.Size() > 8 && ehs::Str_8(&name[name.Size() - 8], 8) == ".$vtable";
}

static bool IsDllImportSymbol(const Symbol &sym)
{
	// Extern "lib…" sets IsExternal + parentName (library id). Inheritance uses parentName only.
	if (!sym.IsExternal() || !sym.GetParentName().Size())
		return false;
	/* Enum / Const immediates live in library metadata, not as DLL exports. */
	if (sym.GetType() == SymbolType::VARIABLE &&
		sym.GetAddress() == 18446744073709551615ull)
		return false;
	/* Vtables and $vtable_init belong to the image that defined the class. */
	if (IsCompilerVTableSymbolName(sym.GetName()))
		return false;
	return true;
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

/* Windows 11 24H2+: CUI image + detached allocation so Explorer does not
   create a console, while cmd/PowerShell still wait for the process. */
static ehs::Vector<ehs::Byte> PeBuildDetachedManifestResource(ehs::UInt_32 rsrcRva)
{
	static const char xml[] =
		"<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>"
		"<assembly xmlns=\"urn:schemas-microsoft-com:asm.v1\" manifestVersion=\"1.0\">"
		"<application><windowsSettings>"
		"<consoleAllocationPolicy xmlns=\"http://schemas.microsoft.com/SMI/2024/WindowsSettings\">detached</consoleAllocationPolicy>"
		"</windowsSettings></application></assembly>";
	const ehs::UInt_32 xmlSize = (ehs::UInt_32)(sizeof(xml) - 1);
	const ehs::UInt_32 xmlOff = 0x58;
	ehs::Vector<ehs::Byte> rsrc;
	rsrc.Resize(xmlOff + xmlSize);
	for (ehs::UInt_32 i = 0; i < rsrc.Size(); ++i)
		rsrc[i] = 0;

	auto poke16 = [&](ehs::UInt_32 at, ehs::UInt_16 v)
	{
		rsrc[at] = (ehs::Byte)(v & 0xFF);
		rsrc[at + 1] = (ehs::Byte)((v >> 8) & 0xFF);
	};
	auto poke32 = [&](ehs::UInt_32 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			rsrc[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	/* Type directory: RT_MANIFEST (24). */
	poke16(14, 1);
	poke32(16, 24);
	poke32(20, 0x80000018);
	/* Name directory: CREATEPROCESS_MANIFEST_RESOURCE_ID (1). */
	poke16(0x18 + 14, 1);
	poke32(0x18 + 16, 1);
	poke32(0x18 + 20, 0x80000030);
	/* Language directory: 0x409. */
	poke16(0x30 + 14, 1);
	poke32(0x30 + 16, 0x409);
	poke32(0x30 + 20, 0x48);
	/* Data entry. */
	poke32(0x48, rsrcRva + xmlOff);
	poke32(0x4C, xmlSize);
	for (ehs::UInt_32 i = 0; i < xmlSize; ++i)
		rsrc[xmlOff + i] = (ehs::Byte)xml[i];
	return rsrc;
}

static ehs::Str_8 PeBaseName(const ehs::Str_8 &path)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
		if (path[i] == '/' || path[i] == '\\')
			cut = i + 1;
	if (cut >= path.Size())
		return path;
	return ehs::Str_8(&path[cut], path.Size() - cut);
}

static bool PeHasAbs64Reloc(const ehs::Array<Relocation> &relocs)
{
	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
		if (relocs[i].type == RelocType::ABS64)
			return true;
	return false;
}

static void PeCollectAbs64Rvas(ehs::Vector<ehs::UInt_32> &out, ehs::UInt_32 textRva,
	ehs::UInt_64 unitTextBase, const ehs::Array<Relocation> &relocs)
{
	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
	{
		if (relocs[i].type != RelocType::ABS64)
			continue;
		out.Push((ehs::UInt_32)(textRva + unitTextBase + relocs[i].offset));
	}
}

static void PeSortRvas(ehs::Vector<ehs::UInt_32> &rvas)
{
	for (ehs::UInt_64 i = 1; i < rvas.Size(); ++i)
	{
		ehs::UInt_32 key = rvas[i];
		ehs::UInt_64 j = i;
		while (j > 0 && rvas[j - 1] > key)
		{
			rvas[j] = rvas[j - 1];
			--j;
		}
		rvas[j] = key;
	}
}

static void PeAppendU16(ehs::Vector<ehs::Byte> &out, ehs::UInt_16 v)
{
	out.Push((ehs::Byte)(v & 0xFF));
	out.Push((ehs::Byte)((v >> 8) & 0xFF));
}

static void PeAppendU32(ehs::Vector<ehs::Byte> &out, ehs::UInt_32 v)
{
	for (ehs::UInt_32 b = 0; b < 4; ++b)
		out.Push((ehs::Byte)((v >> (8 * b)) & 0xFF));
}

/* PE base relocation blocks: page RVA, block size, then DIR64 entries. */
static ehs::Vector<ehs::Byte> PeBuildBaseRelocs(ehs::Vector<ehs::UInt_32> rvas)
{
	ehs::Vector<ehs::Byte> out;
	if (!rvas.Size())
		return out;
	PeSortRvas(rvas);

	ehs::UInt_64 i = 0;
	while (i < rvas.Size())
	{
		ehs::UInt_32 page = rvas[i] & ~0xFFFu;
		ehs::UInt_64 start = i;
		while (i < rvas.Size() && (rvas[i] & ~0xFFFu) == page)
			++i;
		ehs::UInt_32 count = (ehs::UInt_32)(i - start);
		ehs::UInt_32 blockSize = 8 + count * 2;
		if (blockSize & 3)
			blockSize += 2;
		PeAppendU32(out, page);
		PeAppendU32(out, blockSize);
		for (ehs::UInt_64 e = start; e < i; ++e)
			PeAppendU16(out, (ehs::UInt_16)(0xA000 | (rvas[e] & 0xFFF)));
		if ((8 + count * 2) & 3)
			PeAppendU16(out, 0);
	}
	return out;
}

static bool PeLiteralName(const ehs::Str_8 &name)
{
	return name.Size() >= 5 && name[0] == '$' && name[1] == 'l' && name[2] == 'i' && name[3] == 't' &&
		name[4] == '.';
}

static bool HideSharedExport(const Symbol &sym)
{
	if (sym.IsPrivate())
		return true;
	ehs::Str_8 name = sym.GetName();
	if (name.Size() >= 8 && name[0] == '$' && name[1] == 's' && name[2] == 't' && name[3] == 'a' &&
		name[4] == 't' && name[5] == 'i' && name[6] == 'c' && name[7] == '.')
		return true;
	if (!sym.IsStatic())
		return false;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
		if (name[i] == '.')
			return false;
	return true;
}

static int PeNameCmp(const ehs::Str_8 &a, const ehs::Str_8 &b)
{
	ehs::UInt_64 n = a.Size() < b.Size() ? a.Size() : b.Size();
	for (ehs::UInt_64 i = 0; i < n; ++i)
	{
		if (a[i] != b[i])
			return a[i] < b[i] ? -1 : 1;
	}
	if (a.Size() == b.Size())
		return 0;
	return a.Size() < b.Size() ? -1 : 1;
}

bool Linker::LinkPe64(const Compiler &compiler, const ehs::Str_8 &path)
{
	const Section *textSect = compiler.GetSection(".text");
	if (!textSect || !textSect->Size())
	{
		ehs::Console::Write_8("Linker Error: .text section is empty.");
		return false;
	}

	const Section *dataSect = compiler.GetSection(".data");
	const ehs::Array<ArctyxLib> *libraries = compiler.GetLibraries();

	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> linkedSymbols;
	ehs::Array<Symbol> importSyms;
	ehs::Array<ehs::Str_8> importVarNames;
	ehs::Array<ehs::UInt_64> importVarIats;

	ehs::Vector<ehs::UInt_64> libDataBases;
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		libDataBases.Push(data.Size());
		AppendBytes(data, (*libraries)[li].GetData());
	}
	ehs::UInt_64 mainDataBase = data.Size();
	AppendSection(data, dataSect);

	ehs::UInt_64 mainTextBase = 0;
	AppendSection(text, textSect);

	ehs::Vector<ehs::UInt_64> libTextBases;
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
	{
		libTextBases.Push(text.Size());
		AppendBytes(text, (*libraries)[li].GetText());
	}

	auto considerImport = [&](const Symbol &sym)
	{
		if (!IsDllImportSymbol(sym))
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
			if (IsDllImportSymbol(sym) || IsCompilerVTableSymbolName(sym.GetName()))
				continue;
			if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR || sym.GetType() == SymbolType::DESTRUCTOR)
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
		if (sym.IsExternal() || IsDllImportSymbol(sym))
			continue;
		if (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR || sym.GetType() == SymbolType::DESTRUCTOR)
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

	const bool shared = compiler.GetMode() == CompileMode::Shared;
	if (!importSyms.Size() && !shared)
	{
		ehs::Console::Write_8("Linker Error: Windows PE requires at least ExitProcess / kernel32 imports.");
		return false;
	}

	// Group imports by DLL.
	ehs::Array<ehs::Str_8> dllNames;
	ehs::Array<ehs::Array<ehs::UInt_64>> dllImportIndices;
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		ehs::Str_8 dll = importSyms[i].GetParentName();
		ehs::SInt_64 dllAt = -1;
		for (ehs::UInt_64 d = 0; d < dllNames.Size(); ++d)
		{
			if (dllNames[d].GetLower() == dll.GetLower())
			{
				dllAt = (ehs::SInt_64)d;
				break;
			}
		}
		if (dllAt < 0)
		{
			dllNames.Push((ehs::Str_8 &&)dll);
			ehs::Array<ehs::UInt_64> idxs;
			idxs.Push(i);
			dllImportIndices.Push((ehs::Array<ehs::UInt_64> &&)idxs);
		}
		else
			dllImportIndices[(ehs::UInt_64)dllAt].Push(i);
	}

	constexpr ehs::UInt_32 fileAlign = 0x200;
	constexpr ehs::UInt_32 sectAlign = 0x1000;
	constexpr ehs::UInt_64 imageBase = 0x140000000ull;

	// Build import .rdata payload (RVAs filled after layout).
	ehs::Vector<ehs::Byte> rdata;
	const ehs::UInt_32 importDescBytes = (ehs::UInt_32)(dllNames.Size() + 1) * 20;
	rdata.Resize(importDescBytes); // placeholders
	for (ehs::UInt_32 z = 0; z < importDescBytes; ++z)
		rdata[z] = 0;

	ehs::Vector<ehs::UInt_32> iltRvaSlot;
	ehs::Vector<ehs::UInt_32> iatRvaSlot;
	ehs::Vector<ehs::UInt_32> nameRvaSlot;
	ehs::Vector<ehs::UInt_32> hintNameRvas;
	iltRvaSlot.Resize(dllNames.Size());
	iatRvaSlot.Resize(dllNames.Size());
	nameRvaSlot.Resize(dllNames.Size());
	hintNameRvas.Resize(importSyms.Size());

	for (ehs::UInt_64 d = 0; d < dllNames.Size(); ++d)
	{
		iltRvaSlot[d] = (ehs::UInt_32)rdata.Size();
		for (ehs::UInt_64 n = 0; n < dllImportIndices[d].Size(); ++n)
			AppendU64(rdata, 0);
		AppendU64(rdata, 0);

		iatRvaSlot[d] = (ehs::UInt_32)rdata.Size();
		for (ehs::UInt_64 n = 0; n < dllImportIndices[d].Size(); ++n)
			AppendU64(rdata, 0);
		AppendU64(rdata, 0);
	}

	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		if (rdata.Size() & 1)
			rdata.Push(0);
		hintNameRvas[i] = (ehs::UInt_32)rdata.Size();
		AppendU16(rdata, 0);
		ehs::Str_8 name = importSyms[i].GetName();
		if (name.Size())
			rdata.Push((ehs::Byte *)&name[0], name.Size());
		rdata.Push(0);
	}

	for (ehs::UInt_64 d = 0; d < dllNames.Size(); ++d)
	{
		nameRvaSlot[d] = (ehs::UInt_32)rdata.Size();
		ehs::Str_8 dll = dllNames[d];
		if (dll.Size())
			rdata.Push((ehs::Byte *)&dll[0], dll.Size());
		rdata.Push(0);
	}

	ehs::UInt_32 exportDirOff = 0;
	ehs::UInt_32 exportDirSize = 0;
	ehs::UInt_32 exportFuncsOff = 0;
	ehs::UInt_32 exportNamesOff = 0;
	ehs::UInt_32 exportOrdsOff = 0;
	ehs::UInt_32 exportDllNameOff = 0;
	ehs::Array<ehs::UInt_64> exportIdx;
	ehs::Vector<ehs::UInt_32> exportNameStrOff;
	if (shared)
	{
		for (ehs::UInt_64 i = 0; i < linkedSymbols.Size(); ++i)
		{
			const Symbol &sym = linkedSymbols[i];
			if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::CONSTRUCTOR &&
				sym.GetType() != SymbolType::DESTRUCTOR &&
				sym.GetType() != SymbolType::METHOD &&
				sym.GetType() != SymbolType::VARIABLE)
				continue;
			if (sym.GetType() == SymbolType::VARIABLE &&
				sym.GetAddress() == 18446744073709551615ull)
				continue;
			if (PeLiteralName(sym.GetName()) || HideSharedExport(sym))
				continue;
			exportIdx.Push(i);
		}
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
		{
			for (ehs::UInt_64 j = i + 1; j < exportIdx.Size(); ++j)
			{
				if (PeNameCmp(linkedSymbols[exportIdx[j]].GetName(), linkedSymbols[exportIdx[i]].GetName()) < 0)
				{
					ehs::UInt_64 tmp = exportIdx[i];
					exportIdx[i] = exportIdx[j];
					exportIdx[j] = tmp;
				}
			}
		}

		exportDirOff = (ehs::UInt_32)rdata.Size();
		for (ehs::UInt_32 z = 0; z < 40; ++z)
			rdata.Push(0);
		exportFuncsOff = (ehs::UInt_32)rdata.Size();
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
		{
			const Symbol &exp = linkedSymbols[exportIdx[i]];
			if (exp.GetType() == SymbolType::VARIABLE)
				AppendU32(rdata, 0);
			else
				AppendU32(rdata, 0x1000 + (ehs::UInt_32)exp.GetAddress());
		}
		exportNamesOff = (ehs::UInt_32)rdata.Size();
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
			AppendU32(rdata, 0);
		exportOrdsOff = (ehs::UInt_32)rdata.Size();
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
			AppendU16(rdata, (ehs::UInt_16)i);
		exportDllNameOff = (ehs::UInt_32)rdata.Size();
		ehs::Str_8 dllName = PeBaseName(path);
		if (dllName.Size())
			rdata.Push((ehs::Byte *)&dllName[0], dllName.Size());
		rdata.Push(0);
		exportNameStrOff.Resize(exportIdx.Size());
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
		{
			exportNameStrOff[i] = (ehs::UInt_32)rdata.Size();
			ehs::Str_8 nm = linkedSymbols[exportIdx[i]].GetName();
			if (nm.Size())
				rdata.Push((ehs::Byte *)&nm[0], nm.Size());
			rdata.Push(0);
		}
		exportDirSize = (ehs::UInt_32)rdata.Size() - exportDirOff;
	}

	const bool aarch64 = compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64();

	// Import thunks: x64 jmp [rip+rel32]; aarch64 ldr x16, literal; br x16
	ehs::Vector<ehs::UInt_64> thunkOff;
	ehs::Vector<ehs::UInt_64> thunkRelPatch;
	thunkOff.Resize(importSyms.Size());
	thunkRelPatch.Resize(importSyms.Size());
	for (ehs::UInt_64 i = 0; i < importSyms.Size(); ++i)
	{
		thunkOff[i] = text.Size();
		if (aarch64)
		{
			// ldr x16, #12; ldr x16, [x16]; br x16; .quad iatVA
			AppendU32(text, 0x58000070); // ldr x16, #12 (imm19=3)
			AppendU32(text, 0xF9400210); // ldr x16, [x16]
			AppendU32(text, 0xD61F0200); // br x16
			thunkRelPatch[i] = text.Size();
			AppendU64(text, 0); // IAT VA
		}
		else
		{
			text.Push(0xFF);
			text.Push(0x25);
			thunkRelPatch[i] = text.Size();
			AppendU32(text, 0);
		}
		Symbol thunkSym = importSyms[i];
		thunkSym.SetExternal(false);
		thunkSym.SetParentName(ehs::Str_8());
		thunkSym.SetAddress(thunkOff[i]);
		linkedSymbols.Push((Symbol &&)thunkSym);
	}

	ehs::Serializer<ehs::UInt_64> metaBytes;
	if (shared)
	{
		ArctyxLib meta;
		const ehs::Array<Symbol> *syms = compiler.GetSymbols();
		for (ehs::UInt_64 i = 0; syms && i < syms->Size(); ++i)
		{
			const Symbol &sym = (*syms)[i];
			if (sym.IsExternal() || PeLiteralName(sym.GetName()))
				continue;
			if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::VARIABLE &&
				sym.GetType() != SymbolType::CONSTRUCTOR && sym.GetType() != SymbolType::DESTRUCTOR &&
			sym.GetType() != SymbolType::CLASS &&
				sym.GetType() != SymbolType::STRUCTURE && sym.GetType() != SymbolType::MEMBER &&
				sym.GetType() != SymbolType::METHOD)
				continue;
			meta.AddSymbol(sym);
		}
		meta.SetTemplates(compiler.GetTemplateSource());
		metaBytes = meta.Serialize();
	}

	const ehs::UInt_32 textRva = sectAlign;
	const ehs::UInt_32 textSize = (ehs::UInt_32)text.Size();
	const ehs::UInt_32 textVirt = AlignUp32(textSize, sectAlign);
	const ehs::UInt_32 textRaw = AlignUp32(textSize, fileAlign);

	const bool aarch64Pe = compiler.GetArchitecture() && compiler.GetArchitecture()->IsAArch64();
	bool needReloc = !aarch64Pe && PeHasAbs64Reloc(*compiler.GetRelocs());
	for (ehs::UInt_64 li = 0; !needReloc && li < libraries->Size(); ++li)
		needReloc = !aarch64Pe && PeHasAbs64Reloc((*libraries)[li].GetRelocs());

	const ehs::UInt_64 textVAEarly = imageBase + sectAlign;
	DwarfSections dwarf;
	const bool haveDwarf = compiler.IsDebugEnabled() && !compiler.GetDebugInfo().Empty();
	if (haveDwarf)
		dwarf = compiler.GetDebugInfo().EmitDwarf4(textVAEarly);

	const ehs::UInt_32 dataSizePreview = (ehs::UInt_32)data.Size();
	const bool guiSubsystem = compiler.IsGuiSubsystem();
	const bool wantDetachedManifest = !shared && !guiSubsystem;
	ehs::UInt_16 sectionsPreview = dataSizePreview ? 3 : 2;
	if (shared)
		++sectionsPreview;
	if (needReloc)
		++sectionsPreview;
	if (wantDetachedManifest)
		++sectionsPreview;
	if (haveDwarf)
		sectionsPreview = (ehs::UInt_16)(sectionsPreview + 4);
	const ehs::UInt_32 sizeOfHeaders = AlignUp32(0x80 + 4 + 20 + 0xF0 + (ehs::UInt_32)sectionsPreview * 40, fileAlign);
	const ehs::UInt_32 textFile = sizeOfHeaders;

	const ehs::UInt_32 rdataRva = textRva + textVirt;
	const ehs::UInt_32 rdataFile = textFile + textRaw;
	const ehs::UInt_32 rdataSize = (ehs::UInt_32)rdata.Size();
	ehs::UInt_32 rdataVirt = AlignUp32(rdataSize ? rdataSize : 1, sectAlign);
	const ehs::UInt_32 rdataRaw = AlignUp32(rdataSize ? rdataSize : 1, fileAlign);

	// Small images keep .data at RVA 0x5000 (GetDataBaseVA). Larger images place
	// .data on the next section page; ApplyRelocs writes the real data VA.
	ehs::UInt_32 dataRva = 0x5000;
	if (rdataRva + rdataVirt > dataRva)
		dataRva = AlignUp32(rdataRva + rdataVirt, sectAlign);
	if (dataRva > rdataRva + rdataVirt)
		rdataVirt = dataRva - rdataRva;
	const ehs::UInt_32 dataFile = rdataFile + rdataRaw;
	const ehs::UInt_32 dataSize = (ehs::UInt_32)data.Size();
	const ehs::UInt_32 dataVirt = dataSize ? AlignUp32(dataSize, sectAlign) : sectAlign;
	const ehs::UInt_32 dataRaw = dataSize ? AlignUp32(dataSize, fileAlign) : fileAlign;

	ehs::UInt_16 sections = dataSize ? 3 : 2;
	if (shared)
		++sections;
	if (needReloc)
		++sections;
	if (wantDetachedManifest)
		++sections;
	if (haveDwarf)
		sections = (ehs::UInt_16)(sections + 4);
	const ehs::UInt_32 metaSize = shared ? (ehs::UInt_32)metaBytes.Size() : 0;
	const ehs::UInt_32 metaVirt = shared ? AlignUp32(metaSize ? metaSize : 1, sectAlign) : 0;
	const ehs::UInt_32 metaRaw = shared ? AlignUp32(metaSize ? metaSize : 1, fileAlign) : 0;
	const ehs::UInt_32 metaRva = dataSize ? (dataRva + dataVirt) : (rdataRva + rdataVirt);
	const ehs::UInt_32 metaFile = dataFile + (dataSize ? dataRaw : 0);
	ehs::UInt_32 sizeOfImage = dataSize ? (dataRva + dataVirt) : (rdataRva + rdataVirt);
	if (shared)
		sizeOfImage = metaRva + metaVirt;

	// Patch import descriptors + ILT/IAT entries now that rdataRva is known.
	auto writeU32At = [&](ehs::UInt_32 at, ehs::UInt_32 v)
	{
		rdata[at] = (ehs::Byte)(v & 0xFF);
		rdata[at + 1] = (ehs::Byte)((v >> 8) & 0xFF);
		rdata[at + 2] = (ehs::Byte)((v >> 16) & 0xFF);
		rdata[at + 3] = (ehs::Byte)((v >> 24) & 0xFF);
	};
	auto writeU64At = [&](ehs::UInt_32 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			rdata[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	for (ehs::UInt_64 d = 0; d < dllNames.Size(); ++d)
	{
		ehs::UInt_32 desc = (ehs::UInt_32)d * 20;
		writeU32At(desc + 0, rdataRva + iltRvaSlot[d]); // OriginalFirstThunk
		writeU32At(desc + 4, 0);
		writeU32At(desc + 8, 0);
		writeU32At(desc + 12, rdataRva + nameRvaSlot[d]);
		writeU32At(desc + 16, rdataRva + iatRvaSlot[d]); // FirstThunk

		for (ehs::UInt_64 n = 0; n < dllImportIndices[d].Size(); ++n)
		{
			ehs::UInt_64 importIndex = dllImportIndices[d][n];
			ehs::UInt_64 hintRva = rdataRva + hintNameRvas[importIndex];
			writeU64At(iltRvaSlot[d] + (ehs::UInt_32)n * 8, hintRva);
			writeU64At(iatRvaSlot[d] + (ehs::UInt_32)n * 8, hintRva);

			ehs::UInt_64 thunkVA = imageBase + textRva + thunkOff[importIndex];
			ehs::UInt_64 iatVA = imageBase + rdataRva + iatRvaSlot[d] + n * 8;
			if (importSyms[importIndex].GetType() == SymbolType::VARIABLE)
			{
				importVarNames.Push(importSyms[importIndex].GetName());
				importVarIats.Push(iatVA);
			}
			ehs::UInt_32 patchAt = (ehs::UInt_32)thunkRelPatch[importIndex];
			if (aarch64)
			{
				for (ehs::UInt_32 b = 0; b < 8; ++b)
					text[patchAt + b] = (ehs::Byte)((iatVA >> (8 * b)) & 0xFF);
				(void)thunkVA;
			}
			else
			{
				ehs::SInt_32 rel = (ehs::SInt_32)(iatVA - (thunkVA + 6));
				text[patchAt] = (ehs::Byte)(rel & 0xFF);
				text[patchAt + 1] = (ehs::Byte)((rel >> 8) & 0xFF);
				text[patchAt + 2] = (ehs::Byte)((rel >> 16) & 0xFF);
				text[patchAt + 3] = (ehs::Byte)((rel >> 24) & 0xFF);
			}
		}
	}

	if (shared)
	{
		writeU32At(exportDirOff + 12, rdataRva + exportDllNameOff);
		writeU32At(exportDirOff + 16, 1);
		writeU32At(exportDirOff + 20, (ehs::UInt_32)exportIdx.Size());
		writeU32At(exportDirOff + 24, (ehs::UInt_32)exportIdx.Size());
		writeU32At(exportDirOff + 28, rdataRva + exportFuncsOff);
		writeU32At(exportDirOff + 32, rdataRva + exportNamesOff);
		writeU32At(exportDirOff + 36, rdataRva + exportOrdsOff);
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
			writeU32At(exportNamesOff + (ehs::UInt_32)i * 4, rdataRva + exportNameStrOff[i]);
		for (ehs::UInt_64 i = 0; i < exportIdx.Size(); ++i)
		{
			const Symbol &exp = linkedSymbols[exportIdx[i]];
			if (exp.GetType() == SymbolType::VARIABLE)
				writeU32At(exportFuncsOff + (ehs::UInt_32)i * 4, dataRva + (ehs::UInt_32)exp.GetAddress());
		}
	}

	const ehs::UInt_64 textVA = imageBase + textRva;
	const ehs::UInt_64 dataVA = imageBase + dataRva;
	ApplyRelocs(text, mainTextBase, *compiler.GetRelocs(), linkedSymbols, textVA, dataVA, aarch64,
		&importVarNames, &importVarIats);
	for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
		ApplyRelocs(text, libTextBases[li], (*libraries)[li].GetRelocs(), linkedSymbols, textVA, dataVA, aarch64,
			&importVarNames, &importVarIats);

	ehs::Vector<ehs::Byte> relocBytes;
	ehs::UInt_32 relocRva = 0;
	ehs::UInt_32 relocSize = 0;
	ehs::UInt_32 relocVirt = 0;
	ehs::UInt_32 relocRaw = 0;
	ehs::UInt_32 relocFile = 0;
	if (needReloc)
	{
		ehs::Vector<ehs::UInt_32> relocRvas;
		PeCollectAbs64Rvas(relocRvas, textRva, mainTextBase, *compiler.GetRelocs());
		for (ehs::UInt_64 li = 0; li < libraries->Size(); ++li)
			PeCollectAbs64Rvas(relocRvas, textRva, libTextBases[li], (*libraries)[li].GetRelocs());
		relocBytes = PeBuildBaseRelocs((ehs::Vector<ehs::UInt_32> &&)relocRvas);
		relocSize = (ehs::UInt_32)relocBytes.Size();
		relocVirt = AlignUp32(relocSize ? relocSize : 1, sectAlign);
		relocRaw = AlignUp32(relocSize ? relocSize : 1, fileAlign);
		relocRva = sizeOfImage;
		relocFile = metaFile + (shared ? metaRaw : 0);
		sizeOfImage = relocRva + relocVirt;
	}

	ehs::UInt_32 rsrcRva = 0;
	ehs::UInt_32 rsrcSize = 0;
	ehs::UInt_32 rsrcVirt = 0;
	ehs::UInt_32 rsrcRaw = 0;
	ehs::UInt_32 rsrcFile = 0;
	ehs::Vector<ehs::Byte> rsrcBytes;
	if (wantDetachedManifest)
	{
		rsrcRva = sizeOfImage;
		rsrcFile = (needReloc && relocSize) ? (relocFile + relocRaw) : (metaFile + (shared ? metaRaw : 0));
		rsrcBytes = PeBuildDetachedManifestResource(rsrcRva);
		rsrcSize = (ehs::UInt_32)rsrcBytes.Size();
		rsrcVirt = AlignUp32(rsrcSize ? rsrcSize : 1, sectAlign);
		rsrcRaw = AlignUp32(rsrcSize ? rsrcSize : 1, fileAlign);
		sizeOfImage = rsrcRva + rsrcVirt;
	}

	struct PeDebugSect
	{
		const char *name;
		const ehs::Vector<ehs::Byte> *bytes;
		ehs::UInt_32 size;
		ehs::UInt_32 virt;
		ehs::UInt_32 raw;
		ehs::UInt_32 rva;
		ehs::UInt_32 fileOff;
	};
	PeDebugSect debugSects[4] = {
		{".debug_abbrev", &dwarf.abbrev, 0, 0, 0, 0, 0},
		{".debug_info", &dwarf.info, 0, 0, 0, 0, 0},
		{".debug_str", &dwarf.str, 0, 0, 0, 0, 0},
		{".debug_line", &dwarf.line, 0, 0, 0, 0, 0},
	};
	ehs::UInt_32 debugFile = relocFile + ((needReloc && relocSize) ? relocRaw : 0);
	if (!(needReloc && relocSize))
		debugFile = metaFile + (shared ? metaRaw : 0);
	if (wantDetachedManifest)
		debugFile = rsrcFile + rsrcRaw;
	ehs::Vector<ehs::Byte> coffStrings;
	coffStrings.Push(0);
	coffStrings.Push(0);
	coffStrings.Push(0);
	coffStrings.Push(0);
	if (haveDwarf)
	{
		for (ehs::UInt_32 di = 0; di < 4; ++di)
		{
			debugSects[di].size = (ehs::UInt_32)debugSects[di].bytes->Size();
			debugSects[di].virt = AlignUp32(debugSects[di].size ? debugSects[di].size : 1, sectAlign);
			debugSects[di].raw = AlignUp32(debugSects[di].size ? debugSects[di].size : 1, fileAlign);
			debugSects[di].rva = sizeOfImage;
			debugSects[di].fileOff = debugFile;
			sizeOfImage += debugSects[di].virt;
			debugFile += debugSects[di].raw;
			const char *nm = debugSects[di].name;
			for (ehs::UInt_32 ci = 0; nm[ci]; ++ci)
				coffStrings.Push((ehs::Byte)nm[ci]);
			coffStrings.Push(0);
		}
		ehs::UInt_32 strSize = (ehs::UInt_32)coffStrings.Size();
		coffStrings[0] = (ehs::Byte)(strSize & 0xFF);
		coffStrings[1] = (ehs::Byte)((strSize >> 8) & 0xFF);
		coffStrings[2] = (ehs::Byte)((strSize >> 16) & 0xFF);
		coffStrings[3] = (ehs::Byte)((strSize >> 24) & 0xFF);
	}

	// Absolute data addresses in Windows libs were baked for Linux 0x402000 — Windows Console
	// uses lea of locals / GetStdHandle; string literals use GetDataBaseVA. Ensure compiler
	// data base for Windows matches PE data VA when compiling. (Handled below if needed.)

	ehs::UInt_32 debugRawTotal = 0;
	if (haveDwarf)
	{
		for (ehs::UInt_32 di = 0; di < 4; ++di)
			debugRawTotal += debugSects[di].raw;
	}
	ehs::Vector<ehs::Byte> file;
	file.Resize(sizeOfHeaders + textRaw + rdataRaw + (dataSize ? dataRaw : 0) + metaRaw + relocRaw + rsrcRaw + debugRawTotal + (haveDwarf ? (ehs::UInt_32)coffStrings.Size() : 0));
	for (ehs::UInt_64 i = 0; i < file.Size(); ++i)
		file[i] = 0;

	// Standard DOS header + stub so the PE image matches what the Windows loader expects.
	static const ehs::Byte dosHdr[128] = {
		'M', 'Z', 0x90, 0x00, 0x03, 0x00, 0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0x00, 0x00,
		0xB8, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
		0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
		0x0E, 0x1F, 0xBA, 0x0E, 0x00, 0xB4, 0x09, 0xCD, 0x21, 0xB8, 0x01, 0x4C, 0xCD, 0x21, 0x54, 0x68,
		0x69, 0x73, 0x20, 0x70, 0x72, 0x6F, 0x67, 0x72, 0x61, 0x6D, 0x20, 0x63, 0x61, 0x6E, 0x6E, 0x6F,
		0x74, 0x20, 0x62, 0x65, 0x20, 0x72, 0x75, 0x6E, 0x20, 0x69, 0x6E, 0x20, 0x44, 0x4F, 0x53, 0x20,
		0x6D, 0x6F, 0x64, 0x65, 0x2E, 0x0D, 0x0D, 0x0A, 0x24, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00
	};
	for (ehs::UInt_32 i = 0; i < 128; ++i)
		file[i] = dosHdr[i];
	ehs::UInt_32 lfanew = 0x80;

	auto pokeU16 = [&](ehs::UInt_32 at, ehs::UInt_16 v)
	{
		file[at] = (ehs::Byte)(v & 0xFF);
		file[at + 1] = (ehs::Byte)((v >> 8) & 0xFF);
	};
	auto pokeU32 = [&](ehs::UInt_32 at, ehs::UInt_32 v)
	{
		for (ehs::UInt_32 b = 0; b < 4; ++b)
			file[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};
	auto pokeU64 = [&](ehs::UInt_32 at, ehs::UInt_64 v)
	{
		for (ehs::UInt_32 b = 0; b < 8; ++b)
			file[at + b] = (ehs::Byte)((v >> (8 * b)) & 0xFF);
	};

	// PE signature
	file[lfanew] = 'P'; file[lfanew + 1] = 'E';
	ehs::UInt_32 coff = lfanew + 4;
	ehs::UInt_16 peMachine = (compiler.GetArchitecture() && compiler.GetArchitecture()->GetPeMachine())
		? compiler.GetArchitecture()->GetPeMachine() : 0x8664;
	pokeU16(coff + 0, peMachine);
	pokeU16(coff + 2, sections);
	pokeU32(coff + 4, 0x5F000000);
	pokeU32(coff + 8, haveDwarf ? debugFile : 0);
	pokeU32(coff + 12, 0);
	pokeU16(coff + 16, 0xF0); // size of optional header
	pokeU16(coff + 18, shared ? 0x2022 : 0x22); // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE [| DLL]

	ehs::UInt_32 opt = coff + 20;
	pokeU16(opt + 0, 0x20B);
	/* Windows 8+ / AppLocker can reject images whose linker version is below 2.50. */
	file[opt + 2] = 14; file[opt + 3] = 0;
	pokeU32(opt + 4, textRaw);
	pokeU32(opt + 8, rdataRaw + dataRaw + relocRaw + rsrcRaw + debugRawTotal);
	pokeU32(opt + 12, 0);
	pokeU32(opt + 16, shared ? 0 : textRva); // AddressOfEntryPoint
	pokeU32(opt + 20, textRva); // BaseOfCode
	pokeU64(opt + 24, imageBase);
	pokeU32(opt + 32, sectAlign);
	pokeU32(opt + 36, fileAlign);
	pokeU16(opt + 40, 6); // MajorOperatingSystemVersion
	pokeU16(opt + 42, 0);
	pokeU16(opt + 44, 0);
	pokeU16(opt + 46, 0);
	pokeU16(opt + 48, 6); // MajorSubsystemVersion
	pokeU16(opt + 50, 0);
	pokeU32(opt + 52, 0);
	pokeU32(opt + 56, sizeOfImage);
	pokeU32(opt + 60, sizeOfHeaders);
	pokeU32(opt + 64, 0); // checksum
	/* Default Windows executables are CUI so shells wait, with a detached
	   allocation policy so launching them does not create a console window.
	   --gui selects the GUI subsystem. DLLs keep CUI. */
	pokeU16(opt + 68, (shared || !guiSubsystem) ? 3 : 2);
	/* AArch64 PE keeps absolute MOVZ/MOVK addresses, so it loads at ImageBase.
	   x64 PE records DIR64 base relocations and can use ASLR. */
	pokeU16(opt + 70, aarch64Pe ? 0x100 : 0x160);
	pokeU64(opt + 72, 0x100000); // stack reserve
	pokeU64(opt + 80, 0x1000);
	pokeU64(opt + 88, 0x100000);
	pokeU64(opt + 96, 0x1000);
	pokeU32(opt + 104, 0);
	pokeU32(opt + 108, 16); // number of RVA/Sizes

	// Data directories: export at 0, import at 1
	ehs::UInt_32 dd = opt + 112;
	if (shared)
	{
		pokeU32(dd + 0, rdataRva + exportDirOff);
		pokeU32(dd + 4, exportDirSize);
	}
	if (dllNames.Size())
	{
		pokeU32(dd + 8, rdataRva); // Import Table RVA
		pokeU32(dd + 12, importDescBytes);
		pokeU32(dd + 96, rdataRva + iatRvaSlot[0]); // IAT approx first DLL
		pokeU32(dd + 100, (ehs::UInt_32)(dllImportIndices[0].Size() + 1) * 8);
	}
	if (needReloc && relocSize)
	{
		pokeU32(dd + 40, relocRva); // Base Relocation Table
		pokeU32(dd + 44, relocSize);
	}
	if (wantDetachedManifest && rsrcSize)
	{
		pokeU32(dd + 16, rsrcRva); // Resource Table
		pokeU32(dd + 20, rsrcSize);
	}

	ehs::UInt_32 sec = opt + 112 + 16 * 8; // after data dirs
	auto writeSection = [&](ehs::UInt_32 at, const char *name, ehs::UInt_32 vSize, ehs::UInt_32 vAddr,
		ehs::UInt_32 rawSize, ehs::UInt_32 rawPtr, ehs::UInt_32 chars)
	{
		ehs::UInt_32 nameLen = 0;
		while (name[nameLen])
			++nameLen;
		if (nameLen <= 8)
		{
			for (ehs::UInt_32 i = 0; i < 8; ++i)
				file[at + i] = (i < nameLen) ? (ehs::Byte)name[i] : 0;
		}
		else
		{
			/* PE names longer than 8 bytes are "/offset" into the COFF string table. */
			ehs::UInt_32 off = 4;
			for (ehs::UInt_32 si = 0; si < 4; ++si)
			{
				const char *prev = debugSects[si].name;
				ehs::UInt_32 same = 1;
				ehs::UInt_32 pi = 0;
				while (prev[pi] || name[pi])
				{
					if (prev[pi] != name[pi])
					{
						same = 0;
						break;
					}
					++pi;
				}
				if (same)
					break;
				ehs::UInt_32 plen = 0;
				while (prev[plen])
					++plen;
				off += plen + 1;
			}
			char slash[8];
			for (ehs::UInt_32 zi = 0; zi < 8; ++zi)
				slash[zi] = 0;
			slash[0] = '/';
			ehs::UInt_32 digits[8];
			ehs::UInt_32 nd = 0;
			ehs::UInt_32 tmp = off;
			if (tmp == 0)
				digits[nd++] = 0;
			while (tmp)
			{
				digits[nd++] = tmp % 10;
				tmp /= 10;
			}
			ehs::UInt_32 wi = 1;
			while (nd)
				slash[wi++] = (char)('0' + digits[--nd]);
			for (ehs::UInt_32 i = 0; i < 8; ++i)
				file[at + i] = (ehs::Byte)slash[i];
		}
		pokeU32(at + 8, vSize);
		pokeU32(at + 12, vAddr);
		pokeU32(at + 16, rawSize);
		pokeU32(at + 20, rawPtr);
		pokeU32(at + 36, chars);
	};

	writeSection(sec + 0, ".text", textSize, textRva, textRaw, textFile, 0x60000020);
	writeSection(sec + 40, ".rdata", rdataVirt, rdataRva, rdataRaw, rdataFile, 0x40000040);
	ehs::UInt_32 nextSec = 80;
	if (dataSize)
	{
		writeSection(sec + nextSec, ".data", dataSize, dataRva, dataRaw, dataFile, 0xC0000040);
		nextSec += 40;
	}
	if (shared)
	{
		writeSection(sec + nextSec, ".arctyx", metaSize, metaRva, metaRaw, metaFile, 0x40000040);
		nextSec += 40;
	}
	if (needReloc && relocSize)
	{
		writeSection(sec + nextSec, ".reloc", relocSize, relocRva, relocRaw, relocFile, 0x42000040);
		nextSec += 40;
	}
	if (wantDetachedManifest && rsrcSize)
	{
		writeSection(sec + nextSec, ".rsrc", rsrcSize, rsrcRva, rsrcRaw, rsrcFile, 0x40000040);
		nextSec += 40;
	}
	if (haveDwarf)
	{
		for (ehs::UInt_32 di = 0; di < 4; ++di)
		{
			writeSection(sec + nextSec, debugSects[di].name, debugSects[di].size, debugSects[di].rva,
				debugSects[di].raw, debugSects[di].fileOff, 0x42100040);
			nextSec += 40;
		}
	}

	for (ehs::UInt_32 i = 0; i < textSize; ++i)
		file[textFile + i] = text[i];
	for (ehs::UInt_32 i = 0; i < rdataSize; ++i)
		file[rdataFile + i] = rdata[i];
	for (ehs::UInt_32 i = 0; i < dataSize; ++i)
		file[dataFile + i] = data[i];
	for (ehs::UInt_32 i = 0; i < metaSize; ++i)
		file[metaFile + i] = metaBytes[i];
	for (ehs::UInt_32 i = 0; i < relocSize; ++i)
		file[relocFile + i] = relocBytes[i];
	for (ehs::UInt_32 i = 0; i < rsrcSize; ++i)
		file[rsrcFile + i] = rsrcBytes[i];
	if (haveDwarf)
	{
		for (ehs::UInt_32 di = 0; di < 4; ++di)
		{
			const ehs::Vector<ehs::Byte> &bytes = *debugSects[di].bytes;
			for (ehs::UInt_32 i = 0; i < debugSects[di].size; ++i)
				file[debugSects[di].fileOff + i] = bytes[i];
		}
		for (ehs::UInt_32 i = 0; i < coffStrings.Size(); ++i)
			file[debugFile + i] = coffStrings[i];
	}

	ehs::File out(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	if (!out.IsValid())
	{
		ehs::Console::Write_8("Linker Error: could not write \"" + path + "\".");
		return false;
	}
	ehs::UInt_64 wrote = out.Write(file.Size() ? &file[0] : nullptr, file.Size());
	out.Release();
	if (wrote != file.Size())
	{
		ehs::Console::Write_8("Linker Error: short write to \"" + path + "\".");
		return false;
	}
	return true;
}
