#include "arctyx/compiler/Compiler.h"

#include <ehs/io/Console.h>

Compiler::Compiler()
	: architecture(nullptr), language(nullptr), entryPointId(0), targetOs(Target::Host()),
	mode(CompileMode::Executable), debugEnabled(false), libraryTextSize(0), libraryDataSize(0)
{
}

Compiler::Compiler(const ehs::Str_8 &arch, const ehs::Str_8 &lang, ehs::Str_8 entryPoint)
	: targetOs(Target::Host()), mode(CompileMode::Executable), debugEnabled(false), libraryTextSize(0),
	libraryDataSize(0)
{
	architecture = Architecture::Get(arch);
	if (!architecture)
	{
		EHS_LOG(ehs::LogType::ERR, 0, "The Architecture, \"" + arch + "\" is not supported.");
		return;
	}

	language = Language::Get(lang);
	if (!language)
	{
		EHS_LOG(ehs::LogType::ERR, 0, "The Language, \"" + lang + "\" is not supported.");
		return;
	}

	entryPointId = entryPoint.Hash_64();
	entryPointName = (ehs::Str_8 &&)entryPoint;

	EHS_LOG_SUCCESS();
}

Compiler::Compiler(Compiler &&other) noexcept
	: architecture(other.architecture), language(other.language), entryPointId(other.entryPointId),
	entryPointName((ehs::Str_8 &&)other.entryPointName), sourcePath((ehs::Str_8 &&)other.sourcePath),
	heapPath((ehs::Str_8 &&)other.heapPath), targetOs(other.targetOs), mode(other.mode),
	debugEnabled(other.debugEnabled), debugInfo((DebugInfo &&)other.debugInfo),
	globalSymbols((ehs::Array<Symbol> &&)other.globalSymbols),
	sections((ehs::Array<Section> &&)other.sections), includedIds((ehs::Array<ehs::UInt_64> &&)other.includedIds),
	libraries((ehs::Array<ArctyxLib> &&)other.libraries), relocs((ehs::Array<Relocation> &&)other.relocs),
	libraryTextSize(other.libraryTextSize), libraryDataSize(other.libraryDataSize)
{
	other.architecture = nullptr;
	other.language = nullptr;
	other.entryPointId = 0;
	other.debugEnabled = false;
	other.libraryTextSize = 0;
	other.libraryDataSize = 0;
}

Compiler::Compiler(const Compiler &other)
	: architecture(other.architecture), language(other.language), entryPointId(other.entryPointId),
	entryPointName(other.entryPointName), sourcePath(other.sourcePath), heapPath(other.heapPath),
	targetOs(other.targetOs), mode(other.mode), debugEnabled(other.debugEnabled), debugInfo(other.debugInfo),
	globalSymbols(other.globalSymbols), sections(other.sections), includedIds(other.includedIds),
	libraries(other.libraries), relocs(other.relocs), libraryTextSize(other.libraryTextSize),
	libraryDataSize(other.libraryDataSize)
{
}

Compiler &Compiler::operator=(Compiler &&other) noexcept
{
	if (this == &other)
		return *this;

	architecture = other.architecture;
	language = other.language;
	entryPointId = other.entryPointId;
	entryPointName = (ehs::Str_8 &&)other.entryPointName;
	sourcePath = (ehs::Str_8 &&)other.sourcePath;
	heapPath = (ehs::Str_8 &&)other.heapPath;
	targetOs = other.targetOs;
	mode = other.mode;
	debugEnabled = other.debugEnabled;
	debugInfo = (DebugInfo &&)other.debugInfo;
	globalSymbols = (ehs::Array<Symbol> &&)other.globalSymbols;
	sections = (ehs::Array<Section> &&)other.sections;
	includedIds = (ehs::Array<ehs::UInt_64> &&)other.includedIds;
	libraries = (ehs::Array<ArctyxLib> &&)other.libraries;
	relocs = (ehs::Array<Relocation> &&)other.relocs;
	libraryTextSize = other.libraryTextSize;
	libraryDataSize = other.libraryDataSize;

	other.architecture = nullptr;
	other.language = nullptr;
	other.entryPointId = 0;
	other.debugEnabled = false;
	other.libraryTextSize = 0;
	other.libraryDataSize = 0;

	return *this;
}

