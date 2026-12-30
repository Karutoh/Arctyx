#include "arctyx/compiler/Compiler.h"

#include <ehs/io/Console.h>

static ehs::UInt_64 SymbolKey(const SymbolType &type, ehs::UInt_64 id)
{
	return (((ehs::UInt_64)type) << 56) ^ id;
}

static ehs::UInt_64 ShortNameHash(const ehs::Str_8 &full)
{
	ehs::UInt_64 end = full.Size();
	for (ehs::UInt_64 i = 0; i < full.Size(); ++i)
	{
		if (full[i] == '#')
		{
			end = i;
			break;
		}
	}

	ehs::UInt_64 start = 0;
	for (ehs::UInt_64 i = 0; i < end; ++i)
	{
		if (full[i] == '.')
			start = i + 1;
		else if (full[i] == ':' && i + 1 < end && full[i + 1] == ':')
		{
			start = i + 2;
			++i;
		}
	}

	if (start >= end)
		return 0;
	if (!start && end == full.Size())
		return full.Hash_64();

	ehs::Str_8 shortName(&full[start], end - start);
	return shortName.Hash_64();
}

static ehs::UInt_64 ShortKey(const SymbolType &type, ehs::UInt_64 shortHash)
{
	return (((ehs::UInt_64)type) << 56) ^ shortHash;
}

Compiler::Compiler()
	: architecture(nullptr), language(nullptr), entryPointId(0), targetOs(Target::Host()),
	mode(CompileMode::Executable), debugEnabled(false), guiSubsystem(false), libraryTextSize(0), libraryDataSize(0)
{
}

Compiler::Compiler(const ehs::Str_8 &arch, const ehs::Str_8 &lang, ehs::Str_8 entryPoint)
	: targetOs(Target::Host()), mode(CompileMode::Executable), debugEnabled(false), guiSubsystem(false), libraryTextSize(0),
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
	sourceRequest((ehs::Str_8 &&)other.sourceRequest),
	heapPath((ehs::Str_8 &&)other.heapPath), libraryName((ehs::Str_8 &&)other.libraryName), targetOs(other.targetOs), mode(other.mode),
	debugEnabled(other.debugEnabled), guiSubsystem(other.guiSubsystem), debugInfo((DebugInfo &&)other.debugInfo),
	globalSymbols((ehs::Array<Symbol> &&)other.globalSymbols),
	symbolIndex(other.symbolIndex), shortNameIndex(other.shortNameIndex),
	sections((ehs::Array<Section> &&)other.sections), includedIds((ehs::Array<ehs::UInt_64> &&)other.includedIds),
	libraries((ehs::Array<ArctyxLib> &&)other.libraries),
	linkLibraries((ehs::Array<ehs::Str_8> &&)other.linkLibraries), relocs((ehs::Array<Relocation> &&)other.relocs),
	libraryTextSize(other.libraryTextSize), libraryDataSize(other.libraryDataSize),
	templateSource((ehs::Str_8 &&)other.templateSource), failed(other.failed)
{
	other.architecture = nullptr;
	other.language = nullptr;
	other.entryPointId = 0;
	other.debugEnabled = false;
	other.guiSubsystem = false;
	other.libraryTextSize = 0;
	other.libraryDataSize = 0;
}

