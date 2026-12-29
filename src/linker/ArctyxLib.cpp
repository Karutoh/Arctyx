#include "arctyx/linker/ArctyxLib.h"

#include <ehs/io/Console.h>
#include <ehs/io/File.h>
#include <ehs/Util.h>

static void WriteSizedStr(ehs::Serializer<ehs::UInt_64> &out, const ehs::Str_8 &str)
{
	if (str.Size())
		out.WriteArray(&str[0], str.Size());
	else
		out.Write<ehs::UInt_64>(0);
}

/* A read past the end moves the offset beyond the size, so every later read fails too. */
static bool IsDamaged(const ehs::Serializer<ehs::UInt_64> &in)
{
	return in.GetOffset() > in.Size();
}

static bool HasBytes(ehs::Serializer<ehs::UInt_64> &in, ehs::UInt_64 count)
{
	if (!IsDamaged(in) && count <= in.Size() - in.GetOffset())
		return true;
	in.SetOffset(in.Size() + 1);
	return false;
}

template<typename T>
static T ReadValue(ehs::Serializer<ehs::UInt_64> &in)
{
	return HasBytes(in, sizeof(T)) ? in.Read<T>() : (T)0;
}

static ehs::Str_8 ReadSizedStr(ehs::Serializer<ehs::UInt_64> &in)
{
	ehs::UInt_64 len = ReadValue<ehs::UInt_64>(in);
	if (!len || !HasBytes(in, len))
		return {};

	ehs::Str_8 str(len);
	for (ehs::UInt_64 i = 0; i < len; ++i)
		str[i] = in.Read<ehs::Char_8>();
	return str;
}

static void WriteSymbol(ehs::Serializer<ehs::UInt_64> &out, const Symbol &sym)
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
		out.Write<ehs::UInt_8>(sym.GetParams()[i].move ? 1 : 0);
		out.Write<ehs::UInt_8>(sym.GetParams()[i].pointeeConst ? 1 : 0);
		out.Write<ehs::UInt_8>(sym.GetParams()[i].reference ? 1 : 0);
		const ehs::Vector<Token> &defaultArg = sym.GetParams()[i].defaultArg;
		out.Write<ehs::UInt_64>(sym.GetParams()[i].hasDefault ? defaultArg.Size() : 0);
		for (ehs::UInt_64 t = 0; sym.GetParams()[i].hasDefault && t < defaultArg.Size(); ++t)
		{
			out.Write<ehs::UInt_8>((ehs::UInt_8)defaultArg[t].GetType());
			WriteSizedStr(out, defaultArg[t].GetLiteral());
		}
	}
	out.Write<ehs::UInt_64>(sym.GetReturns().Size());
	for (ehs::UInt_64 i = 0; i < sym.GetReturns().Size(); ++i)
	{
		WriteSizedStr(out, sym.GetReturns()[i].typeName);
		out.Write<ehs::UInt_8>(sym.GetReturns()[i].pointer ? 1 : 0);
		out.Write<ehs::UInt_8>(sym.GetReturns()[i].reference ? 1 : 0);
	}
	out.Write<ehs::UInt_8>(sym.IsExternal() ? 1 : 0);
	out.Write<ehs::UInt_8>(sym.GetFlags());
	out.Write<ehs::UInt_8>((ehs::UInt_8)sym.GetReturnKind());
	out.Write<ehs::UInt_32>(sym.GetSlot());
}

