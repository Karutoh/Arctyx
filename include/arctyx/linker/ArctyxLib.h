#pragma once

#include <ehs/Array.h>
#include <ehs/Serializer.h>
#include <ehs/Str.h>
#include <ehs/Types.h>
#include <ehs/Vector.h>

#include "arctyx/compiler/Symbol.h"

enum class RelocType : ehs::UInt_8
{
	NONE = 0,
	CALL_REL32 = 1,
	/// Absolute 64-bit address of a function (FnAddr) or .data VARIABLE (linker picks VA by symbol type).
	ABS64 = 2
};

struct EHS_LIB_IO Relocation
{
	ehs::UInt_64 offset;
	ehs::Str_8 symbolName;
	RelocType type;

	Relocation();

	Relocation(ehs::UInt_64 offset, ehs::Str_8 symbolName, RelocType type);
};

/// Arctyx library / object binary (.arclib): code, data, signatures, relocations.
class EHS_LIB_IO ArctyxLib
{
private:
	ehs::Vector<ehs::Byte> text;
	ehs::Vector<ehs::Byte> data;
	ehs::Array<Symbol> symbols;
	ehs::Array<Relocation> relocs;
	ehs::Str_8 templates;

public:
	ArctyxLib();

	ehs::Vector<ehs::Byte> &GetText();

	const ehs::Vector<ehs::Byte> &GetText() const;

	ehs::Vector<ehs::Byte> &GetData();

	const ehs::Vector<ehs::Byte> &GetData() const;

	ehs::Array<Symbol> &GetSymbols();

	const ehs::Array<Symbol> &GetSymbols() const;

	ehs::Array<Relocation> &GetRelocs();

	const ehs::Array<Relocation> &GetRelocs() const;

	void SetText(ehs::Vector<ehs::Byte> bytes);

	void SetData(ehs::Vector<ehs::Byte> bytes);

	void AddSymbol(Symbol symbol);

	void AddReloc(Relocation reloc);

	void SetTemplates(ehs::Str_8 source);

	const ehs::Str_8 &GetTemplates() const;

	bool WriteFile(const ehs::Str_8 &path) const;

	bool ReadFile(const ehs::Str_8 &path);

	ehs::Serializer<ehs::UInt_64> Serialize() const;

	bool Deserialize(ehs::Serializer<ehs::UInt_64> &in);
};