Compiler::Compiler(const Compiler &other)
	: architecture(other.architecture), language(other.language), entryPointId(other.entryPointId),
	entryPointName(other.entryPointName), sourcePath(other.sourcePath), sourceRequest(other.sourceRequest),
	heapPath(other.heapPath), libraryName(other.libraryName),
	targetOs(other.targetOs), mode(other.mode), debugEnabled(other.debugEnabled), guiSubsystem(other.guiSubsystem), debugInfo(other.debugInfo),
	globalSymbols(other.globalSymbols), symbolIndex(other.symbolIndex), shortNameIndex(other.shortNameIndex),
	sections(other.sections), includedIds(other.includedIds),
	libraries(other.libraries), linkLibraries(other.linkLibraries), relocs(other.relocs), libraryTextSize(other.libraryTextSize),
	libraryDataSize(other.libraryDataSize), templateSource(other.templateSource), failed(other.failed)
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
	sourceRequest = (ehs::Str_8 &&)other.sourceRequest;
	heapPath = (ehs::Str_8 &&)other.heapPath;
	libraryName = (ehs::Str_8 &&)other.libraryName;
	targetOs = other.targetOs;
	mode = other.mode;
	debugEnabled = other.debugEnabled;
	guiSubsystem = other.guiSubsystem;
	debugInfo = (DebugInfo &&)other.debugInfo;
	globalSymbols = (ehs::Array<Symbol> &&)other.globalSymbols;
	symbolIndex = other.symbolIndex;
	shortNameIndex = other.shortNameIndex;
	sections = (ehs::Array<Section> &&)other.sections;
	includedIds = (ehs::Array<ehs::UInt_64> &&)other.includedIds;
	libraries = (ehs::Array<ArctyxLib> &&)other.libraries;
	linkLibraries = (ehs::Array<ehs::Str_8> &&)other.linkLibraries;
	relocs = (ehs::Array<Relocation> &&)other.relocs;
	libraryTextSize = other.libraryTextSize;
	libraryDataSize = other.libraryDataSize;
	templateSource = (ehs::Str_8 &&)other.templateSource;
	failed = other.failed;

	other.architecture = nullptr;
	other.language = nullptr;
	other.entryPointId = 0;
	other.debugEnabled = false;
	other.guiSubsystem = false;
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
	sourceRequest = other.sourceRequest;
	heapPath = other.heapPath;
	libraryName = other.libraryName;
	targetOs = other.targetOs;
	mode = other.mode;
	debugEnabled = other.debugEnabled;
	guiSubsystem = other.guiSubsystem;
	debugInfo = other.debugInfo;
	globalSymbols = other.globalSymbols;
	symbolIndex = other.symbolIndex;
	shortNameIndex = other.shortNameIndex;
	sections = other.sections;
	includedIds = other.includedIds;
	libraries = other.libraries;
	linkLibraries = other.linkLibraries;
	relocs = other.relocs;
	libraryTextSize = other.libraryTextSize;
	libraryDataSize = other.libraryDataSize;
	templateSource = other.templateSource;
	failed = other.failed;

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

void Compiler::SetLibraryName(ehs::Str_8 name)
{
	libraryName = (ehs::Str_8 &&)name;
}

ehs::Str_8 Compiler::GetLibraryName() const
{
	return libraryName;
}

ehs::Str_8 Compiler::GetSourcePath() const
{
	return sourcePath;
}

void Compiler::SetSourceRequest(ehs::Str_8 path)
{
	sourceRequest = (ehs::Str_8 &&)path;
}