Compiler &Compiler::operator=(const Compiler &other)
{
	if (this == &other)
		return *this;

	architecture = other.architecture;
	language = other.language;
	entryPointId = other.entryPointId;
	entryPointName = other.entryPointName;
	sourcePath = other.sourcePath;
	heapPath = other.heapPath;
	targetOs = other.targetOs;
	mode = other.mode;
	debugEnabled = other.debugEnabled;
	debugInfo = other.debugInfo;
	globalSymbols = other.globalSymbols;
	sections = other.sections;
	includedIds = other.includedIds;
	libraries = other.libraries;
	relocs = other.relocs;
	libraryTextSize = other.libraryTextSize;
	libraryDataSize = other.libraryDataSize;

	return *this;
}

const Architecture *Compiler::GetArchitecture() const
{
	return architecture;
}

const Language *Compiler::GetLanguage() const
{
	return language;
}

ehs::Str_8 Compiler::GetEntryPointName() const
{
	return entryPointName;
}

const ehs::Array<Section> *Compiler::GetSections() const
{
	return &sections;
}

void Compiler::SetSourcePath(ehs::Str_8 path)
{
	sourcePath = (ehs::Str_8 &&)path;
}

ehs::Str_8 Compiler::GetSourcePath() const
{
	return sourcePath;
}

void Compiler::SetHeapPath(ehs::Str_8 path)
{
	heapPath = (ehs::Str_8 &&)path;
}

ehs::Str_8 Compiler::GetHeapPath() const
{
	return heapPath;
}

void Compiler::SetTargetOS(TargetOS os)
{
	targetOs = os;
}

TargetOS Compiler::GetTargetOS() const
{
	return targetOs;
}

void Compiler::SetMode(CompileMode newMode)
{
	mode = newMode;
}

CompileMode Compiler::GetMode() const
{
	return mode;
}

void Compiler::SetDebugEnabled(bool enabled)
{
	debugEnabled = enabled;
}

bool Compiler::IsDebugEnabled() const
{
	return debugEnabled;
}

DebugInfo &Compiler::GetDebugInfo()
{
	return debugInfo;
}

const DebugInfo &Compiler::GetDebugInfo() const
{
	return debugInfo;
}

bool Compiler::HasIncluded(const ehs::UInt_64 &id) const
{
	for (ehs::UInt_64 i = 0; i < includedIds.Size(); ++i)
		if (includedIds[i] == id)
			return true;

	return false;
}

bool Compiler::HasIncluded(const ehs::Str_8 &path) const
{
	return HasIncluded(path.Hash_64());
}

bool Compiler::AddIncluded(const ehs::UInt_64 &id)
{
	if (HasIncluded(id))
		return false;

	includedIds.Push(id);
	return true;
}

bool Compiler::AddIncluded(const ehs::Str_8 &path)
{
	return AddIncluded(path.Hash_64());
}

bool Compiler::HasSymbol(const SymbolType &type, const ehs::UInt_64 &id) const
{
	for (ehs::UInt_64 i = 0; i < globalSymbols.Size(); ++i)
		if (globalSymbols[i].GetType() == type && globalSymbols[i].GetId() == id)
			return true;

	return false;
}

bool Compiler::HasSymbol(const SymbolType &type, const ehs::Str_8 &name) const
{
	return HasSymbol(type, name.Hash_64());
}

bool Compiler::AddSymbol(Symbol symbol)
{
	if (HasSymbol(symbol.GetType(), symbol.GetId()))
		return false;

	globalSymbols.Push((Symbol &&)symbol);

	return true;
}

