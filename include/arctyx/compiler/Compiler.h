#pragma once

#include <ehs/Array.h>
#include <ehs/Serializer.h>

#include "Architecture.h"
#include "DebugInfo.h"
#include "Language.h"
#include "Section.h"
#include "Stack.h"
#include "Symbol.h"
#include "Target.h"
#include "UIntMap.h"
#include "arctyx/linker/ArctyxLib.h"

enum class CompileMode : ehs::UInt_8
{
	Executable = 0,
	Library = 1,
	Shared = 2
};

class EHS_LIB_IO Compiler
{
private:
	const Architecture *architecture;
	const Language *language;
	ehs::UInt_64 entryPointId;
	ehs::Str_8 entryPointName;
	ehs::Str_8 sourcePath;
	ehs::Str_8 sourceRequest;
	ehs::Str_8 heapPath;
	ehs::Str_8 libraryName;
	TargetOS targetOs;
	CompileMode mode;
	bool debugEnabled;
	bool guiSubsystem;
	DebugInfo debugInfo;
	ehs::Array<Symbol> globalSymbols;
	UIntMap<ehs::UInt_32> symbolIndex;
	UIntMap<ehs::Array<ehs::UInt_32>> shortNameIndex;
	ehs::Array<Section> sections;
	ehs::Array<ehs::UInt_64> includedIds;
	ehs::Array<ArctyxLib> libraries;
	ehs::Array<ehs::Str_8> linkLibraries;
	ehs::Array<Relocation> relocs;
	ehs::UInt_64 libraryTextSize;
	ehs::UInt_64 libraryDataSize;
	ehs::Str_8 templateSource;
	bool failed = false;

public:
	Compiler();

	Compiler(const ehs::Str_8 &arch, const ehs::Str_8 &lang, ehs::Str_8 entryPoint);

	Compiler(Compiler &&other) noexcept;

	Compiler(const Compiler &other);

	Compiler &operator=(Compiler &&other) noexcept;

	Compiler &operator=(const Compiler &other);

	const Architecture *GetArchitecture() const;

	const Language *GetLanguage() const;

	ehs::Str_8 GetEntryPointName() const;

	const ehs::Array<Section> *GetSections() const;

	void SetSourcePath(ehs::Str_8 path);

	/// Name of the library being built. It names the function that constructs the library's global objects.
	void SetLibraryName(ehs::Str_8 name);

	ehs::Str_8 GetLibraryName() const;

	ehs::Str_8 GetSourcePath() const;

	/// Path the user asked to compile, before filename-tag selection.
	void SetSourceRequest(ehs::Str_8 path);

	ehs::Str_8 GetSourceRequest() const;

	/// Override default heap unit. Empty = use Heap at the Arctyx root, then filename tags.
	void SetHeapPath(ehs::Str_8 path);

	ehs::Str_8 GetHeapPath() const;

	void SetTargetOS(TargetOS os);

	TargetOS GetTargetOS() const;

	void SetMode(CompileMode newMode);

	CompileMode GetMode() const;

	void SetDebugEnabled(bool enabled);

	bool IsDebugEnabled() const;

	void SetGuiSubsystem(bool enabled);

	bool IsGuiSubsystem() const;

	DebugInfo &GetDebugInfo();

	const DebugInfo &GetDebugInfo() const;

	bool HasIncluded(const ehs::UInt_64 &id) const;

	bool HasIncluded(const ehs::Str_8 &path) const;

	/// Registers a source file as included. Returns false if it was already included.
	bool AddIncluded(const ehs::UInt_64 &id);

	bool AddIncluded(const ehs::Str_8 &path);

	bool HasSymbol(const SymbolType &type, const ehs::UInt_64 &id) const;

	bool HasSymbol(const SymbolType &type, const ehs::Str_8 &name) const;

	bool AddSymbol(Symbol symbol);

	Symbol *GetSymbol(const SymbolType &type, const ehs::UInt_64 &id) const;

	Symbol *GetSymbol(const SymbolType &type, const ehs::Str_8 &name) const;

	const ehs::Array<Symbol> *GetSymbols() const;

	/// Symbols whose final name component matches `shortName`.
	void CollectByShortName(const SymbolType &type, const ehs::Str_8 &shortName,
		ehs::Array<ehs::UInt_32> &out) const;

	void AddLinkLibrary(ehs::Str_8 path);

	const ehs::Array<ehs::Str_8> &GetLinkLibraries() const;

	bool AddLibrary(ArctyxLib lib);

	/// Imports signatures and templates from a shared library. Code stays in the .so.
	bool AddSharedLibrary(ArctyxLib lib, ehs::Str_8 soname);

	const ehs::Array<ArctyxLib> *GetLibraries() const;

	ehs::UInt_64 GetLibraryTextSize() const;

	ehs::UInt_64 GetLibraryDataSize() const;

	void SetTemplateSource(ehs::Str_8 source);

	const ehs::Str_8 &GetTemplateSource() const;

	/// The language reported an error, so nothing may be written.
	void SetFailed();

	bool HasFailed() const;

	void AddReloc(Relocation reloc);

	const ehs::Array<Relocation> *GetRelocs() const;

	bool HasSection(const ehs::UInt_64 &id) const;

	bool HasSection(const ehs::Str_8 &name) const;

	bool AddSection(Section section);

	Section *GetSection(const ehs::UInt_64 &id) const;

	Section *GetSection(const ehs::Str_8 &name) const;

	ehs::Vector<ehs::Byte> Compile(const ehs::Str_8 &code);

};
