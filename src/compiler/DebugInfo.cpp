#include "arctyx/compiler/DebugInfo.h"

static void AppendByte(ehs::Vector<ehs::Byte> &out, ehs::UInt_8 v)
{
	out.Push(v);
}

static void AppendBytes(ehs::Vector<ehs::Byte> &out, const ehs::Byte *data, ehs::UInt_64 size)
{
	if (size && data)
		out.Push(data, size);
}

static void AppendU16(ehs::Vector<ehs::Byte> &out, ehs::UInt_16 v)
{
	out.Push((ehs::Byte)(v & 0xFF));
	out.Push((ehs::Byte)((v >> 8) & 0xFF));
}

static void AppendU32(ehs::Vector<ehs::Byte> &out, ehs::UInt_32 v)
{
	out.Push((ehs::Byte *)&v, sizeof(v));
}

static void AppendU64(ehs::Vector<ehs::Byte> &out, ehs::UInt_64 v)
{
	out.Push((ehs::Byte *)&v, sizeof(v));
}

static void AppendUleb(ehs::Vector<ehs::Byte> &out, ehs::UInt_64 value)
{
	do
	{
		ehs::UInt_8 byte = (ehs::UInt_8)(value & 0x7F);
		value >>= 7;
		if (value)
			byte |= 0x80;
		out.Push(byte);
	} while (value);
}

static void AppendSleb(ehs::Vector<ehs::Byte> &out, ehs::SInt_64 value)
{
	bool more = true;
	while (more)
	{
		ehs::UInt_8 byte = (ehs::UInt_8)(value & 0x7F);
		value >>= 7;
		const bool sign = (byte & 0x40) != 0;
		if ((value == 0 && !sign) || (value == -1 && sign))
			more = false;
		else
			byte |= 0x80;
		out.Push(byte);
	}
}

static void AppendCString(ehs::Vector<ehs::Byte> &out, const ehs::Str_8 &str)
{
	if (str.Size())
		out.Push((const ehs::Byte *)&str[0], str.Size());
	out.Push((ehs::Byte)0);
}

static ehs::UInt_32 AddString(ehs::Vector<ehs::Byte> &strTab, const ehs::Str_8 &s)
{
	ehs::UInt_32 off = (ehs::UInt_32)strTab.Size();
	AppendCString(strTab, s);
	return off;
}

static ehs::Str_8 FileNameOnly(const ehs::Str_8 &path)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
		if (path[i] == '/' || path[i] == '\\')
			cut = i + 1;
	if (cut >= path.Size())
		return path;
	return ehs::Str_8(&path[cut], path.Size() - cut);
}

static ehs::Str_8 DirNameOnly(const ehs::Str_8 &path)
{
	ehs::UInt_64 cut = 0;
	bool found = false;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
	{
		if (path[i] == '/' || path[i] == '\\')
		{
			cut = i;
			found = true;
		}
	}
	if (!found)
		return ".";
	if (cut == 0)
		return "/";
	return ehs::Str_8(&path[0], cut);
}

const DebugEnum *DebugInfo::FindEnum(const ehs::Str_8 &name) const
{
	for (ehs::UInt_64 i = 0; i < enums.Size(); ++i)
		if (enums[i].name == name)
			return &enums[i];
	return nullptr;
}

ehs::UInt_8 DebugInfo::BaseTypeEncoding(const ehs::Str_8 &typeName) const
{
	const DebugEnum *found = FindEnum(typeName);
	if (found)
		return found->isSigned ? 0x05 : 0x07; // DW_ATE_signed, DW_ATE_unsigned
	if (typeName == "Bool")
		return 0x02; // DW_ATE_boolean
	if (typeName.Size() >= 4 && typeName[0] == 'S' && typeName[1] == 'I' &&
		typeName[2] == 'n' && typeName[3] == 't')
		return 0x05; // DW_ATE_signed
	if (typeName == "Char_8" || typeName == "Char_16" || typeName == "Char_32")
		return 0x08; // DW_ATE_unsigned_char
	if (typeName == "Float_32" || typeName == "Float_64")
		return 0x04; // DW_ATE_float
	return 0x07; // DW_ATE_unsigned
}

static bool TypeNameIsArray(const ehs::Str_8 &typeName)
{
	for (ehs::UInt_64 i = 0; i < typeName.Size(); ++i)
		if (typeName[i] == '[')
			return true;
	return false;
}