static Symbol ReadSymbol(ehs::Serializer<ehs::UInt_64> &in, ehs::UInt_32 version)
{
	SymbolType type = (SymbolType)ReadValue<ehs::UInt_8>(in);
	ehs::Str_8 name = ReadSizedStr(in);
	ehs::UInt_64 line = ReadValue<ehs::UInt_64>(in);
	Symbol sym(type, (ehs::Str_8 &&)name, line);
	sym.SetAddress(ReadValue<ehs::UInt_64>(in));
	sym.SetSize(ReadValue<ehs::UInt_64>(in));
	sym.SetValueType(ReadSizedStr(in));
	sym.SetParentName(ReadSizedStr(in));

	ehs::UInt_64 paramCount = ReadValue<ehs::UInt_64>(in);
	for (ehs::UInt_64 i = 0; i < paramCount && !IsDamaged(in); ++i)
	{
		ehs::Str_8 typeName = ReadSizedStr(in);
		ehs::Str_8 paramName = ReadSizedStr(in);
		bool pointer = ReadValue<ehs::UInt_8>(in) != 0;
		bool move = false;
		if (version >= 3)
			move = ReadValue<ehs::UInt_8>(in) != 0;
		SymbolParam loaded{(ehs::Str_8 &&)typeName, (ehs::Str_8 &&)paramName, pointer, move};
		if (version >= 6)
		{
			loaded.pointeeConst = ReadValue<ehs::UInt_8>(in) != 0;
			loaded.reference = ReadValue<ehs::UInt_8>(in) != 0;
		}
		const ehs::UInt_64 defaultSize = version >= 7 ? ReadValue<ehs::UInt_64>(in) : 0;
		loaded.hasDefault = defaultSize > 0;
		for (ehs::UInt_64 t = 0; t < defaultSize && !IsDamaged(in); ++t)
		{
			const TokenT tokenType = (TokenT)ReadValue<ehs::UInt_8>(in);
			loaded.defaultArg.Push(Token(tokenType, ReadSizedStr(in)));
		}
		sym.AddParam((SymbolParam &&)loaded);
	}

	if (version >= 8)
	{
		ehs::UInt_64 returnCount = ReadValue<ehs::UInt_64>(in);
		for (ehs::UInt_64 i = 0; i < returnCount && !IsDamaged(in); ++i)
		{
			SymbolParam loaded;
			loaded.typeName = ReadSizedStr(in);
			loaded.pointer = ReadValue<ehs::UInt_8>(in) != 0;
			loaded.reference = ReadValue<ehs::UInt_8>(in) != 0;
			sym.AddReturn((SymbolParam &&)loaded);
		}
	}

	if (version >= 2)
		sym.SetExternal(ReadValue<ehs::UInt_8>(in) != 0);
	else if (sym.GetParentName().Contains(".dll") || sym.GetParentName().Contains(".DLL"))
		sym.SetExternal(true);

	if (version >= 5)
		sym.SetFlags(ReadValue<ehs::UInt_8>(in));
	if (version >= 7)
	{
		sym.SetReturnKind((ReturnKind)ReadValue<ehs::UInt_8>(in));
		sym.SetSlot(ReadValue<ehs::UInt_32>(in));
	}

	return sym;
}

Relocation::Relocation()
	: offset(0), type(RelocType::NONE)
{
}

Relocation::Relocation(ehs::UInt_64 offset, ehs::Str_8 symbolName, RelocType type)
	: offset(offset), symbolName((ehs::Str_8 &&)symbolName), type(type)
{
}

ArctyxLib::ArctyxLib()
{
}

ehs::Vector<ehs::Byte> &ArctyxLib::GetText()
{
	return text;
}

const ehs::Vector<ehs::Byte> &ArctyxLib::GetText() const
{
	return text;
}

ehs::Vector<ehs::Byte> &ArctyxLib::GetData()
{
	return data;
}

const ehs::Vector<ehs::Byte> &ArctyxLib::GetData() const
{
	return data;
}

ehs::Array<Symbol> &ArctyxLib::GetSymbols()
{
	return symbols;
}

const ehs::Array<Symbol> &ArctyxLib::GetSymbols() const
{
	return symbols;
}

ehs::Array<Relocation> &ArctyxLib::GetRelocs()
{
	return relocs;
}

const ehs::Array<Relocation> &ArctyxLib::GetRelocs() const
{
	return relocs;
}

void ArctyxLib::SetText(ehs::Vector<ehs::Byte> bytes)
{
	text = (ehs::Vector<ehs::Byte> &&)bytes;
}

void ArctyxLib::SetData(ehs::Vector<ehs::Byte> bytes)
{
	data = (ehs::Vector<ehs::Byte> &&)bytes;
}

void ArctyxLib::AddSymbol(Symbol symbol)
{
	symbols.Push((Symbol &&)symbol);
}

void ArctyxLib::AddReloc(Relocation reloc)
{
	relocs.Push((Relocation &&)reloc);
}

void ArctyxLib::SetTemplates(ehs::Str_8 source)
{
	templates = (ehs::Str_8 &&)source;
}

const ehs::Str_8 &ArctyxLib::GetTemplates() const
{
	return templates;
}

