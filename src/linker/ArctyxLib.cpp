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

static ehs::Str_8 ReadSizedStr(ehs::Serializer<ehs::UInt_64> &in)
{
	ehs::UInt_64 len = in.Read<ehs::UInt_64>();
	if (!len)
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
	}
	out.Write<ehs::UInt_8>(sym.IsExternal() ? 1 : 0);
	out.Write<ehs::UInt_8>(sym.GetFlags());
}

static Symbol ReadSymbol(ehs::Serializer<ehs::UInt_64> &in, ehs::UInt_32 version)
{
	SymbolType type = (SymbolType)in.Read<ehs::UInt_8>();
	ehs::Str_8 name = ReadSizedStr(in);
	ehs::UInt_64 line = in.Read<ehs::UInt_64>();
	Symbol sym(type, (ehs::Str_8 &&)name, line);
	sym.SetAddress(in.Read<ehs::UInt_64>());
	sym.SetSize(in.Read<ehs::UInt_64>());
	sym.SetValueType(ReadSizedStr(in));
	sym.SetParentName(ReadSizedStr(in));

	ehs::UInt_64 paramCount = in.Read<ehs::UInt_64>();
	for (ehs::UInt_64 i = 0; i < paramCount; ++i)
	{
		ehs::Str_8 typeName = ReadSizedStr(in);
		ehs::Str_8 paramName = ReadSizedStr(in);
		bool pointer = in.Read<ehs::UInt_8>() != 0;
		bool move = false;
		if (version >= 3)
			move = in.Read<ehs::UInt_8>() != 0;
		SymbolParam loaded{(ehs::Str_8 &&)typeName, (ehs::Str_8 &&)paramName, pointer, move};
		if (version >= 6)
		{
			loaded.pointeeConst = in.Read<ehs::UInt_8>() != 0;
			loaded.reference = in.Read<ehs::UInt_8>() != 0;
		}
		sym.AddParam((SymbolParam &&)loaded);
	}

	if (version >= 2)
		sym.SetExternal(in.Read<ehs::UInt_8>() != 0);
	else if (sym.GetParentName().Contains(".dll") || sym.GetParentName().Contains(".DLL"))
		sym.SetExternal(true);

	if (version >= 5)
		sym.SetFlags(in.Read<ehs::UInt_8>());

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
	out.Write<ehs::UInt_32>(6);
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

bool ArctyxLib::Deserialize(ehs::Serializer<ehs::UInt_64> &in)
{
	text.Clear();
	data.Clear();
	symbols.Clear();
	relocs.Clear();
	templates = {};

	ehs::UInt_32 magic = in.Read<ehs::UInt_32>();
	if (magic != 0x4C435241)
	{
		ehs::Console::Write_8("ArctyxLib: bad magic.");
		return false;
	}

	ehs::UInt_32 version = in.Read<ehs::UInt_32>();
	if (version != 1 && version != 2 && version != 3 && version != 4 && version != 5 && version != 6)
	{
		ehs::Console::Write_8("ArctyxLib: unsupported version.");
		return false;
	}

	ehs::UInt_64 symbolCount = in.Read<ehs::UInt_64>();
	ehs::UInt_64 relocCount = in.Read<ehs::UInt_64>();

	ehs::UInt_64 textSize = in.Read<ehs::UInt_64>();
	text.Resize(textSize);
	for (ehs::UInt_64 i = 0; i < textSize; ++i)
		text[i] = in.Read<ehs::Byte>();

	ehs::UInt_64 dataSize = in.Read<ehs::UInt_64>();
	data.Resize(dataSize);
	for (ehs::UInt_64 i = 0; i < dataSize; ++i)
		data[i] = in.Read<ehs::Byte>();

	for (ehs::UInt_64 i = 0; i < symbolCount; ++i)
		symbols.Push(ReadSymbol(in, version));

	for (ehs::UInt_64 i = 0; i < relocCount; ++i)
	{
		ehs::UInt_64 offset = in.Read<ehs::UInt_64>();
		ehs::Str_8 name = ReadSizedStr(in);
		RelocType type = (RelocType)in.Read<ehs::UInt_8>();
		relocs.Push({offset, (ehs::Str_8 &&)name, type});
	}

	if (version >= 4)
		templates = ReadSizedStr(in);

	return true;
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
