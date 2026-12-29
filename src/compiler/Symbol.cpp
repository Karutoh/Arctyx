#include "arctyx/compiler/Symbol.h"

SymbolParam::SymbolParam()
	: pointer(false), move(false), pointeeConst(false), reference(false), hasDefault(false)
{
}

SymbolParam::SymbolParam(ehs::Str_8 typeName, ehs::Str_8 name, bool pointer)
	: typeName((ehs::Str_8 &&)typeName), name((ehs::Str_8 &&)name), pointer(pointer), move(false),
	pointeeConst(false), reference(false), hasDefault(false)
{
}

SymbolParam::SymbolParam(ehs::Str_8 typeName, ehs::Str_8 name, bool pointer, bool move)
	: typeName((ehs::Str_8 &&)typeName), name((ehs::Str_8 &&)name), pointer(pointer), move(move),
	pointeeConst(false), reference(false), hasDefault(false)
{
}

Symbol::Symbol()
	: type(SymbolType::UNKNOWN), id(0), line(0), address(0), size(0), external(false), flags(0), returnKind(ReturnKind::UNKNOWN), slot(0)
{
}

Symbol::Symbol(const SymbolType &type, ehs::Str_8 name, const ehs::UInt_64 &line)
	: type(type), id(name.Hash_64()), name((ehs::Str_8 &&)name), line(line), address(0), size(0), external(false),
	flags(0), returnKind(ReturnKind::UNKNOWN), slot(0)
{
}

Symbol::Symbol(Symbol &&other) noexcept
	: type(other.type), id(other.id), name((ehs::Str_8 &&)other.name), line(other.line), address(other.address),
	size(other.size), valueType((ehs::Str_8 &&)other.valueType), parentName((ehs::Str_8 &&)other.parentName),
	params((ehs::Array<SymbolParam> &&)other.params), returns((ehs::Array<SymbolParam> &&)other.returns),
	external(other.external), flags(other.flags), returnKind(other.returnKind), slot(other.slot)
{
	other.type = SymbolType::UNKNOWN;
	other.id = 0;
	other.line = 0;
	other.address = 0;
	other.size = 0;
	other.external = false;
	other.flags = 0;
	other.returnKind = ReturnKind::UNKNOWN;
	other.slot = 0;
}

Symbol::Symbol(const Symbol &other)
	: type(other.type), id(other.id), name(other.name), line(other.line), address(other.address), size(other.size),
	valueType(other.valueType), parentName(other.parentName), params(other.params), returns(other.returns),
	external(other.external), flags(other.flags), returnKind(other.returnKind), slot(other.slot)
{
}

Symbol &Symbol::operator=(Symbol &&other) noexcept
{
	if (this == &other)
		return *this;

	type = other.type;
	name = (ehs::Str_8 &&)other.name;
	id = other.id;
	line = other.line;
	address = other.address;
	size = other.size;
	valueType = (ehs::Str_8 &&)other.valueType;
	parentName = (ehs::Str_8 &&)other.parentName;
	params = (ehs::Array<SymbolParam> &&)other.params;
	returns = (ehs::Array<SymbolParam> &&)other.returns;
	external = other.external;
	flags = other.flags;
	returnKind = other.returnKind;
	slot = other.slot;

	other.type = SymbolType::UNKNOWN;
	other.id = 0;
	other.line = 0;
	other.address = 0;
	other.size = 0;
	other.external = false;
	other.flags = 0;
	other.returnKind = ReturnKind::UNKNOWN;
	other.slot = 0;

	return *this;
}

Symbol &Symbol::operator=(const Symbol &other)
{
	if (this == &other)
		return *this;

	type = other.type;
	name = other.name;
	id = other.id;
	line = other.line;
	address = other.address;
	size = other.size;
	valueType = other.valueType;
	parentName = other.parentName;
	params = other.params;
	returns = other.returns;
	external = other.external;
	flags = other.flags;
	returnKind = other.returnKind;
	slot = other.slot;

	return *this;
}

SymbolType Symbol::GetType() const
{
	return type;
}