/* Splits a type name such as UInt_64[3] or [] into the element type and the count. */
static ehs::Str_8 ArrayElementType(const ehs::Str_8 &typeName, ehs::UInt_64 &count)
{
	ehs::UInt_64 open = typeName.Size();
	while (open > 0 && typeName[open - 1] != '[')
		--open;
	count = 0;
	for (ehs::UInt_64 i = open; i < typeName.Size() && typeName[i] >= '0' && typeName[i] <= '9'; ++i)
		count = count * 10 + (typeName[i] - '0');
	if (open <= 1)
		return "UInt_8";
	return ehs::Str_8(&typeName[0], open - 1);
}

static bool TypeNameIsPointer(const ehs::Str_8 &typeName)
{
	for (ehs::UInt_64 i = 0; i < typeName.Size(); ++i)
		if (typeName[i] == '*')
			return true;
	return false;
}

static const DebugType *FindStructType(const ehs::Array<DebugType> &types, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < types.Size(); ++i)
		if (types[i].isStruct && types[i].name == name)
			return &types[i];
	return nullptr;
}

ehs::UInt_16 DebugInfo::BaseTypeSize(const ehs::Str_8 &typeName, ehs::UInt_32 fallback) const
{
	/* Arrays keep the local's byte size (UInt_8[10] is 10, not 1). */
	if (TypeNameIsArray(typeName) || typeName == "[]")
	{
		if (fallback)
			return (ehs::UInt_16)(fallback > 65535u ? 65535u : fallback);
		return 1;
	}
	/* Pointers are 8-byte addresses (UInt_8* must not shrink to 1). */
	if (typeName == "*" || TypeNameIsPointer(typeName))
		return 8;
	const DebugEnum *found = FindEnum(typeName);
	if (found)
		return found->size;
	/* Primitive widths only — class names such as Str$Char_8 must keep object size. */
	if (typeName == "Bool" || typeName == "Byte" || typeName == "Char_8" ||
		typeName == "UInt_8" || typeName == "SInt_8")
		return 1;
	if (typeName == "Char_16" || typeName == "UInt_16" || typeName == "SInt_16")
		return 2;
	if (typeName == "Char_32" || typeName == "UInt_32" || typeName == "SInt_32" ||
		typeName == "Float_32")
		return 4;
	if (typeName == "UInt_64" || typeName == "SInt_64" || typeName == "Float_64")
		return 8;
	if (fallback)
		return (ehs::UInt_16)(fallback > 65535u ? 65535u : fallback);
	return 8;
}

DebugInfo::DebugInfo()
{
}

void DebugInfo::Clear()
{
	compileUnitPath = ehs::Str_8();
	files.Clear();
	lines.Clear();
	functions.Clear();
	sourceMap.Clear();
	types.Clear();
	enums.Clear();
}

void DebugInfo::SetCompileUnitPath(ehs::Str_8 path)
{
	compileUnitPath = (ehs::Str_8 &&)path;
	if (compileUnitPath.Size())
		AddFile(compileUnitPath);
}

ehs::Str_8 DebugInfo::GetCompileUnitPath() const
{
	return compileUnitPath;
}

ehs::UInt_32 DebugInfo::AddFile(ehs::Str_8 path)
{
	for (ehs::UInt_64 i = 0; i < files.Size(); ++i)
		if (files[i] == path)
			return (ehs::UInt_32)(i + 1);

	files.Push((ehs::Str_8 &&)path);
	return (ehs::UInt_32)files.Size();
}

ehs::Str_8 DebugInfo::GetFilePath(ehs::UInt_32 fileIndex) const
{
	if (!fileIndex || fileIndex > files.Size())
		return {};
	return files[fileIndex - 1];
}

void DebugInfo::MapConcatLine(ehs::UInt_32 fileIndex, ehs::UInt_32 origLine)
{
	if (!fileIndex)
		fileIndex = 1;
	sourceMap.Push({fileIndex, origLine});
}

void DebugInfo::InsertConcatLine(ehs::UInt_32 at, ehs::UInt_32 fileIndex, ehs::UInt_32 origLine)
{
	if (!fileIndex)
		fileIndex = 1;
	if (at > sourceMap.Size())
		at = (ehs::UInt_32)sourceMap.Size();
	sourceMap.Insert(at, {fileIndex, origLine});
}