ehs::Serializer<ehs::UInt_64> ArctyxLib::Serialize() const
{
	ehs::Serializer<ehs::UInt_64> out(ehs::Endianness::LE);

	out.Write<ehs::UInt_32>(0x4C435241); // "ARCL" LE
	out.Write<ehs::UInt_32>(8);
	out.Write<ehs::UInt_64>(symbols.Size());
	out.Write<ehs::UInt_64>(relocs.Size());

	if (text.Size())
		out.WriteArray(&text[0], text.Size());
	else
		out.Write<ehs::UInt_64>(0);

	if (data.Size())
		out.WriteArray(&data[0], data.Size());
	else
		out.Write<ehs::UInt_64>(0);

	for (ehs::UInt_64 i = 0; i < symbols.Size(); ++i)
		WriteSymbol(out, symbols[i]);

	for (ehs::UInt_64 i = 0; i < relocs.Size(); ++i)
	{
		out.Write(relocs[i].offset);
		WriteSizedStr(out, relocs[i].symbolName);
		out.Write<ehs::UInt_8>((ehs::UInt_8)relocs[i].type);
	}

	WriteSizedStr(out, templates);

	return out;
}

static bool ReportDamaged()
{
	ehs::Console::Write_8("ArctyxLib: the library is damaged. Build it again.");
	return false;
}

bool ArctyxLib::Deserialize(ehs::Serializer<ehs::UInt_64> &in)
{
	text.Clear();
	data.Clear();
	symbols.Clear();
	relocs.Clear();
	templates = {};

	ehs::UInt_32 magic = ReadValue<ehs::UInt_32>(in);
	if (magic != 0x4C435241)
	{
		ehs::Console::Write_8("ArctyxLib: bad magic.");
		return false;
	}

	ehs::UInt_32 version = ReadValue<ehs::UInt_32>(in);
	if (version < 1 || version > 8)
	{
		ehs::Console::Write_8("ArctyxLib: unsupported version.");
		return false;
	}

	ehs::UInt_64 symbolCount = ReadValue<ehs::UInt_64>(in);
	ehs::UInt_64 relocCount = ReadValue<ehs::UInt_64>(in);

	ehs::UInt_64 textSize = ReadValue<ehs::UInt_64>(in);
	if (!HasBytes(in, textSize))
		return ReportDamaged();
	text.Resize(textSize);
	for (ehs::UInt_64 i = 0; i < textSize; ++i)
		text[i] = ReadValue<ehs::Byte>(in);

	ehs::UInt_64 dataSize = ReadValue<ehs::UInt_64>(in);
	if (!HasBytes(in, dataSize))
		return ReportDamaged();
	data.Resize(dataSize);
	for (ehs::UInt_64 i = 0; i < dataSize; ++i)
		data[i] = ReadValue<ehs::Byte>(in);

	for (ehs::UInt_64 i = 0; i < symbolCount && !IsDamaged(in); ++i)
		symbols.Push(ReadSymbol(in, version));

	for (ehs::UInt_64 i = 0; i < relocCount && !IsDamaged(in); ++i)
	{
		ehs::UInt_64 offset = ReadValue<ehs::UInt_64>(in);
		ehs::Str_8 name = ReadSizedStr(in);
		RelocType type = (RelocType)ReadValue<ehs::UInt_8>(in);
		relocs.Push({offset, (ehs::Str_8 &&)name, type});
	}

	if (version >= 4)
		templates = ReadSizedStr(in);

	return !IsDamaged(in) || ReportDamaged();
}

bool ArctyxLib::WriteFile(const ehs::Str_8 &path) const
{
	ehs::File file(path, ehs::Mode::WRITE, ehs::Disposition::CREATE_PERSISTENT);
	if (!file.IsValid())
	{
		ehs::Console::Write_8("ArctyxLib: could not write \"" + path + "\".");
		return false;
	}
	file.WriteSerializer_64(Serialize());
	file.Release();
	return true;
}

bool ArctyxLib::ReadFile(const ehs::Str_8 &path)
{
	ehs::File file(path, ehs::Mode::READ, ehs::Disposition::OPEN);
	if (!file.Size())
	{
		file.Release();
		ehs::Console::Write_8("ArctyxLib: could not open \"" + path + "\".");
		return false;
	}

	ehs::Serializer<ehs::UInt_64> bytes = file.ReadSerializer_64(ehs::Endianness::LE, file.Size());
	file.Release();
	bytes.SetOffset(0);
	return Deserialize(bytes);
}