Symbol *Compiler::GetSymbol(const SymbolType &type, const ehs::UInt_64 &id) const
{
	for (ehs::UInt_64 i = 0; i < globalSymbols.Size(); ++i)
		if (globalSymbols[i].GetType() == type && globalSymbols[i].GetId() == id)
			return &globalSymbols[i];

	return nullptr;
}

Symbol *Compiler::GetSymbol(const SymbolType &type, const ehs::Str_8 &name) const
{
	return GetSymbol(type, name.Hash_64());
}

const ehs::Array<Symbol> *Compiler::GetSymbols() const
{
	return &globalSymbols;
}

bool Compiler::AddLibrary(ArctyxLib lib)
{
	libraryTextSize += lib.GetText().Size();
	libraryDataSize += lib.GetData().Size();

	const ehs::Array<Symbol> &syms = lib.GetSymbols();
	for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
	{
		Symbol imported = syms[i];
		if (imported.GetType() != SymbolType::FUNCTION && imported.GetType() != SymbolType::VARIABLE &&
			imported.GetType() != SymbolType::CONSTRUCTOR)
			continue;

		imported.SetExternal(true);
		AddSymbol((Symbol &&)imported);
	}

	libraries.Push((ArctyxLib &&)lib);
	return true;
}

const ehs::Array<ArctyxLib> *Compiler::GetLibraries() const
{
	return &libraries;
}

ehs::UInt_64 Compiler::GetLibraryTextSize() const
{
	return libraryTextSize;
}

ehs::UInt_64 Compiler::GetLibraryDataSize() const
{
	return libraryDataSize;
}

ehs::UInt_64 Compiler::GetDataBaseVA() const
{
	// Platform fixed .data VAs used by the object format linkers.
	if (targetOs == TargetOS::Windows)
		return 0x140005000ull + libraryDataSize;
	if (targetOs == TargetOS::MacOS)
		return 0x100002000ull + libraryDataSize;
	return 0x402000ull + libraryDataSize;
}

void Compiler::AddReloc(Relocation reloc)
{
	relocs.Push((Relocation &&)reloc);
}

const ehs::Array<Relocation> *Compiler::GetRelocs() const
{
	return &relocs;
}

bool Compiler::HasSection(const ehs::UInt_64 &id) const
{
	for (ehs::UInt_64 i = 0; i < sections.Size(); ++i)
		if (sections[i].GetId() == id)
			return true;

	return false;
}

bool Compiler::HasSection(const ehs::Str_8 &name) const
{
	return HasSection(name.Hash_64());
}

bool Compiler::AddSection(Section section)
{
	if (HasSection(section.GetId()))
		return false;

	sections.Push((Section &&)section);

	return true;
}

Section *Compiler::GetSection(const ehs::UInt_64 &id) const
{
	for (ehs::UInt_64 i = 0; i < sections.Size(); ++i)
		if (sections[i].GetId() == id)
			return &sections[i];

	return nullptr;
}

Section *Compiler::GetSection(const ehs::Str_8 &name) const
{
	return GetSection(name.Hash_64());
}