bool DebugInfo::ResolveConcatLine(ehs::UInt_32 concatLine, ehs::UInt_32 &fileIndex, ehs::UInt_32 &origLine) const
{
	if (!concatLine || concatLine > sourceMap.Size())
		return false;
	const DebugSourceMapEntry &e = sourceMap[concatLine - 1];
	fileIndex = e.fileIndex;
	origLine = e.origLine;
	return true;
}

void DebugInfo::AddLine(ehs::UInt_64 textOffset, ehs::UInt_32 fileIndex, ehs::UInt_32 line)
{
	if (!fileIndex)
		fileIndex = 1;
	lines.Push({textOffset, fileIndex, line});
}

void DebugInfo::AddFunction(DebugFunction fn)
{
	functions.Push((DebugFunction &&)fn);
}

void DebugInfo::ClearTypes()
{
	types.Clear();
}

void DebugInfo::AddType(DebugType type)
{
	for (ehs::UInt_64 i = 0; i < types.Size(); ++i)
		if (types[i].name == type.name)
		{
			types[i] = (DebugType &&)type;
			return;
		}
	types.Push((DebugType &&)type);
}

void DebugInfo::AddEnum(ehs::Str_8 name, ehs::UInt_8 size, bool isSigned)
{
	enums.Push({(ehs::Str_8 &&)name, size, isSigned});
}

const ehs::Array<DebugLineEntry> &DebugInfo::GetLines() const
{
	return lines;
}

const ehs::Array<DebugFunction> &DebugInfo::GetFunctions() const
{
	return functions;
}

const ehs::Array<DebugType> &DebugInfo::GetTypes() const
{
	return types;
}

bool DebugInfo::Empty() const
{
	return !functions.Size() && !lines.Size();
}

