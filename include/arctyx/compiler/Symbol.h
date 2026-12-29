#pragma once

#include "arctyx/compiler/Token.h"

#include <ehs/Array.h>
#include <ehs/Str.h>
#include <ehs/Types.h>
#include <ehs/Vector.h>

enum class SymbolType : ehs::UInt_8
{
	UNKNOWN = 0,
	VARIABLE = 1,
	FUNCTION = 2,
	CLASS = 3,
	MEMBER = 4,
	METHOD = 5,
	CONSTRUCTOR = 6,
	STRUCTURE = 7,
	DESTRUCTOR = 8
};

struct EHS_LIB_IO SymbolParam
{
	ehs::Str_8 typeName;
	ehs::Str_8 name;
	bool pointer;
	bool move;
	bool pointeeConst;
	bool reference;
	bool hasDefault;
	ehs::Vector<Token> defaultArg;

	SymbolParam();

	SymbolParam(ehs::Str_8 typeName, ehs::Str_8 name, bool pointer);

	SymbolParam(ehs::Str_8 typeName, ehs::Str_8 name, bool pointer, bool move);
};

/// What a function returns, or whether a field or global is a pointer. Libraries store it, because the type name
/// of a symbol does not say.
enum class ReturnKind : ehs::UInt_8
{
	UNKNOWN = 0,
	VALUE = 1,
	POINTER = 2,
	REFERENCE = 3
};

class EHS_LIB_IO Symbol
{
private:
	SymbolType type;
	ehs::UInt_64 id;
	ehs::Str_8 name;
	ehs::UInt_64 line;
	ehs::UInt_64 address;
	ehs::UInt_64 size;
	ehs::Str_8 valueType;
	ehs::Str_8 parentName;
	ehs::Array<SymbolParam> params;
	ehs::Array<SymbolParam> returns;
	bool external;
	ehs::UInt_8 flags;
	ReturnKind returnKind;
	ehs::UInt_32 slot;

public:
	Symbol();

	Symbol(const SymbolType &type, ehs::Str_8 name, const ehs::UInt_64 &line);

	Symbol(Symbol &&other) noexcept;

	Symbol(const Symbol &other);

	Symbol &operator=(Symbol &&other) noexcept;

	Symbol &operator=(const Symbol &other);

	SymbolType GetType() const;

	const ehs::Str_8 &GetName() const;

	ehs::UInt_64 GetId() const;

	ehs::UInt_64 GetLine() const;

	void SetAddress(const ehs::UInt_64 &newAddress);

	ehs::UInt_64 GetAddress() const;

	void SetSize(const ehs::UInt_64 &newSize);

	ehs::UInt_64 GetSize() const;

	void SetValueType(ehs::Str_8 typeName);

	const ehs::Str_8 &GetValueType() const;

	void SetParentName(ehs::Str_8 name);

	const ehs::Str_8 &GetParentName() const;

	void AddParam(SymbolParam param);

	const ehs::Array<SymbolParam> &GetParams() const;

	void AddReturn(SymbolParam ret);

	const ehs::Array<SymbolParam> &GetReturns() const;

	void SetExternal(bool value);

	bool IsExternal() const;

	void SetFlags(ehs::UInt_8 value);

	ehs::UInt_8 GetFlags() const;

	void SetReturnKind(ReturnKind kind);

	ReturnKind GetReturnKind() const;

	/// The vtable slot of a Virt method, or 0. Images that share a class have to agree on it.
	void SetSlot(ehs::UInt_32 newSlot);

	ehs::UInt_32 GetSlot() const;

	void SetPrivate(bool value);

	bool IsPrivate() const;

	void SetProtected(bool value);

	bool IsProtected() const;

	void SetStatic(bool value);

	bool IsStatic() const;

	void SetConst(bool value);

	bool IsConst() const;

	void SetVirt(bool value);

	bool IsVirt() const;

	void SetPure(bool value);

	bool IsPure() const;

	void SetPointeeConst(bool value);

	bool IsPointeeConst() const;

	/// A member declared as Type name[N]. GetSize() covers every element.
	void SetArray(bool value);

	bool IsArray() const;

	/// Priv symbols and Static symbols outside a class are not exported from a shared library.
	bool IsHiddenFromShared() const;
};

enum SymbolFlag : ehs::UInt_8
{
	SYMBOL_PRIVATE = 1,
	SYMBOL_PROTECTED = 2,
	SYMBOL_STATIC = 4,
	SYMBOL_CONST = 8,
	SYMBOL_VIRT = 16,
	SYMBOL_PURE = 32,
	SYMBOL_POINTEE_CONST = 64,
	SYMBOL_ARRAY = 128
};
