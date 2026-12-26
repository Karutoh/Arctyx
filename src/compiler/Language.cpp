#include "arctyx/compiler/Language.h"

#include "arctyx/compiler/Compiler.h"

ehs::Array<const Language *> Language::languages;

Language::Language()
	: id(0), compileIntoTokensCb(nullptr), compileIntoMachineCodeCb(nullptr)
{
}

Language::Language(ehs::Str_8 name, const ehs::Version& version)
	: id(name.Hash_64()), name((ehs::Str_8 &&)name), version(version), compileIntoTokensCb(nullptr),
	compileIntoMachineCodeCb(nullptr)
{
}

Language::Language(Language&& lang) noexcept
	: id(lang.id), name((ehs::Str_8 &&)lang.name), version(lang.version), eols((ehs::Array<ehs::Char_8> &&)lang.eols),
	primitives((ehs::Array<Primitive> &&)lang.primitives), keywords((ehs::Array<ehs::Str_8> &&)lang.keywords),
	operators((ehs::Array<Operator> &&)lang.operators), interpretations((ehs::Array<Interpretation> &&)lang.interpretations),
	compileIntoTokensCb(lang.compileIntoTokensCb), compileIntoMachineCodeCb(lang.compileIntoMachineCodeCb)
{
	lang.id = 0;
	lang.version = {};
	lang.compileIntoTokensCb = nullptr;
	lang.compileIntoMachineCodeCb = nullptr;
}

Language::Language(const Language& lang)
	: id(lang.id), name(lang.name), version(lang.version), eols(lang.eols), primitives(lang.primitives),
	keywords(lang.keywords), operators(lang.operators), interpretations(lang.interpretations),
	compileIntoTokensCb(lang.compileIntoTokensCb), compileIntoMachineCodeCb(lang.compileIntoMachineCodeCb)
{
}

Language& Language::operator=(Language&& lang) noexcept
{
	if (this == &lang)
		return *this;

	id = lang.id;
	name = (ehs::Str_8 &&)lang.name;
	version = lang.version;
	eols = (ehs::Array<ehs::Char_8> &&)lang.eols;
	primitives = (ehs::Array<Primitive> &&)lang.primitives;
	keywords = (ehs::Array<ehs::Str_8> &&)lang.keywords;
	operators = (ehs::Array<Operator> &&)lang.operators;
	interpretations = (ehs::Array<Interpretation> &&)lang.interpretations;
	compileIntoTokensCb = lang.compileIntoTokensCb;
	compileIntoMachineCodeCb = lang.compileIntoMachineCodeCb;

	lang.id = 0;
	lang.version = {};
	lang.compileIntoTokensCb = nullptr;
	lang.compileIntoMachineCodeCb = nullptr;

	return *this;
}

Language& Language::operator=(const Language& lang)
{
	if (this == &lang)
		return *this;

	id = lang.id;
	name = lang.name;
	version = lang.version;
	eols = lang.eols;
	primitives = lang.primitives;
	keywords = lang.keywords;
	operators = lang.operators;
	interpretations = lang.interpretations;
	compileIntoTokensCb = lang.compileIntoTokensCb;
	compileIntoMachineCodeCb = lang.compileIntoMachineCodeCb;

	return *this;
}

ehs::UInt_64 Language::GetId() const
{
	return id;
}

ehs::Str_8 Language::GetName() const
{
	return name;
}

ehs::Version Language::GetVersion() const
{
	return version;
}

ehs::Array<ehs::Char_8> Language::GetEOLs() const
{
	return eols;
}

bool Language::HasEOL(const ehs::Char_8 &eol) const
{
	for (ehs::UInt_64 i = 0; i < eols.Size(); ++i)
		if (eols[i] == eol)
			return true;

	return false;
}

bool Language::AddEOL(const ehs::Char_8 &eol)
{
	if (HasEOL(eol))
		return false;

	eols.Push(eol);

	return true;
}

ehs::Array<Primitive> Language::GetPrimitives() const
{
	return primitives;
}

bool Language::HasPrimitive(const ehs::UInt_64 &id) const
{
	for (ehs::Size i = 0; i < primitives.Size(); ++i)
		if (primitives[i].GetId() == id)
			return true;

	return false;
}

bool Language::HasPrimitive(const ehs::Str_8 &name) const
{
	return GetPrimitive(name) != nullptr;
}

const Primitive *Language::GetPrimitive(const ehs::UInt_64 &id) const
{
	for (ehs::Size i = 0; i < primitives.Size(); ++i)
		if (primitives[i].GetId() == id)
			return &primitives[i];

	return nullptr;
}