ehs::Str_8 Compiler::GetSourceRequest() const
{
	return sourceRequest;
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

void Compiler::SetGuiSubsystem(bool enabled)
{
	guiSubsystem = enabled;
}

bool Compiler::IsGuiSubsystem() const
{
	return guiSubsystem;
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
	return GetSymbol(type, id) != nullptr;
}

bool Compiler::HasSymbol(const SymbolType &type, const ehs::Str_8 &name) const
{
	return HasSymbol(type, name.Hash_64());
}

bool Compiler::AddSymbol(Symbol symbol)
{
	const ehs::UInt_64 key = SymbolKey(symbol.GetType(), symbol.GetId());
	ehs::UInt_32 *existing = symbolIndex.Find(key);
	if (existing)
	{
		/* A local definition replaces an earlier shared-library or Extern import. */
		if (globalSymbols[*existing].IsExternal() && !symbol.IsExternal())
		{
			/* Instantiating a library class re-parses its fields. Keep the imported layout. */
			const Symbol &imported = globalSymbols[*existing];
			if (symbol.GetType() == SymbolType::MEMBER)
			{
				symbol.SetAddress(imported.GetAddress());
				if (imported.GetSize())
					symbol.SetSize(imported.GetSize());
				if (imported.IsArray())
					symbol.SetArray(true);
				if (symbol.GetReturnKind() == ReturnKind::UNKNOWN &&
					imported.GetReturnKind() != ReturnKind::UNKNOWN)
					symbol.SetReturnKind(imported.GetReturnKind());
			}
			else if ((symbol.GetType() == SymbolType::CLASS || symbol.GetType() == SymbolType::STRUCTURE) &&
				imported.GetSize())
				symbol.SetSize(imported.GetSize());
			globalSymbols[*existing] = symbol;
			return true;
		}
		return false;
	}

	const ehs::UInt_32 index = (ehs::UInt_32)globalSymbols.Size();
	const ehs::UInt_64 shortHash = ShortNameHash(symbol.GetName());
	globalSymbols.Push((Symbol &&)symbol);
	symbolIndex.Insert(key, index);
	shortNameIndex.GetOrInsert(ShortKey(globalSymbols[index].GetType(), shortHash)).Push(index);
	return true;
}

Symbol *Compiler::GetSymbol(const SymbolType &type, const ehs::UInt_64 &id) const
{
	const ehs::UInt_32 *index = symbolIndex.Find(SymbolKey(type, id));
	if (!index)
		return nullptr;
	return &globalSymbols[*index];
}

Symbol *Compiler::GetSymbol(const SymbolType &type, const ehs::Str_8 &name) const
{
	return GetSymbol(type, name.Hash_64());
}

const ehs::Array<Symbol> *Compiler::GetSymbols() const
{
	return &globalSymbols;
}

void Compiler::CollectByShortName(const SymbolType &type, const ehs::Str_8 &shortName,
	ehs::Array<ehs::UInt_32> &out) const
{
	out.Clear();
	const ehs::Array<ehs::UInt_32> *ids = shortNameIndex.Find(ShortKey(type, shortName.Hash_64()));
	if (!ids)
		return;
	for (ehs::UInt_64 i = 0; i < ids->Size(); ++i)
	{
		const ehs::Str_8 &full = globalSymbols[(*ids)[i]].GetName();
		ehs::UInt_64 end = full.Size();
		for (ehs::UInt_64 c = 0; c < full.Size(); ++c)
		{
			if (full[c] == '#')
			{
				end = c;
				break;
			}
		}
		ehs::UInt_64 start = 0;
		for (ehs::UInt_64 c = 0; c < end; ++c)
		{
			if (full[c] == '.')
				start = c + 1;
			else if (full[c] == ':' && c + 1 < end && full[c + 1] == ':')
			{
				start = c + 2;
				++c;
			}
		}
		if (end - start != shortName.Size())
			continue;
		bool match = true;
		for (ehs::UInt_64 c = 0; c < shortName.Size(); ++c)
		{
			if (full[start + c] != shortName[c])
			{
				match = false;
				break;
			}
		}
		if (match)
			out.Push((*ids)[i]);
	}
}

void Compiler::AddLinkLibrary(ehs::Str_8 path)
{
	if (path.Size())
		linkLibraries.Push((ehs::Str_8 &&)path);
}

const ehs::Array<ehs::Str_8> &Compiler::GetLinkLibraries() const
{
	return linkLibraries;
}

static bool IsCompilerVTableSymbolName(const ehs::Str_8 &name)
{
	if (name == "$vtable_init" || name == "$vtables_ready")
		return true;
	return name.Size() > 8 && ehs::Str_8(&name[name.Size() - 8], 8) == ".$vtable";
}

static bool NameStartsWith(const ehs::Str_8 &name, const ehs::Str_8 &prefix)
{
	return name.Size() >= prefix.Size() && ehs::Str_8(&name[0], prefix.Size()) == prefix;
}

/* Names the compiler generates for one unit. Every unit has its own $lit.0 and
   $vtable_init, so these never refer to another unit's symbol. */
static bool IsUnitLocalSymbolName(const ehs::Str_8 &name)
{
	return NameStartsWith(name, "$lit.") || NameStartsWith(name, "$static.") || IsCompilerVTableSymbolName(name);
}

/* The $lit. prefix keeps the renamed symbol out of shared exports and metadata. */
static ehs::Str_8 LibraryLocalName(const ehs::UInt_64 libIndex, const ehs::Str_8 &name)
{
	return ehs::Str_8("$lit.lib") + ehs::Str_8::FromNum(libIndex) + "." + name + ".local";
}

static Symbol RenameSymbol(const Symbol &sym, ehs::Str_8 name)
{
	Symbol renamed(sym.GetType(), (ehs::Str_8 &&)name, sym.GetLine());
	renamed.SetAddress(sym.GetAddress());
	renamed.SetSize(sym.GetSize());
	renamed.SetValueType(sym.GetValueType());
	renamed.SetParentName(sym.GetParentName());
	for (ehs::UInt_64 i = 0; i < sym.GetParams().Size(); ++i)
		renamed.AddParam(sym.GetParams()[i]);
	for (ehs::UInt_64 i = 0; i < sym.GetReturns().Size(); ++i)
		renamed.AddReturn(sym.GetReturns()[i]);
	renamed.SetExternal(sym.IsExternal());
	renamed.SetFlags(sym.GetFlags());
	renamed.SetReturnKind(sym.GetReturnKind());
	renamed.SetSlot(sym.GetSlot());
	return renamed;
}

bool Compiler::AddLibrary(ArctyxLib lib)
{
	libraryTextSize += lib.GetText().Size();
	libraryDataSize += lib.GetData().Size();

	const ehs::UInt_64 libIndex = libraries.Size();
	const ehs::Array<Symbol> &syms = lib.GetSymbols();
	ehs::Array<Symbol> kept;
	for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
	{
		const bool linkable = syms[i].GetType() == SymbolType::FUNCTION ||
			syms[i].GetType() == SymbolType::VARIABLE || syms[i].GetType() == SymbolType::CONSTRUCTOR ||
			syms[i].GetType() == SymbolType::DESTRUCTOR;
		if (!linkable)
		{
			kept.Push(syms[i]);
			/* The consumer needs the layout of each type. An archive may repeat a type of another one. */
			if (syms[i].GetType() == SymbolType::CLASS || syms[i].GetType() == SymbolType::STRUCTURE ||
				syms[i].GetType() == SymbolType::MEMBER)
			{
				Symbol imported = syms[i];
				imported.SetExternal(true);
				AddSymbol((Symbol &&)imported);
			}
			continue;
		}

		/* Renaming keeps the library bound to its own strings and vtables, and
		   the consumer never sees them. */
		if (IsUnitLocalSymbolName(syms[i].GetName()))
		{
			kept.Push(RenameSymbol(syms[i], LibraryLocalName(libIndex, syms[i].GetName())));
			continue;
		}

		const bool immConst = syms[i].GetType() == SymbolType::VARIABLE &&
			syms[i].GetAddress() == 18446744073709551615ull;

		/* The library only references this one. Its address belongs to another
		   archive, so the linker has to find the definition by name. */
		if (syms[i].IsExternal() && !syms[i].GetParentName().Size() && !immConst)
			continue;

		kept.Push(syms[i]);
		Symbol imported = syms[i];
		if (!immConst)
			imported.SetExternal(true);
		AddSymbol((Symbol &&)imported);
	}
	lib.GetSymbols() = (ehs::Array<Symbol> &&)kept;

	ehs::Array<Relocation> &libRelocs = lib.GetRelocs();
	for (ehs::UInt_64 i = 0; i < libRelocs.Size(); ++i)
		if (IsUnitLocalSymbolName(libRelocs[i].symbolName))
			libRelocs[i].symbolName = LibraryLocalName(libIndex, libRelocs[i].symbolName);

	libraries.Push((ArctyxLib &&)lib);
	return true;
}

/* A symbol with storage or code that a shared library keeps to itself. */
static bool IsHiddenExport(const Symbol &sym)
{
	return (sym.GetType() == SymbolType::FUNCTION || sym.GetType() == SymbolType::CONSTRUCTOR ||
		sym.GetType() == SymbolType::DESTRUCTOR || sym.GetType() == SymbolType::VARIABLE ||
		sym.GetType() == SymbolType::METHOD) && sym.IsHiddenFromShared();
}

bool Compiler::AddSharedLibrary(ArctyxLib lib, ehs::Str_8 soname)
{
	const ehs::Array<Symbol> &syms = lib.GetSymbols();
	for (ehs::UInt_64 i = 0; i < syms.Size(); ++i)
	{
		Symbol imported = syms[i];
		if (imported.GetType() != SymbolType::FUNCTION && imported.GetType() != SymbolType::VARIABLE &&
			imported.GetType() != SymbolType::CONSTRUCTOR && imported.GetType() != SymbolType::DESTRUCTOR &&
			imported.GetType() != SymbolType::CLASS &&
			imported.GetType() != SymbolType::STRUCTURE && imported.GetType() != SymbolType::MEMBER &&
			imported.GetType() != SymbolType::METHOD)
			continue;
		if (imported.IsExternal())
			continue;
		if (imported.GetName().Size() >= 5 && imported.GetName()[0] == '$' && imported.GetName()[1] == 'l' &&
			imported.GetName()[2] == 'i' && imported.GetName()[3] == 't' && imported.GetName()[4] == '.')
			continue;
		/* Each image owns its vtables and $vtable_init. Importing them makes
		   local constructors store an IAT slot as the object vptr. */
		if (IsCompilerVTableSymbolName(imported.GetName()))
			continue;
		if ((imported.GetType() == SymbolType::FUNCTION || imported.GetType() == SymbolType::CONSTRUCTOR ||
				imported.GetType() == SymbolType::DESTRUCTOR ||
				imported.GetType() == SymbolType::VARIABLE || imported.GetType() == SymbolType::METHOD) &&
			HasSymbol(imported.GetType(), imported.GetId()))
		{
			Symbol *existing = GetSymbol(imported.GetType(), imported.GetId());
			if (existing && !existing->IsExternal())
				continue;
		}

		const bool immConst = imported.GetType() == SymbolType::VARIABLE &&
			imported.GetAddress() == 18446744073709551615ull;
		if (!immConst)
		{
			/* The library does not export these, and the loader rejects a program that asks for one. A Priv
			   name stays known so that a use of it reports why it fails. */
			if (IsHiddenExport(imported) && !imported.IsPrivate())
				continue;
			imported.SetExternal(true);
			if (!IsHiddenExport(imported) && (imported.GetType() == SymbolType::FUNCTION || imported.GetType() == SymbolType::CONSTRUCTOR ||
				imported.GetType() == SymbolType::DESTRUCTOR ||
				imported.GetType() == SymbolType::VARIABLE || imported.GetType() == SymbolType::METHOD))
				imported.SetParentName(soname);
		}
		AddSymbol((Symbol &&)imported);
	}

	/* Empty text/data: the consumer links the shared object dynamically.
	   Templates stay on the library record so instantiation can read them.
	   Mark exported callables as imports so CollectImage emits PLT thunks
	   instead of treating the empty library as statically linked code. */
	ehs::Array<Symbol> &libSyms = lib.GetSymbols();
	ehs::Array<Symbol> exported;
	for (ehs::UInt_64 i = 0; i < libSyms.Size(); ++i)
		if (!IsHiddenExport(libSyms[i]))
			exported.Push(libSyms[i]);
	libSyms = (ehs::Array<Symbol> &&)exported;
	for (ehs::UInt_64 i = 0; i < libSyms.Size(); ++i)
	{
		if (libSyms[i].IsExternal())
			continue;
		if (libSyms[i].GetType() != SymbolType::FUNCTION && libSyms[i].GetType() != SymbolType::CONSTRUCTOR &&
			libSyms[i].GetType() != SymbolType::DESTRUCTOR &&
			libSyms[i].GetType() != SymbolType::VARIABLE && libSyms[i].GetType() != SymbolType::METHOD)
			continue;
		if (libSyms[i].GetName().Size() >= 5 && libSyms[i].GetName()[0] == '$' && libSyms[i].GetName()[1] == 'l' &&
			libSyms[i].GetName()[2] == 'i' && libSyms[i].GetName()[3] == 't' && libSyms[i].GetName()[4] == '.')
			continue;
		if (IsCompilerVTableSymbolName(libSyms[i].GetName()))
			continue;
		if (libSyms[i].GetType() == SymbolType::VARIABLE &&
			libSyms[i].GetAddress() == 18446744073709551615ull)
			continue;
		libSyms[i].SetExternal(true);
		libSyms[i].SetParentName(soname);
	}
	lib.SetText({});
	lib.SetData({});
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

void Compiler::SetTemplateSource(ehs::Str_8 source)
{
	templateSource = (ehs::Str_8 &&)source;
}

const ehs::Str_8 &Compiler::GetTemplateSource() const
{
	return templateSource;
}

void Compiler::SetFailed()
{
	failed = true;
}

bool Compiler::HasFailed() const
{
	return failed;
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
	symbolIndex.Clear();
	shortNameIndex.Clear();
	/* Pre-size so early AddSymbol bursts ($lit.*, decls) rarely move the buffer. */
	globalSymbols.Reserve(4096);
	libraries.Clear();
	relocs.Clear();
	debugInfo.Clear();
	libraryTextSize = 0;
	libraryDataSize = 0;
	templateSource = {};
	failed = false;

	if (sourcePath.Size())
	{
		TargetOS srcOs = Target::DetectFromPath(sourcePath);
		if (!Target::RequireTargetMatch(srcOs, targetOs, sourcePath))
			return {};
		ehs::Str_8 archName = architecture ? architecture->GetName() : ehs::Str_8("x64");
		ehs::Str_8 selectError;
		ehs::Str_8 selected = Target::SelectSource(sourcePath, archName, targetOs, selectError);
		if (!selected.Size())
		{
			ehs::Console::Write_8(selectError);
			return {};
		}
		if (selected != sourcePath)
		{
			ehs::Console::Write_8("Source \"" + sourcePath + "\" was resolved after includes were mapped.");
			return {};
		}
		if (debugEnabled)
			debugInfo.SetCompileUnitPath(sourcePath);
	}

	ehs::Console::Write_8("  Parsing source...");
	ehs::Vector<Token> tokens = language->CompileIntoTokens(this, code);
	if (!tokens.Size())
		return {};

	ehs::Console::Write_8("  Generating machine code (" + ehs::Str_8::FromNum(tokens.Size()) + " tokens)...");
	ehs::Vector<ehs::Byte> machineCode = language->CompileIntoMachineCode(this, tokens);

	if (mode == CompileMode::Executable)
	{
		Symbol *entryPoint = GetSymbol(SymbolType::FUNCTION, entryPointId);
		if (!entryPoint && !failed)
			ehs::Console::Write_8("\nCompiler Error: Function symbol, \"" + entryPointName +
				"\", for the entry point was not found!");
	}

	if (machineCode.Size())
		ehs::Console::Write_8("  Codegen done (" + ehs::Str_8::FromNum(machineCode.Size()) + " bytes).");

	return machineCode;
}