ehs::Vector<ehs::Byte> Compiler::Compile(const ehs::Str_8 &code)
{
	sections.Clear();
	includedIds.Clear();
	globalSymbols.Clear();
	/* Pre-size so early AddSymbol bursts ($lit.*, decls) rarely move the buffer. */
	globalSymbols.Reserve(256);
	libraries.Clear();
	relocs.Clear();
	debugInfo.Clear();
	libraryTextSize = 0;
	libraryDataSize = 0;

	if (sourcePath.Size())
	{
		TargetOS srcOs = Target::DetectFromPath(sourcePath);
		if (!Target::RequireTargetMatch(srcOs, targetOs, sourcePath))
			return {};
		if (debugEnabled)
			debugInfo.SetCompileUnitPath(sourcePath);
	}

	ehs::Console::Write_8("Code:");
	ehs::Console::Write_8(code);

	ehs::Vector<Token> tokens = language->CompileIntoTokens(this, code);

	ehs::Console::Write_8("\nTokens:");
	for (ehs::UInt_64 i = 0; i < tokens.Size(); ++i)
	{
		if (tokens[i].GetType() == TokenT::UNKNOWN)
			ehs::Console::Write_8("UNKNOWN, ", false);
		else if (tokens[i].GetType() == TokenT::SEPARATOR)
			ehs::Console::Write_8("SEPARATOR, ", false);
		else if (tokens[i].GetType() == TokenT::BOOLEAN)
			ehs::Console::Write_8("BOOLEAN, ", false);
		else if (tokens[i].GetType() == TokenT::NUMBER)
			ehs::Console::Write_8("NUMBER, ", false);
		else if (tokens[i].GetType() == TokenT::STRING)
			ehs::Console::Write_8("STRING, ", false);
		else if (tokens[i].GetType() == TokenT::CHARACTER)
			ehs::Console::Write_8("CHARACTER, ", false);
		else if (tokens[i].GetType() == TokenT::KEYWORD)
			ehs::Console::Write_8("KEYWORD, ", false);
		else if (tokens[i].GetType() == TokenT::TYPE)
			ehs::Console::Write_8("TYPE, ", false);
		else if (tokens[i].GetType() == TokenT::IDENTIFIER)
			ehs::Console::Write_8("IDENTIFIER, ", false);
		else if (tokens[i].GetType() == TokenT::UNARY_OPERATOR)
			ehs::Console::Write_8("UNARY_OPERATOR, ", false);
		else if (tokens[i].GetType() == TokenT::COMPOUND_OPERATOR)
			ehs::Console::Write_8("COMPOUND_OPERATOR, ", false);
		else if (tokens[i].GetType() == TokenT::ENCAPSULATOR)
			ehs::Console::Write_8("ENCAPSULATOR, ", false);
		else if (tokens[i].GetType() == TokenT::EOL)
			ehs::Console::Write_8("EOL");
	}

	ehs::Vector<ehs::Byte> machineCode = language->CompileIntoMachineCode(this, tokens);

	ehs::Console::Write_8("\n\nSymbols:");
	for (ehs::UInt_64 i = 0; i < globalSymbols.Size(); ++i)
	{
		ehs::Console::Write_8("Type: ", false);

		if (globalSymbols[i].GetType() == SymbolType::VARIABLE)
			ehs::Console::Write_8("Variable", false);
		else if (globalSymbols[i].GetType() == SymbolType::FUNCTION)
			ehs::Console::Write_8("Function", false);
		else if (globalSymbols[i].GetType() == SymbolType::CLASS)
			ehs::Console::Write_8("Class", false);
		else if (globalSymbols[i].GetType() == SymbolType::MEMBER)
			ehs::Console::Write_8("Member", false);
		else if (globalSymbols[i].GetType() == SymbolType::METHOD)
			ehs::Console::Write_8("Method", false);
		else if (globalSymbols[i].GetType() == SymbolType::CONSTRUCTOR)
			ehs::Console::Write_8("Constructor", false);
		else if (globalSymbols[i].GetType() == SymbolType::STRUCTURE)
			ehs::Console::Write_8("Structure", false);
		else
			ehs::Console::Write_8("Unknown ", false);

		ehs::Console::Write_8(", Name: " + globalSymbols[i].GetName() + ", Id: " + globalSymbols[i].GetId() +
			", Line: " + globalSymbols[i].GetLine() + ", Ret: " + globalSymbols[i].GetValueType() +
			(globalSymbols[i].IsExternal() ? " [external]" : ""));
	}

	if (mode == CompileMode::Executable)
	{
		Symbol *entryPoint = GetSymbol(SymbolType::FUNCTION, entryPointId);
		if (!entryPoint)
			ehs::Console::Write_8("\nCompiler Error: Function symbol, \"" + entryPointName +
				"\", for the entry point was not found!");
	}

	return machineCode;
}
