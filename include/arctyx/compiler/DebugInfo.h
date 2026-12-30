#pragma once

#include <ehs/Array.h>
#include <ehs/Str.h>
#include <ehs/Types.h>
#include <ehs/Vector.h>

/// One PC → source mapping (addresses are .text-relative until link).
struct DebugLineEntry
{
	ehs::UInt_64 address;
	ehs::UInt_32 fileIndex;
	ehs::UInt_32 line;
};

/// Concatenated preprocessing line → original file/line (1-based).
struct DebugSourceMapEntry
{
	ehs::UInt_32 fileIndex;
	ehs::UInt_32 origLine;
};

struct DebugLocal
{
	ehs::Str_8 name;
	ehs::Str_8 typeName;
	ehs::SInt_32 rbpOffset;
	ehs::UInt_32 size;
	bool isParam;
};

struct DebugFunction
{
	ehs::Str_8 name;
	ehs::UInt_64 lowPc;
	ehs::UInt_64 highPc;
	ehs::UInt_32 declFile;
	ehs::UInt_32 declLine;
	ehs::Array<DebugLocal> locals;
};

struct DebugMember
{
	ehs::Str_8 name;
	ehs::Str_8 typeName;
	ehs::UInt_32 offset;
	ehs::UInt_32 size;
};

struct DebugType
{
	ehs::Str_8 name;
	ehs::UInt_32 size;
	bool isStruct;
	ehs::Array<DebugMember> members;
};

/// An enum, which debuggers show as the integer that stores it.
struct DebugEnum
{
	ehs::Str_8 name;
	ehs::UInt_8 size;
	bool isSigned;
};

/// Emitted DWARF section payloads (absolute VAs already applied).
struct DwarfSections
{
	ehs::Vector<ehs::Byte> abbrev;
	ehs::Vector<ehs::Byte> info;
	ehs::Vector<ehs::Byte> line;
	ehs::Vector<ehs::Byte> str;
};

class EHS_LIB_IO DebugInfo
{
private:
	ehs::Str_8 compileUnitPath;
	ehs::Array<ehs::Str_8> files;
	ehs::Array<DebugLineEntry> lines;
	ehs::Array<DebugFunction> functions;
	ehs::Array<DebugSourceMapEntry> sourceMap;
	ehs::Array<DebugType> types;
	ehs::Array<DebugEnum> enums;

	const DebugEnum *FindEnum(const ehs::Str_8 &name) const;

	ehs::UInt_16 BaseTypeSize(const ehs::Str_8 &typeName, ehs::UInt_32 fallback) const;

	ehs::UInt_8 BaseTypeEncoding(const ehs::Str_8 &typeName) const;

public:
	DebugInfo();

	void Clear();

	void SetCompileUnitPath(ehs::Str_8 path);

	ehs::Str_8 GetCompileUnitPath() const;

	/// Registers a source file; returns 1-based DWARF file index.
	ehs::UInt_32 AddFile(ehs::Str_8 path);

	/// Path registered for a 1-based file index.
	ehs::Str_8 GetFilePath(ehs::UInt_32 fileIndex) const;

	/// Record one concatenated source line (call once per emitted `\n` line).
	void MapConcatLine(ehs::UInt_32 fileIndex, ehs::UInt_32 origLine);

	/// Insert a concatenated source line before 0-based index `at`.
	void InsertConcatLine(ehs::UInt_32 at, ehs::UInt_32 fileIndex, ehs::UInt_32 origLine);

	/// Map 1-based concatenated line → file index + original 1-based line.
	bool ResolveConcatLine(ehs::UInt_32 concatLine, ehs::UInt_32 &fileIndex, ehs::UInt_32 &origLine) const;

	void AddLine(ehs::UInt_64 textOffset, ehs::UInt_32 fileIndex, ehs::UInt_32 line);

	void AddFunction(DebugFunction fn);

	void ClearTypes();

	void AddType(DebugType type);

	void AddEnum(ehs::Str_8 name, ehs::UInt_8 size, bool isSigned);

	const ehs::Array<DebugLineEntry> &GetLines() const;

	const ehs::Array<DebugFunction> &GetFunctions() const;

	const ehs::Array<DebugType> &GetTypes() const;

	bool Empty() const;

	/// Build DWARF 4 sections. textVA is the linked VA of .text byte 0.
	DwarfSections EmitDwarf4(ehs::UInt_64 textVA, bool aarch64 = false) const;
};