const Primitive* Language::GetPrimitive(const ehs::Str_8 &name) const
{
	for (ehs::Size i = 0; i < primitives.Size(); ++i)
		if (primitives[i].GetName() == name)
			return &primitives[i];

	return nullptr;
}

bool Language::AddPrimitive(Primitive primitive)
{
	if (HasPrimitive(primitive.GetId()))
		return false;

	primitives.Push((Primitive &&)primitive);

	return true;
}

ehs::Array<ehs::Str_8> Language::GetKeywords() const
{
	return keywords;
}

bool Language::HasKeyword(const ehs::Str_8& keyword) const
{
	for (ehs::UInt_64 i = 0; i < keywords.Size(); ++i)
		if (keywords[i] == keyword)
			return true;

	return false;
}

bool Language::AddKeyword(const ehs::Str_8& keyword)
{
	if (HasKeyword(keyword))
		return false;

	keywords.Push(keyword);

	return true;
}

ehs::Array<Operator> Language::GetOperators() const
{
	return operators;
}

bool Language::HasOperator(const ehs::Str_8 &delimeter) const
{
	for (ehs::UInt_64 i = 0; i < operators.Size(); ++i)
		if (operators[i].GetDelimeter() == delimeter)
			return true;

	return false;
}

const Operator* Language::GetOperator(const ehs::Str_8 &delimeter) const
{
	for (ehs::UInt_64 i = 0; i < operators.Size(); ++i)
		if (operators[i].GetDelimeter() == delimeter)
			return &operators[i];

	return nullptr;
}

bool Language::AddOperator(Operator primitive)
{
	if (HasOperator(primitive.GetDelimeter()))
		return false;

	operators.Push((Operator &&)primitive);

	return true;
}

ehs::Array<Interpretation> Language::GetInterpretations() const
{
	return interpretations;
}

bool Language::HasInterpretation(const TokenT &type, const ehs::Str_8& name) const
{
	for (ehs::Size i = 0; i < interpretations.Size(); ++i)
		if (interpretations[i].GetType() == type && interpretations[i].GetValue() == name)
			return true;

	return false;
}

const Interpretation *Language::GetInterpretation(const TokenT &type, const ehs::Str_8& name) const
{
	for (ehs::Size i = 0; i < interpretations.Size(); ++i)
		if (interpretations[i].GetType() == type && interpretations[i].GetValue() == name)
			return &interpretations[i];

	return nullptr;
}

bool Language::AddInterpretation(Interpretation interpretation)
{
	if (HasInterpretation(interpretation.GetType(), interpretation.GetValue()))
		return false;

	interpretations.Push((Interpretation &&)interpretation);

	return true;
}

void Language::SetCompileIntoTokensCb(const CompileIntoTokensCb cb)
{
	compileIntoTokensCb = cb;
}

ehs::Vector<Token> Language::CompileIntoTokens(Compiler *compiler, const ehs::Str_8& code) const
{
	if (compileIntoTokensCb)
	{
		EHS_LOG_SUCCESS();

		return compileIntoTokensCb(compiler, this, code);
	}

	EHS_LOG(ehs::LogType::ERR, 0, "The " + name + " language is incomplete and does not implement a " + name + " to token compiler.");

	return {};
}

void Language::SetCompileIntoMachineCodeCb(const CompileIntoMachineCodeCb cb)
{
	compileIntoMachineCodeCb = cb;
}

ehs::Vector<ehs::Byte> Language::CompileIntoMachineCode(Compiler *compiler, const ehs::Vector<Token>& tokens) const
{
	if (compileIntoMachineCodeCb)
	{
		EHS_LOG_SUCCESS();

		return compileIntoMachineCodeCb(compiler, this, compiler->GetArchitecture(), tokens);
	}

	EHS_LOG(ehs::LogType::ERR, 0, "The " + name + " language is incomplete and does not implement a token to machine code compiler.");

	return {};
}

bool Language::Has(const ehs::UInt_64& id)
{
	for (ehs::UInt_64 i = 0; i < languages.Size(); ++i)
		if (languages[i]->GetId() == id)
			return true;

	return false;
}

bool Language::Has(const ehs::Str_8& name)
{
	return Has(name.Hash_64());
}

const Language* Language::Get(const ehs::UInt_64& id)
{
	for (ehs::UInt_64 i = 0; i < languages.Size(); ++i)
		if (languages[i]->GetId() == id)
			return languages[i];

	return nullptr;
}

const Language* Language::Get(const ehs::Str_8& name)
{
	return Get(name.Hash_64());
}

bool Language::Add(Language lang)
{
	if (Has(lang.GetId()))
		return false;

	languages.Push(new Language((Language &&)lang));

	return true;
}