const ehs::Str_8 &Symbol::GetName() const
{
	return name;
}

ehs::UInt_64 Symbol::GetId() const
{
	return id;
}

ehs::UInt_64 Symbol::GetLine() const
{
	return line;
}

void Symbol::SetAddress(const ehs::UInt_64 &newAddress)
{
	address = newAddress;
}

ehs::UInt_64 Symbol::GetAddress() const
{
	return address;
}

void Symbol::SetSize(const ehs::UInt_64 &newSize)
{
	size = newSize;
}

ehs::UInt_64 Symbol::GetSize() const
{
	return size;
}

void Symbol::SetValueType(ehs::Str_8 typeName)
{
	valueType = (ehs::Str_8 &&)typeName;
}

const ehs::Str_8 &Symbol::GetValueType() const
{
	return valueType;
}

void Symbol::SetParentName(ehs::Str_8 name)
{
	parentName = (ehs::Str_8 &&)name;
}

const ehs::Str_8 &Symbol::GetParentName() const
{
	return parentName;
}

void Symbol::AddParam(SymbolParam param)
{
	params.Push((SymbolParam &&)param);
}

const ehs::Array<SymbolParam> &Symbol::GetParams() const
{
	return params;
}

void Symbol::AddReturn(SymbolParam ret)
{
	returns.Push((SymbolParam &&)ret);
}

const ehs::Array<SymbolParam> &Symbol::GetReturns() const
{
	return returns;
}

void Symbol::SetExternal(bool value)
{
	external = value;
}

bool Symbol::IsExternal() const
{
	return external;
}

void Symbol::SetFlags(ehs::UInt_8 value)
{
	flags = value;
}

ehs::UInt_8 Symbol::GetFlags() const
{
	return flags;
}

void Symbol::SetReturnKind(const ReturnKind kind)
{
	returnKind = kind;
}

ReturnKind Symbol::GetReturnKind() const
{
	return returnKind;
}

void Symbol::SetSlot(const ehs::UInt_32 newSlot)
{
	slot = newSlot;
}

ehs::UInt_32 Symbol::GetSlot() const
{
	return slot;
}

void Symbol::SetPrivate(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_PRIVATE);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_PRIVATE);
}

bool Symbol::IsPrivate() const
{
	return (flags & SYMBOL_PRIVATE) != 0;
}

void Symbol::SetProtected(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_PROTECTED);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_PROTECTED);
}

bool Symbol::IsProtected() const
{
	return (flags & SYMBOL_PROTECTED) != 0;
}

void Symbol::SetStatic(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_STATIC);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_STATIC);
}

bool Symbol::IsStatic() const
{
	return (flags & SYMBOL_STATIC) != 0;
}

void Symbol::SetConst(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_CONST);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_CONST);
}

bool Symbol::IsConst() const
{
	return (flags & SYMBOL_CONST) != 0;
}

void Symbol::SetVirt(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_VIRT);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_VIRT);
}

bool Symbol::IsVirt() const
{
	return (flags & SYMBOL_VIRT) != 0;
}

void Symbol::SetPure(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_PURE);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_PURE);
}

bool Symbol::IsPure() const
{
	return (flags & SYMBOL_PURE) != 0;
}

void Symbol::SetPointeeConst(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_POINTEE_CONST);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_POINTEE_CONST);
}

bool Symbol::IsPointeeConst() const
{
	return (flags & SYMBOL_POINTEE_CONST) != 0;
}

void Symbol::SetArray(bool value)
{
	if (value)
		flags = (ehs::UInt_8)(flags | SYMBOL_ARRAY);
	else
		flags = (ehs::UInt_8)(flags & ~SYMBOL_ARRAY);
}

bool Symbol::IsArray() const
{
	return (flags & SYMBOL_ARRAY) != 0;
}

bool Symbol::IsHiddenFromShared() const
{
	if (IsPrivate())
		return true;
	if (name.Size() >= 8 && ehs::Str_8(&name[0], 8) == "$static.")
		return true;
	if (!IsStatic())
		return false;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
		if (name[i] == '.')
			return false;
	return true;
}