DwarfSections DebugInfo::EmitDwarf4(ehs::UInt_64 textVA, bool aarch64) const
{
	DwarfSections out;
	AppendByte(out.str, 0);

	ehs::UInt_32 producerOff = AddString(out.str, "Arctyx");
	ehs::Str_8 cuName = compileUnitPath.Size() ? FileNameOnly(compileUnitPath) : ehs::Str_8("unknown.actx");
	ehs::Str_8 cuDir = compileUnitPath.Size() ? DirNameOnly(compileUnitPath) : ehs::Str_8(".");
	ehs::UInt_32 nameOff = AddString(out.str, cuName);
	ehs::UInt_32 compDirOff = AddString(out.str, cuDir);

	ehs::Array<ehs::UInt_32> fnNameOffs;
	for (ehs::UInt_64 i = 0; i < functions.Size(); ++i)
		fnNameOffs.Push(AddString(out.str, functions[i].name));

	ehs::Array<ehs::Array<ehs::UInt_32>> localNameOffs;
	for (ehs::UInt_64 fi = 0; fi < functions.Size(); ++fi)
	{
		ehs::Array<ehs::UInt_32> offs;
		for (ehs::UInt_64 li = 0; li < functions[fi].locals.Size(); ++li)
			offs.Push(AddString(out.str, functions[fi].locals[li].name));
		localNameOffs.Push((ehs::Array<ehs::UInt_32> &&)offs);
	}

	ehs::Array<ehs::UInt_32> structNameOffs;
	ehs::Array<ehs::Array<ehs::UInt_32>> memberNameOffs;
	for (ehs::UInt_64 ti = 0; ti < types.Size(); ++ti)
	{
		structNameOffs.Push(AddString(out.str, types[ti].name));
		ehs::Array<ehs::UInt_32> offs;
		for (ehs::UInt_64 mi = 0; mi < types[ti].members.Size(); ++mi)
			offs.Push(AddString(out.str, types[ti].members[mi].name));
		memberNameOffs.Push((ehs::Array<ehs::UInt_32> &&)offs);
	}

	ehs::Array<ehs::Str_8> typeNames;
	ehs::Array<ehs::UInt_16> typeSizes;
	ehs::Array<ehs::UInt_8> typeEnc;
	ehs::Array<ehs::UInt_32> typeNameStrOff;

	/* Size and element size of each array type; both 0 for the others. */
	ehs::Array<ehs::UInt_32> arrayBytes;
	ehs::Array<ehs::UInt_32> arrayElemBytes;
	ehs::Array<ehs::UInt_8> pointerTypes;

	auto findOrAddType = [&](const ehs::Str_8 &tn, ehs::UInt_32 sz) -> ehs::UInt_32
	{
		ehs::Str_8 key = tn.Size() ? tn : ehs::Str_8("UInt_64");
		ehs::UInt_16 want = BaseTypeSize(key, sz);
		for (ehs::UInt_64 i = 0; i < typeNames.Size(); ++i)
			if (typeNames[i] == key && typeSizes[i] == want)
				return (ehs::UInt_32)(i + 1);
		typeNames.Push(key);
		typeSizes.Push(want);
		typeEnc.Push(BaseTypeEncoding(key));
		typeNameStrOff.Push(AddString(out.str, key));
		arrayBytes.Push(0);
		arrayElemBytes.Push(0);
		pointerTypes.Push(0);
		return (ehs::UInt_32)typeNames.Size();
	};

	auto findOrAddPointer = [&](const ehs::Str_8 &key)
	{
		ehs::Str_8 pointee = key;
		while (pointee.Size() && pointee[pointee.Size() - 1] == '*')
			pointee = ehs::Str_8(&pointee[0], pointee.Size() - 1);
		if (!pointee.Size())
			pointee = "UInt_8";
		if (!FindStructType(types, pointee) && !TypeNameIsPointer(pointee) && !TypeNameIsArray(pointee))
			findOrAddType(pointee, BaseTypeSize(pointee, 8));
		const ehs::UInt_32 at = findOrAddType(key, 8) - 1;
		pointerTypes[at] = 1;
	};

	auto findOrAddValueType = [&](const ehs::Str_8 &tn, ehs::UInt_32 sz)
	{
		ehs::Str_8 key = tn.Size() ? tn : ehs::Str_8("UInt_64");
		if (!TypeNameIsPointer(key) && !TypeNameIsArray(key) && FindStructType(types, key))
			return;
		if (TypeNameIsPointer(key) && !TypeNameIsArray(key))
		{
			findOrAddPointer(key);
			return;
		}
		if (!TypeNameIsArray(key))
		{
			findOrAddType(key, sz);
			return;
		}
		ehs::UInt_64 count = 0;
		const ehs::Str_8 elem = ArrayElementType(key, count);
		const DebugType *elemStruct = TypeNameIsPointer(elem) ? nullptr : FindStructType(types, elem);
		const ehs::UInt_32 elemSize = elemStruct ? elemStruct->size :
			BaseTypeSize(elem, count ? sz / (ehs::UInt_32)count : 1);
		if (TypeNameIsPointer(elem))
			findOrAddPointer(elem);
		else if (!elemStruct)
			findOrAddType(elem, elemSize);
		const ehs::UInt_32 at = findOrAddType(key, sz) - 1;
		arrayBytes[at] = count ? (ehs::UInt_32)count * elemSize : sz;
		arrayElemBytes[at] = elemSize ? elemSize : 1;
	};

	for (ehs::UInt_64 fi = 0; fi < functions.Size(); ++fi)
		for (ehs::UInt_64 li = 0; li < functions[fi].locals.Size(); ++li)
			findOrAddValueType(functions[fi].locals[li].typeName, functions[fi].locals[li].size);
	for (ehs::UInt_64 ti = 0; ti < types.Size(); ++ti)
		for (ehs::UInt_64 mi = 0; mi < types[ti].members.Size(); ++mi)
			findOrAddValueType(types[ti].members[mi].typeName, types[ti].members[mi].size);
	if (!typeNames.Size())
		findOrAddType("UInt_64", 8);

	// .debug_abbrev
	AppendUleb(out.abbrev, 1);
	AppendUleb(out.abbrev, 0x11);
	AppendByte(out.abbrev, 1);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x25); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x13); AppendUleb(out.abbrev, 0x05); // language data2
	AppendUleb(out.abbrev, 0x1b); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x11); AppendUleb(out.abbrev, 0x01);
	AppendUleb(out.abbrev, 0x12); AppendUleb(out.abbrev, 0x07);
	AppendUleb(out.abbrev, 0x10); AppendUleb(out.abbrev, 0x17);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	// Abbrev 2: subprogram with children (locals/params)
	AppendUleb(out.abbrev, 2);
	AppendUleb(out.abbrev, 0x2e);
	AppendByte(out.abbrev, 1);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x3a); AppendUleb(out.abbrev, 0x0b);
	AppendUleb(out.abbrev, 0x3b); AppendUleb(out.abbrev, 0x0b);
	AppendUleb(out.abbrev, 0x11); AppendUleb(out.abbrev, 0x01);
	AppendUleb(out.abbrev, 0x12); AppendUleb(out.abbrev, 0x07);
	AppendUleb(out.abbrev, 0x40); AppendUleb(out.abbrev, 0x18);
	AppendUleb(out.abbrev, 0x3f); AppendUleb(out.abbrev, 0x19);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	// Abbrev 6: subprogram without children
	AppendUleb(out.abbrev, 6);
	AppendUleb(out.abbrev, 0x2e);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x3a); AppendUleb(out.abbrev, 0x0b);
	AppendUleb(out.abbrev, 0x3b); AppendUleb(out.abbrev, 0x0b);
	AppendUleb(out.abbrev, 0x11); AppendUleb(out.abbrev, 0x01);
	AppendUleb(out.abbrev, 0x12); AppendUleb(out.abbrev, 0x07);
	AppendUleb(out.abbrev, 0x40); AppendUleb(out.abbrev, 0x18);
	AppendUleb(out.abbrev, 0x3f); AppendUleb(out.abbrev, 0x19);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	AppendUleb(out.abbrev, 3);
	AppendUleb(out.abbrev, 0x34);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x49); AppendUleb(out.abbrev, 0x13);
	AppendUleb(out.abbrev, 0x02); AppendUleb(out.abbrev, 0x18);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	AppendUleb(out.abbrev, 4);
	AppendUleb(out.abbrev, 0x05);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x49); AppendUleb(out.abbrev, 0x13);
	AppendUleb(out.abbrev, 0x02); AppendUleb(out.abbrev, 0x18);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	AppendUleb(out.abbrev, 5);
	AppendUleb(out.abbrev, 0x24);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x0b); AppendUleb(out.abbrev, 0x05); // byte_size data2 (arrays can exceed 255)
	AppendUleb(out.abbrev, 0x3e); AppendUleb(out.abbrev, 0x0b);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	// Abbrev 7: structure_type with member children
	AppendUleb(out.abbrev, 7);
	AppendUleb(out.abbrev, 0x13);
	AppendByte(out.abbrev, 1);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x0b); AppendUleb(out.abbrev, 0x05);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	// Abbrev 8: member
	AppendUleb(out.abbrev, 8);
	AppendUleb(out.abbrev, 0x0d);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x49); AppendUleb(out.abbrev, 0x13);
	AppendUleb(out.abbrev, 0x38); AppendUleb(out.abbrev, 0x0f); // data_member_location udata
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	// abbrev 6 defined above (leaf subprogram)

	/* DW_TAG_array_type with its name and total size, then DW_TAG_subrange_type */
	AppendUleb(out.abbrev, 9);
	AppendUleb(out.abbrev, 0x01);
	AppendByte(out.abbrev, 1);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x49); AppendUleb(out.abbrev, 0x13);
	AppendUleb(out.abbrev, 0x0b); AppendUleb(out.abbrev, 0x0f); // byte_size udata
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	AppendUleb(out.abbrev, 10);
	AppendUleb(out.abbrev, 0x21);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x22); AppendUleb(out.abbrev, 0x0b); // lower_bound data1
	AppendUleb(out.abbrev, 0x37); AppendUleb(out.abbrev, 0x0f); // count udata
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	/* DW_TAG_pointer_type */
	AppendUleb(out.abbrev, 11);
	AppendUleb(out.abbrev, 0x0f);
	AppendByte(out.abbrev, 0);
	AppendUleb(out.abbrev, 0x03); AppendUleb(out.abbrev, 0x0e);
	AppendUleb(out.abbrev, 0x49); AppendUleb(out.abbrev, 0x13);
	AppendUleb(out.abbrev, 0x0b); AppendUleb(out.abbrev, 0x0b);
	AppendUleb(out.abbrev, 0); AppendUleb(out.abbrev, 0);

	AppendUleb(out.abbrev, 0);

	// .debug_line (DWARF 4)
	{
		ehs::Vector<ehs::Byte> headerBody;
		AppendByte(headerBody, 1); // minimum_instruction_length
		AppendByte(headerBody, 1); // maximum_operations_per_instruction (DWARF 4+)
		AppendByte(headerBody, 1); // default_is_stmt
		AppendByte(headerBody, (ehs::UInt_8)(ehs::SInt_8)(-5)); // line_base
		AppendByte(headerBody, 14); // line_range
		AppendByte(headerBody, 13); // opcode_base
		static const ehs::UInt_8 stdLens[] = {0, 1, 1, 1, 1, 0, 0, 0, 1, 0, 0, 1};
		AppendBytes(headerBody, stdLens, sizeof(stdLens));

		/* include_directories — one entry per unique parent dir of registered files. */
		ehs::Array<ehs::Str_8> dirs;
		ehs::Array<ehs::UInt_32> fileDirIndex;
		auto addDir = [&](const ehs::Str_8 &dir) -> ehs::UInt_32
		{
			ehs::Str_8 d = dir.Size() ? dir : ehs::Str_8(".");
			for (ehs::UInt_64 di = 0; di < dirs.Size(); ++di)
				if (dirs[di] == d)
					return (ehs::UInt_32)(di + 1);
			dirs.Push((ehs::Str_8 &&)d);
			return (ehs::UInt_32)dirs.Size();
		};
		if (!files.Size())
		{
			addDir(cuDir);
			fileDirIndex.Push(1);
		}
		else
		{
			for (ehs::UInt_64 i = 0; i < files.Size(); ++i)
				fileDirIndex.Push(addDir(DirNameOnly(files[i])));
		}
		for (ehs::UInt_64 di = 0; di < dirs.Size(); ++di)
			AppendCString(headerBody, dirs[di]);
		AppendByte(headerBody, 0);

		if (!files.Size())
		{
			AppendCString(headerBody, cuName);
			AppendUleb(headerBody, 1);
			AppendUleb(headerBody, 0);
			AppendUleb(headerBody, 0);
		}
		else
		{
			for (ehs::UInt_64 i = 0; i < files.Size(); ++i)
			{
				AppendCString(headerBody, FileNameOnly(files[i]));
				AppendUleb(headerBody, fileDirIndex[i]);
				AppendUleb(headerBody, 0);
				AppendUleb(headerBody, 0);
			}
		}
		AppendByte(headerBody, 0);

		ehs::Vector<ehs::Byte> ops;
		ehs::UInt_32 curLine = 1;
		ehs::UInt_32 curFile = 1;

		for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
		{
			const DebugLineEntry &e = lines[i];
			AppendByte(ops, 0);
			AppendUleb(ops, 9);
			AppendByte(ops, 2);
			AppendU64(ops, textVA + e.address);

			if (e.fileIndex != curFile)
			{
				AppendByte(ops, 4);
				AppendUleb(ops, e.fileIndex);
				curFile = e.fileIndex;
			}

			ehs::SInt_64 lineDelta = (ehs::SInt_64)e.line - (ehs::SInt_64)curLine;
			if (lineDelta)
			{
				AppendByte(ops, 3);
				AppendSleb(ops, lineDelta);
				curLine = e.line;
			}

			AppendByte(ops, 1);
		}

		ehs::UInt_64 endAddr = textVA;
		for (ehs::UInt_64 i = 0; i < functions.Size(); ++i)
			if (textVA + functions[i].highPc > endAddr)
				endAddr = textVA + functions[i].highPc;
		if (lines.Size() && textVA + lines[lines.Size() - 1].address + 1 > endAddr)
			endAddr = textVA + lines[lines.Size() - 1].address + 1;

		AppendByte(ops, 0);
		AppendUleb(ops, 9);
		AppendByte(ops, 2);
		AppendU64(ops, endAddr);
		AppendByte(ops, 0);
		AppendUleb(ops, 1);
		AppendByte(ops, 1);

		ehs::UInt_32 headerLength = (ehs::UInt_32)headerBody.Size();
		ehs::UInt_32 unitLength = 2 + 4 + headerLength + (ehs::UInt_32)ops.Size();
		AppendU32(out.line, unitLength);
		AppendU16(out.line, 4);
		AppendU32(out.line, headerLength);
		AppendBytes(out.line, headerBody.Size() ? &headerBody[0] : nullptr, headerBody.Size());
		AppendBytes(out.line, ops.Size() ? &ops[0] : nullptr, ops.Size());
	}

	// .debug_info
	ehs::Vector<ehs::Byte> infoBody;
	ehs::UInt_64 cuHighLen = 0;
	for (ehs::UInt_64 i = 0; i < functions.Size(); ++i)
		if (functions[i].highPc > cuHighLen)
			cuHighLen = functions[i].highPc;
	if (!cuHighLen && lines.Size())
		cuHighLen = lines[lines.Size() - 1].address + 1;

	const ehs::UInt_32 infoHeaderSize = 11;

	AppendUleb(infoBody, 1);
	AppendU32(infoBody, nameOff);
	AppendU32(infoBody, producerOff);
	AppendU16(infoBody, 0x8001); // DW_LANG_lo_user + 1 (Arctyx)
	AppendU32(infoBody, compDirOff);
	AppendU64(infoBody, textVA);
	AppendU64(infoBody, cuHighLen);
	AppendU32(infoBody, 0);

	ehs::Array<ehs::UInt_32> typeDieOff;
	ehs::Array<ehs::UInt_64> arrayElemRefAt;
	ehs::Array<ehs::UInt_64> pointerRefAt;
	for (ehs::UInt_64 i = 0; i < typeNames.Size(); ++i)
	{
		typeDieOff.Push(infoHeaderSize + (ehs::UInt_32)infoBody.Size());
		if (pointerTypes[i])
		{
			AppendUleb(infoBody, 11);
			AppendU32(infoBody, typeNameStrOff[i]);
			pointerRefAt.Push(infoBody.Size());
			AppendU32(infoBody, 0);
			AppendByte(infoBody, 8);
			continue;
		}
		if (arrayElemBytes[i])
		{
			AppendUleb(infoBody, 9);
			AppendU32(infoBody, typeNameStrOff[i]);
			arrayElemRefAt.Push(infoBody.Size());
			AppendU32(infoBody, 0); // patched once the struct offsets are known
			AppendUleb(infoBody, arrayBytes[i]);
			AppendUleb(infoBody, 10);
			AppendByte(infoBody, 0);
			AppendUleb(infoBody, arrayBytes[i] / arrayElemBytes[i]);
			AppendUleb(infoBody, 0);
			continue;
		}
		AppendUleb(infoBody, 5);
		AppendU32(infoBody, typeNameStrOff[i]);
		AppendU16(infoBody, typeSizes[i]);
		AppendByte(infoBody, typeEnc[i]);
	}

	auto emitStructDies = [&](ehs::Vector<ehs::Byte> &dst, ehs::Array<ehs::UInt_32> *offsOut)
	{
		for (ehs::UInt_64 ti = 0; ti < types.Size(); ++ti)
		{
			if (!types[ti].isStruct)
				continue;
			if (offsOut)
				offsOut->Push(infoHeaderSize + (ehs::UInt_32)infoBody.Size() + (ehs::UInt_32)dst.Size());
			AppendUleb(dst, 7);
			AppendU32(dst, structNameOffs[ti]);
			ehs::UInt_16 sz = (ehs::UInt_16)(types[ti].size > 65535u ? 65535u : types[ti].size);
			if (!sz)
				sz = 8;
			AppendU16(dst, sz);
			for (ehs::UInt_64 mi = 0; mi < types[ti].members.Size(); ++mi)
			{
				const DebugMember &mem = types[ti].members[mi];
				AppendUleb(dst, 8);
				AppendU32(dst, memberNameOffs[ti][mi]);
				AppendU32(dst, 0); // patched after struct offsets are known when dst is infoBody
				AppendUleb(dst, mem.offset);
			}
			AppendUleb(dst, 0);
		}
	};

	ehs::Vector<ehs::Byte> structProbe;
	ehs::Array<ehs::UInt_32> structDieOff;
	emitStructDies(structProbe, &structDieOff);

	auto typeRefFor = [&](const ehs::Str_8 &tn, ehs::UInt_32 sz) -> ehs::UInt_32
	{
		ehs::Str_8 key = tn.Size() ? tn : ehs::Str_8("UInt_64");
		if (!TypeNameIsPointer(key) && !TypeNameIsArray(key))
		{
			ehs::UInt_64 si = 0;
			for (ehs::UInt_64 i = 0; i < types.Size(); ++i)
			{
				if (!types[i].isStruct)
					continue;
				if (types[i].name == key)
					return structDieOff[si];
				++si;
			}
		}
		ehs::UInt_16 want = BaseTypeSize(key, sz);
		for (ehs::UInt_64 i = 0; i < typeNames.Size(); ++i)
			if (typeNames[i] == key && typeSizes[i] == want)
				return typeDieOff[i];
		return typeDieOff[0];
	};

	for (ehs::UInt_64 i = 0, a = 0; i < typeNames.Size(); ++i)
	{
		if (!arrayElemBytes[i])
			continue;
		ehs::UInt_64 count = 0;
		const ehs::UInt_32 ref = typeRefFor(ArrayElementType(typeNames[i], count), arrayElemBytes[i]);
		for (ehs::UInt_64 b = 0; b < 4; ++b)
			infoBody[arrayElemRefAt[a] + b] = (ehs::Byte)((ref >> (8 * b)) & 0xFF);
		++a;
	}
	for (ehs::UInt_64 i = 0, p = 0; i < typeNames.Size(); ++i)
	{
		if (!pointerTypes[i])
			continue;
		ehs::Str_8 pointee = typeNames[i];
		while (pointee.Size() && pointee[pointee.Size() - 1] == '*')
			pointee = ehs::Str_8(&pointee[0], pointee.Size() - 1);
		if (!pointee.Size())
			pointee = "UInt_8";
		const ehs::UInt_32 ref = typeRefFor(pointee, BaseTypeSize(pointee, 8));
		for (ehs::UInt_64 b = 0; b < 4; ++b)
			infoBody[pointerRefAt[p] + b] = (ehs::Byte)((ref >> (8 * b)) & 0xFF);
		++p;
	}

	for (ehs::UInt_64 ti = 0; ti < types.Size(); ++ti)
	{
		if (!types[ti].isStruct)
			continue;
		AppendUleb(infoBody, 7);
		AppendU32(infoBody, structNameOffs[ti]);
		ehs::UInt_16 sz = (ehs::UInt_16)(types[ti].size > 65535u ? 65535u : types[ti].size);
		if (!sz)
			sz = 8;
		AppendU16(infoBody, sz);
		for (ehs::UInt_64 mi = 0; mi < types[ti].members.Size(); ++mi)
		{
			const DebugMember &mem = types[ti].members[mi];
			AppendUleb(infoBody, 8);
			AppendU32(infoBody, memberNameOffs[ti][mi]);
			AppendU32(infoBody, typeRefFor(mem.typeName, mem.size));
			AppendUleb(infoBody, mem.offset);
		}
		AppendUleb(infoBody, 0);
	}

	for (ehs::UInt_64 fi = 0; fi < functions.Size(); ++fi)
	{
		const DebugFunction &fn = functions[fi];
		AppendUleb(infoBody, fn.locals.Size() ? 2 : 6);
		AppendU32(infoBody, fnNameOffs[fi]);
		AppendByte(infoBody, (ehs::UInt_8)(fn.declFile ? fn.declFile : 1));
		AppendByte(infoBody, (ehs::UInt_8)(fn.declLine > 255 ? 255 : (fn.declLine ? fn.declLine : 1)));
		AppendU64(infoBody, textVA + fn.lowPc);
		AppendU64(infoBody, fn.highPc > fn.lowPc ? fn.highPc - fn.lowPc : 0);

		AppendUleb(infoBody, 1);
		AppendByte(infoBody, aarch64 ? 0x6D : 0x56); // DW_OP_reg29 x29 or DW_OP_reg6 rbp

		for (ehs::UInt_64 li = 0; li < fn.locals.Size(); ++li)
		{
			const DebugLocal &loc = fn.locals[li];
			AppendUleb(infoBody, loc.isParam ? 4 : 3);
			AppendU32(infoBody, localNameOffs[fi][li]);
			AppendU32(infoBody, typeRefFor(loc.typeName, loc.size));

			ehs::Vector<ehs::Byte> expr;
			AppendByte(expr, 0x91);
			AppendSleb(expr, loc.rbpOffset);
			AppendUleb(infoBody, expr.Size());
			AppendBytes(infoBody, &expr[0], expr.Size());
		}

		if (fn.locals.Size())
			AppendUleb(infoBody, 0);
	}

	AppendUleb(infoBody, 0);

	ehs::UInt_32 infoUnitLen = 2 + 4 + 1 + (ehs::UInt_32)infoBody.Size();
	AppendU32(out.info, infoUnitLen);
	AppendU16(out.info, 4);
	AppendU32(out.info, 0);
	AppendByte(out.info, 8);
	AppendBytes(out.info, infoBody.Size() ? &infoBody[0] : nullptr, infoBody.Size());

	return out;
}
