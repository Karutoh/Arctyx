#include "arctyxLang/ArctyxCompiler.h"
#include "arctyxLang/EmitArch.h"

#include "arctyx/compiler/Target.h"

#include <ehs/io/Console.h>
#include <ehs/io/File.h>

#include "arctyx/compiler/Scope.h"
#include "arctyx/linker/ArctyxLib.h"
#include "arctyx/linker/Linker.h"

#include <cstdlib>
#include <cstring>
#include <string>
#include <unordered_map>

static Compiler *g_errCompiler = nullptr;
static ehs::UInt_64 g_errLine = 0;
static bool g_errLineSet = false;

void SetErrorCompiler(Compiler *compiler)
{
	g_errCompiler = compiler;
	g_errLineSet = false;
}

void SetErrorLine(ehs::UInt_64 lineIndex)
{
	g_errLine = lineIndex;
	g_errLineSet = true;
}

void ClearErrorLine()
{
	g_errLineSet = false;
}

ehs::Str_8 ErrorLocationPrefix()
{
	if (!g_errCompiler || !g_errLineSet)
		return {};

	ehs::UInt_32 fileIndex = 0;
	ehs::UInt_32 origLine = 0;
	if (!g_errCompiler->GetDebugInfo().ResolveConcatLine((ehs::UInt_32)(g_errLine + 1), fileIndex, origLine) || !origLine)
		return {};

	ehs::Str_8 path = g_errCompiler->GetDebugInfo().GetFilePath(fileIndex);
	if (!path.Size())
		return {};
	return path + ":" + ehs::Str_8::FromNum(origLine) + ": ";
}

void LangErr(const ehs::Str_8 &msg)
{
	if (g_errCompiler)
		g_errCompiler->SetFailed();
	EHS_LOG(ehs::LogType::ERR, 0, ErrorLocationPrefix() + msg);
}

void LangErrAt(const ehs::Str_8 &filePath, ehs::UInt_32 line, const ehs::Str_8 &msg)
{
	if (g_errCompiler)
		g_errCompiler->SetFailed();
	if (filePath.Size() && line)
		EHS_LOG(ehs::LogType::ERR, 0, filePath + ":" + ehs::Str_8::FromNum(line) + ": " + msg);
	else if (filePath.Size())
		EHS_LOG(ehs::LogType::ERR, 0, filePath + ": " + msg);
	else
		EHS_LOG(ehs::LogType::ERR, 0, msg);
}

ehs::UInt_64 ParseLiteral(const Token &token, bool &ok);
ehs::UInt_64 ConvertConstBits(const Language *lang, const Token &tok, bool neg, const ehs::Str_8 &destType);
ehs::UInt_64 FindBodyEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 startLine);
bool SymbolNameMatches(const ehs::Str_8 &full, const ehs::Str_8 &name);
bool IsOwnMemberOf(const ehs::Str_8 &memberFullName, const ehs::Str_8 &typeName);
bool CheckSymbolAccess(Compiler *compiler, Symbol *sym);
ehs::Array<Token> StripDeclMods(const ehs::Array<Token> &line);
ehs::Str_8 ChooseFunctionOverloadName(Compiler *compiler, const ehs::Str_8 &base,
	const ehs::Array<SymbolParam> &params);
bool ResolveVirtMethod(Compiler *compiler, const ehs::Str_8 &fullName, const ehs::Str_8 &method,
	const ehs::Array<SymbolParam> &params, bool declaredVirt, bool &outVirt);
ehs::Str_8 ClassOwnerOf(Compiler *compiler, const ehs::Str_8 &fullName);
ehs::Str_8 StripOverloadSuffix(const ehs::Str_8 &name);
ehs::Str_8 CallableShortName(const ehs::Str_8 &full);
bool FunctionVisibleUnscoped(Compiler *compiler, const ehs::Str_8 &fullName);
Symbol *FindGlobalVariable(Compiler *compiler, const ehs::Str_8 &name);
bool NamespaceVisibleUnscoped(const ehs::Str_8 &fnNs);
ehs::Str_8 CallableNamespaceOf(const ehs::Str_8 &fullName);
Symbol *FindClassByName(Compiler *compiler, const ehs::Str_8 &typeName);
bool CtorBelongsToClass(Compiler *compiler, Symbol *sym, const ehs::Str_8 &className);
ehs::UInt_64 MemberArrayCount(Compiler *compiler, const ehs::Array<Token> &decl);
static bool MemberIsPointer(Compiler *compiler, const Language *lang, Symbol *member);
bool GlobalIsClassObject(Compiler *compiler, Symbol *global);
bool EmitLoadGlobalToRax(Compiler *compiler, Section *text, Symbol *global);
bool EmitLoadGlobalAddrToRax(Compiler *compiler, Section *text, Symbol *global);

ehs::Str_8 DirectoryOf(const ehs::Str_8 &path)
{
	ehs::UInt_64 slash = 0;
	bool found = false;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
	{
		if (path[i] == '/' || path[i] == '\\')
		{
			slash = i;
			found = true;
		}
	}

	if (!found)
		return {};

	return ehs::Str_8(&path[0], slash + 1);
}

bool IsAbsolutePath(const ehs::Str_8 &path)
{
	if (!path.Size())
		return false;

	if (path[0] == '/' || path[0] == '\\')
		return true;

	if (path.Size() >= 3)
	{
		char drive = path[0];
		bool letter = (drive >= 'A' && drive <= 'Z') || (drive >= 'a' && drive <= 'z');
		if (letter && path[1] == ':' && (path[2] == '/' || path[2] == '\\'))
			return true;
	}

	return false;
}

bool HasArclibExtension(const ehs::Str_8 &path)
{
	if (path.Size() < 7)
		return false;

	ehs::Str_8 tail(&path[path.Size() - 7], 7);
	return tail.GetLower() == ".arclib";
}

ehs::Str_8 ResolveIncludePath(const ehs::Str_8 &fromFile, const ehs::Str_8 &includePath)
{
	ehs::Str_8 path = includePath;
	if (!Target::HasSourceExtension(path))
		path += ".actx";

	if (IsAbsolutePath(path))
		return path;

	ehs::Str_8 dir = DirectoryOf(fromFile);
	return dir + path;
}

bool LoadLibraryPath(Compiler *compiler, const ehs::Str_8 &libraryPath, const ehs::Str_8 &errFile, ehs::UInt_64 errLine);

ehs::Str_8 ResolveLibraryPath(const ehs::Str_8 &fromFile, const ehs::Str_8 &libraryPath)
{
	ehs::Str_8 path = libraryPath;
	ehs::Str_8 lower = path.GetLower();
	bool shared = false;
	if (lower.Size() >= 3)
	{
		ehs::Str_8 so(&lower[lower.Size() - 3], 3);
		shared = so == ".so";
	}
	if (!shared && lower.Size() >= 4)
	{
		ehs::Str_8 dll(&lower[lower.Size() - 4], 4);
		shared = dll == ".dll";
	}
	if (!shared && lower.Size() >= 6)
	{
		ehs::Str_8 dylib(&lower[lower.Size() - 6], 6);
		shared = dylib == ".dylib";
	}
	if (!shared && !HasArclibExtension(path))
		path += ".arclib";

	if (IsAbsolutePath(path))
		return path;

	ehs::Str_8 dir = DirectoryOf(fromFile);
	return dir + path;
}

bool MatchDirective(const ehs::Str_8 &line, ehs::UInt_64 trim, const ehs::Str_8 &directive)
{
	if (line.Size() < trim + directive.Size())
		return false;

	for (ehs::UInt_64 c = 0; c < directive.Size(); ++c)
		if (line[trim + c] != directive[c])
			return false;

	ehs::UInt_64 after = trim + directive.Size();
	if (after < line.Size() && ((line[after] >= 'A' && line[after] <= 'Z') ||
		(line[after] >= 'a' && line[after] <= 'z') || (line[after] >= '0' && line[after] <= '9') ||
		line[after] == '_'))
		return false;

	return true;
}

bool ParseDirectivePath(const ehs::Str_8 &line, ehs::UInt_64 trim, const ehs::Str_8 &directive,
	const ehs::Str_8 &filePath, ehs::UInt_32 origLine, ehs::Str_8 &outPath)
{
	ehs::UInt_64 q0 = trim + directive.Size();
	while (q0 < line.Size() && (line[q0] == ' ' || line[q0] == '\t'))
		++q0;

	if (q0 >= line.Size() || line[q0] != '"')
	{
		LangErrAt(filePath, origLine, "Invalid " + directive + ".");
		return false;
	}

	++q0;
	ehs::UInt_64 q1 = q0;
	while (q1 < line.Size() && line[q1] != '"')
		++q1;

	if (q1 >= line.Size())
	{
		LangErrAt(filePath, origLine, "Unterminated " + directive + " path.");
		return false;
	}

	outPath = ehs::Str_8(&line[q0], q1 - q0);
	return true;
}

class SourceBuf
{
	ehs::Array<ehs::Char_8> data;

public:
	void Append(const ehs::Char_8 *s, ehs::UInt_64 n)
	{
		if (!n)
			return;
		data.Push(s, n);
	}

	void Append(const ehs::Str_8 &s)
	{
		if (s.Size())
			data.Push(&s[0], s.Size());
	}

	void Append(const char *s)
	{
		ehs::UInt_64 n = 0;
		while (s[n])
			++n;
		Append(s, n);
	}

	ehs::UInt_64 Size() const
	{
		return data.Size();
	}

	ehs::Str_8 Finish() const
	{
		if (!data.Size())
			return {};
		return ehs::Str_8(&data[0], data.Size());
	}
};

bool AppendSelectedSource(Compiler *compiler, const ehs::Str_8 &requestedPath, SourceBuf &out);
bool AppendOneSource(Compiler *compiler, const ehs::Str_8 &path, SourceBuf &out);

bool LineEmitsTokens(const ehs::Str_8 &line, bool &inBlockComment)
{
	bool emitted = false;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		const ehs::Char_8 c = line[i];
		if (inBlockComment)
		{
			if (c == '*' && i + 1 < line.Size() && line[i + 1] == '/')
			{
				inBlockComment = false;
				++i;
			}
			continue;
		}
		if (c == ' ' || c == '\t' || c == '\r')
			continue;
		if (c == '/' && i + 1 < line.Size() && line[i + 1] == '/')
			break;
		if (c == '/' && i + 1 < line.Size() && line[i + 1] == '*')
		{
			inBlockComment = true;
			++i;
			continue;
		}
		if (c == '"')
		{
			emitted = true;
			++i;
			while (i < line.Size() && line[i] != '"')
			{
				if (line[i] == '\\' && i + 1 < line.Size())
					++i;
				++i;
			}
			continue;
		}
		if (c == '\'')
		{
			emitted = true;
			++i;
			if (i < line.Size() && line[i] == '\\' && i + 1 < line.Size())
				++i;
			if (i < line.Size())
				++i;
			continue;
		}
		emitted = true;
	}
	return emitted;
}

/* Expand #Include into out. Maps each emitted line to filePath:origLine for DWARF. */
bool AppendIncludes(Compiler *compiler, const ehs::Str_8 &filePath, const ehs::Str_8 &code, SourceBuf &out)
{
	if (!compiler->AddIncluded(filePath))
		return true;

	const ehs::UInt_32 fileIndex = compiler->GetDebugInfo().AddFile(filePath);
	ehs::UInt_32 origLine = 0;
	ehs::UInt_64 lineStart = 0;
	bool inBlockComment = false;

	for (ehs::UInt_64 i = 0; i <= code.Size(); ++i)
	{
		if (i < code.Size() && code[i] != '\n')
			continue;

		++origLine;
		ehs::Str_8 line(&code[lineStart], i - lineStart);

		ehs::UInt_64 trim = 0;
		while (trim < line.Size() && (line[trim] == ' ' || line[trim] == '\t'))
			++trim;

		const ehs::Str_8 includeDir = "#Include";
		const ehs::Str_8 oldIncludeDir = "#include";
		const ehs::Str_8 libraryDir = "#library";

		if (MatchDirective(line, trim, libraryDir))
		{
			LangErrAt(filePath, origLine, "#library was removed; pass the library on the command line or list library= in the project file.");
			return false;
		}
		else if (MatchDirective(line, trim, oldIncludeDir))
		{
			LangErrAt(filePath, origLine, "Use #Include.");
			return false;
		}
		else if (MatchDirective(line, trim, includeDir))
		{
			ehs::Str_8 includeName;
			if (!ParseDirectivePath(line, trim, includeDir, filePath, origLine, includeName))
				return false;

			ehs::Str_8 includePath = ResolveIncludePath(filePath, includeName);
			if (!AppendSelectedSource(compiler, includePath, out))
				return false;
		}
		else
		{
			/* Tokenizer collapses consecutive EOLs. Blank lines, line comments,
			   and block-comment-only lines become a single EOL. Mirror that in
			   sourceMap or later line numbers shift. */
			if (LineEmitsTokens(line, inBlockComment))
				compiler->GetDebugInfo().MapConcatLine(fileIndex, origLine);
			out.Append(line);
			out.Append("\n");
		}

		lineStart = i + 1;
	}

	return true;
}

bool LoadLibraryPath(Compiler *compiler, const ehs::Str_8 &libraryPath, const ehs::Str_8 &errFile, ehs::UInt_64 errLine)
{
	TargetOS libOs = Target::DetectFromPath(libraryPath);
	if (!Target::RequireTargetMatch(libOs, compiler->GetTargetOS(), libraryPath))
		return false;

	if (compiler->HasIncluded(libraryPath))
		return true;

	compiler->AddIncluded(libraryPath);
	ehs::Console::Write_8("  Loading library " + libraryPath + "...");

	ehs::Str_8 lower = libraryPath.GetLower();
	bool sharedLib = false;
	if (lower.Size() >= 3 && ehs::Str_8(&lower[lower.Size() - 3], 3) == ".so")
		sharedLib = true;
	if (lower.Size() >= 4 && ehs::Str_8(&lower[lower.Size() - 4], 4) == ".dll")
		sharedLib = true;
	if (lower.Size() >= 6 && ehs::Str_8(&lower[lower.Size() - 6], 6) == ".dylib")
		sharedLib = true;

	ArctyxLib lib;
	if (sharedLib)
	{
		if (!Linker::ReadSharedMetadata(libraryPath, lib))
		{
			LangErrAt(errFile, errLine, "Could not read shared library \"" + libraryPath + "\".");
			return false;
		}
		ehs::Str_8 soname = libraryPath;
		for (ehs::UInt_64 s = 0; s < libraryPath.Size(); ++s)
			if (libraryPath[s] == '/' || libraryPath[s] == '\\')
				soname = ehs::Str_8(&libraryPath[s + 1], libraryPath.Size() - s - 1);
		compiler->AddSharedLibrary((ArctyxLib &&)lib, (ehs::Str_8 &&)soname);
	}
	else
	{
		if (!lib.ReadFile(libraryPath))
		{
			LangErrAt(errFile, errLine, "Could not open library \"" + libraryPath + "\".");
			return false;
		}
		compiler->AddLibrary((ArctyxLib &&)lib);
	}
	return true;
}

ehs::Str_8 ProcessIncludes(Compiler *compiler, const ehs::Str_8 &filePath, const ehs::Str_8 &code)
{
	SourceBuf result;
	if (!AppendIncludes(compiler, filePath, code, result))
		return {};
	return result.Finish();
}

bool ReadSourceFile(const ehs::Str_8 &path, ehs::Str_8 &code)
{
	ehs::File file(path, ehs::Mode::READ, ehs::Disposition::OPEN);
	if (!file.Size())
	{
		file.Release();
		return false;
	}
	code = file.ReadStr_8(file.Size());
	file.Release();
	return true;
}

bool AppendOneSource(Compiler *compiler, const ehs::Str_8 &path, SourceBuf &out)
{
	TargetOS srcOs = Target::DetectFromPath(path);
	if (!Target::RequireTargetMatch(srcOs, compiler->GetTargetOS(), path))
		return false;
	if (compiler->HasIncluded(path))
		return true;

	ehs::Console::Write_8("  Including " + path + "...");
	ehs::Str_8 code;
	if (!ReadSourceFile(path, code))
	{
		LangErrAt(path, 0, "Could not open include \"" + path + "\".");
		return false;
	}
	return AppendIncludes(compiler, path, code, out);
}

/* Tagged file first, then the untagged base for symbols the tagged file did not define. */
bool AppendSelectedSource(Compiler *compiler, const ehs::Str_8 &requestedPath, SourceBuf &out)
{
	ehs::Str_8 archName = compiler->GetArchitecture() ? compiler->GetArchitecture()->GetName() : ehs::Str_8("x64");
	ehs::Str_8 selectError;
	ehs::Str_8 selectedPath = Target::SelectSource(requestedPath, archName, compiler->GetTargetOS(), selectError);
	if (!selectedPath.Size())
	{
		LangErr(selectError);
		return false;
	}
	if (!AppendOneSource(compiler, selectedPath, out))
		return false;

	ehs::Str_8 fallback = Target::FallbackSource(requestedPath, selectedPath);
	if (fallback.Size() && !AppendOneSource(compiler, fallback, out))
		return false;
	return true;
}

bool IsNumber(const ehs::Char_8* c)
{
    if (*c >= '0' && *c <= '9')
        return true;

    return false;
}

bool IsOperator(const ehs::Char_8* c)
{
    if (*c == '!' || *c == ':' || *c == '\\' || *c == '|' || *c == '^' || *c == '`' || *c == '~' || *c == '*'
        || *c == '?' || *c == '+' || (*c >= '-' && *c <= '/') || (*c >= '#' && *c <= '&') || (*c >= '<' && *c <= '@'))
        return true;

    return false;
}

bool IsAlphabet(const ehs::Char_8* c)
{
    if ((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || *c == '_')
        return true;

    return false;
}

bool IsAlphaNumeric(const ehs::Char_8 *c)
{
    if ((*c >= 'A' && *c <= 'Z') || (*c >= 'a' && *c <= 'z') || *c == '_' || (*c >= '0' && *c <= '9'))
        return true;

    return false;
}

bool IsPrimitive(const ehs::Array<Primitive> &primitives, const ehs::Str_8 &value)
{
    for (ehs::UInt_64 i = 0; i < primitives.Size(); ++i)
        if (value == primitives[i].GetName())
            return true;

    return false;
}

bool IsKeyword(const ehs::Array<ehs::Str_8> &keywords, const ehs::Str_8 &value)
{
	for (ehs::UInt_64 i = 0; i < keywords.Size(); ++i)
	{
		if (value == keywords[i])
			return true;
	}

	return false;
}

bool IsEncapsulator(const ehs::Char_8* c)
{
    switch (*c)
    {
    case '(':
        return true;
    case '{':
        return true;
    case '[':
        return true;
    case ')':
        return true;
    case '}':
        return true;
    case ']':
        return true;
    default:
        return false;
    }
}

bool IsEncapsulatorStart(const ehs::Char_8* c)
{
	switch (*c)
	{
	case '(':
		return true;
	case '{':
		return true;
	case '[':
		return true;
	default:
		return false;
	}
}

bool IsEncapsulatorEnd(const ehs::Char_8* c)
{
	switch (*c)
	{
	case ')':
		return true;
	case '}':
		return true;
	case ']':
		return true;
	default:
		return false;
	}
}

bool IsScopeEnd(const ehs::Str_8 &value)
{
	return value == "}";
}

bool IsEOL(const ehs::Array<ehs::Char_8>& eols, const ehs::Char_8* c)
{
    for (ehs::UInt_64 s = 0; s < eols.Size(); ++s)
        if (*c == eols[s])
            return true;

    return false;
}

bool IsHexDigitChar(ehs::Char_8 c)
{
	return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F');
}

bool IsNumberOrFloatChar(const ehs::Char_8 *c, const ehs::Char_8 *start)
{
	if (*c >= '0' && *c <= '9')
		return true;
	/* Hex: 0x / 0X then hex digits. Binary: 0b / 0B then 0/1. */
	if (start && c > start && start[0] == '0')
	{
		if (c == start + 1 && (*c == 'x' || *c == 'X' || *c == 'b' || *c == 'B'))
			return true;
		if (c > start + 1 && (start[1] == 'x' || start[1] == 'X') && IsHexDigitChar(*c))
			return true;
		if (c > start + 1 && (start[1] == 'b' || start[1] == 'B') && (*c == '0' || *c == '1'))
			return true;
	}
	/* Allow one decimal point for Float literals (1.5), not member access (obj.field starts with alpha). */
	if (*c == '.' && c > start)
		return true;
	return false;
}

/* ';' is an EOL delimiter globally, but inside () / [] it is a For-clause separator. */
bool IsLineBreakEOL(const ehs::Array<ehs::Char_8> &eols, const ehs::Char_8 *c, ehs::SInt_64 parenDepth)
{
	if (!IsEOL(eols, c))
		return false;
	if (*c == ';' && parenDepth > 0)
		return false;
	return true;
}

void ParseNumber(ehs::Vector<Token>& tokens, const ehs::Array<ehs::Char_8> &eols, ehs::Char_8 **start, ehs::Char_8 **i,
	ehs::SInt_64 parenDepth)
{
	const bool isBreak = IsLineBreakEOL(eols, *i, parenDepth);
	const bool isSemiInside = IsEOL(eols, *i) && **i == ';' && parenDepth > 0;
    if (const bool isSpace = **i == ' ',
		isEnd = *i != *start && !IsNumberOrFloatChar(*i, *start); isBreak || isSemiInside || isSpace || isEnd)
    {
        tokens.Push({TokenT::NUMBER, ehs::Str_8(*start, *i - *start)});

        if (isBreak)
            tokens.Push({TokenT::EOL, {*i, 1}});
        else if (isSemiInside || (!isSpace && isEnd))
        {
            *start = *i;

            return;
        }

        *start = *i + 1;
    }

    ++*i;
}

bool IsOverloadOperator(const ehs::Str_8 &op);

/* Length of the longest operator at the start of a run of operator characters. */
static ehs::UInt_64 OperatorPrefix(const ehs::Str_8 &run)
{
	if (run[0] == '.' || run[0] == '#' || run[0] == '/')
		return run.Size();
	for (ehs::UInt_64 n = run.Size() < 3 ? run.Size() : 3; n > 1; --n)
	{
		const ehs::Str_8 op(&run[0], n);
		if (op == "->" || op == "::" || IsOverloadOperator(op))
			return n;
	}
	return 1;
}

void ParseOperator(ehs::Vector<Token>& tokens, const ehs::Array<ehs::Char_8> &eols, ehs::Char_8 **start, ehs::Char_8 **i,
	ehs::SInt_64 parenDepth)
{
	const bool isBreak = IsLineBreakEOL(eols, *i, parenDepth);
	const bool isSemiInside = IsEOL(eols, *i) && **i == ';' && parenDepth > 0;
	/* Str<T>::Name must stay '>' then '::', not one '>::' operator.
	   +<T> must stay '+' then '<', not one '+<' operator. */
	bool splitBefore = false;
	if (*i != *start && **i == ':')
	{
		splitBefore = true;
		for (ehs::Char_8 *p = *start; p < *i; ++p)
		{
			if (*p != '>')
			{
				splitBefore = false;
				break;
			}
		}
	}
	if (*i != *start && **i == '<')
	{
		ehs::Str_8 sofar(*start, (ehs::UInt_64)(*i - *start));
		if (IsOverloadOperator(sofar) && sofar[0] != '<')
			splitBefore = true;
	}
    if (const bool isSpace = **i == ' ', isEnd = *i != *start && !IsOperator(*i); isBreak || isSemiInside || isSpace || isEnd || splitBefore)
    {
        if (*i - *start > 1)
        {
            ehs::Str_8 op(*start, (ehs::UInt_64)(*i - *start));
            /* `-*`, `!!` and `*>` are not operators. Take the longest operator that starts here and scan the rest again. */
            const ehs::UInt_64 known = OperatorPrefix(op);
            if (known < op.Size())
            {
                tokens.Push({known > 1 ? TokenT::COMPOUND_OPERATOR : TokenT::UNARY_OPERATOR, ehs::Str_8(&op[0], known)});
                *start = *start + known;
                *i = *start;
                return;
            }
            tokens.Push({TokenT::COMPOUND_OPERATOR, op});
        }
        else
            tokens.Push({TokenT::UNARY_OPERATOR, ehs::Str_8(*start, *i - *start)});

        if (isBreak)
            tokens.Push({TokenT::EOL, {*i, 1}});
        else if (isSemiInside || (!isSpace && (isEnd || splitBefore)))
        {
            *start = *i;

            return;
        }

        *start = *i + 1;
    }

    ++*i;
}

bool ParseText(const ehs::UInt_64 &line, ehs::Vector<Token> &tokens, const ehs::Array<ehs::Char_8> &eols,
    const ehs::Array<Primitive> &primitives, const ehs::Array<ehs::Str_8> &keywords, ehs::Char_8 **start,
    ehs::Char_8** i, ehs::SInt_64 parenDepth)
{
	const bool isBreak = IsLineBreakEOL(eols, *i, parenDepth);
	const bool isSemiInside = IsEOL(eols, *i) && **i == ';' && parenDepth > 0;
	const bool isSpace = **i == ' ';
	const bool isEnd = *i != *start && !IsAlphaNumeric(*i);

    if (isBreak || isSemiInside || isSpace || isEnd)
    {
        ehs::Str_8 text(*start, *i - *start);

        if (IsPrimitive(primitives, text))
            tokens.Push({TokenT::TYPE, text});
        else if (IsKeyword(keywords, text))
            tokens.Push({TokenT::KEYWORD, text});
        else if (text == "True" || text == "False")
            tokens.Push({TokenT::BOOLEAN, text});
        else
        {
        	if (tokens.Size() && tokens[tokens.End()].GetType() == TokenT::IDENTIFIER)
        		tokens[tokens.End()].SetType(TokenT::TYPE);

	        tokens.Push({TokenT::IDENTIFIER, text});
        }

        if (isBreak)
            tokens.Push({TokenT::EOL, {*i, 1}});
        else if (isSemiInside || (!isSpace && isEnd))
        {
            *start = *i;

            return true;
        }

        *start = *i + 1;
    }

    ++*i;

	return true;
}

bool LoadHeapUnit(Compiler *compiler, const ehs::Str_8 &sourcePath, SourceBuf &outCode)
{
	ehs::Str_8 heapName = compiler->GetHeapPath();
	if (!heapName.Size())
		heapName = Target::DefaultHeapPath(compiler->GetTargetOS());

	ehs::Str_8 heapPath = ResolveIncludePath(sourcePath, heapName);
	if (!AppendSelectedSource(compiler, heapPath, outCode))
	{
		LangErrAt(heapPath, 0, "Could not open heap unit \"" + heapPath + "\".");
		return false;
	}
	return true;
}

ehs::Vector<Token> CompileIntoTokens(Compiler *compiler, const Language *lang, const ehs::Str_8 &code)
{
	ehs::UInt_64 line = 0;

    ehs::Vector<Token> tokens;
	SetErrorCompiler(compiler);
	ClearErrorLine();

	ehs::Str_8 sourcePath = compiler->GetSourcePath();
	if (!sourcePath.Size())
		sourcePath = "<input>";

	SourceBuf processed;
	if (compiler->GetMode() == CompileMode::Executable || compiler->GetMode() == CompileMode::Shared)
	{
		ehs::Console::Write_8("  Loading heap unit...");
		SourceBuf heapUnit;
		if (!LoadHeapUnit(compiler, sourcePath, heapUnit))
			return {};
		processed.Append(heapUnit.Finish());
		/* Do not append an extra blank line — it desyncs DWARF sourceMap vs SplitLines. */
	}

	ehs::Console::Write_8("  Processing includes...");
	const ehs::Array<ehs::Str_8> &linkLibraries = compiler->GetLinkLibraries();
	for (ehs::UInt_64 li = 0; li < linkLibraries.Size(); ++li)
	{
		ehs::Str_8 libraryPath = ResolveLibraryPath(sourcePath, linkLibraries[li]);
		if (!LoadLibraryPath(compiler, libraryPath, sourcePath, 0))
		{
			LangErr("Library link failed.");
			return {};
		}
	}
	ehs::Str_8 mainUnit = ProcessIncludes(compiler, sourcePath, code);
	if (!mainUnit.Size() && code.Size())
	{
		LangErr("Include processing failed.");
		return {};
	}
	ehs::Str_8 sourceRequest = compiler->GetSourceRequest();
	ehs::Str_8 fallback = Target::FallbackSource(sourceRequest, sourcePath);
	if (fallback.Size())
	{
		SourceBuf baseUnit;
		if (!AppendOneSource(compiler, fallback, baseUnit))
		{
			LangErr("Include processing failed.");
			return {};
		}
		mainUnit += baseUnit.Finish();
	}
	processed.Append(mainUnit);

	ehs::Console::Write_8("  Tokenizing...");
	SetErrorLine(0);
	return TokenizeArctyx(lang, processed.Finish());
}

ehs::Vector<Token> TokenizeArctyx(const Language *lang, const ehs::Str_8 &processed)
{
	ehs::UInt_64 line = 0;
	ehs::Vector<Token> tokens;
	if (!processed.Size())
		return tokens;
	tokens.Reserve(processed.Size() / 2 + 32);
	SetErrorLine(0);

    const ehs::Array<ehs::Char_8> eols = lang->GetEOLs();
    const ehs::Array<Primitive> primitives = lang->GetPrimitives();
    const ehs::Array<ehs::Str_8> keywords = lang->GetKeywords();
    const ehs::Array<Operator> operators = lang->GetOperators();
	(void)operators;

	ehs::SInt_64 parenDepth = 0;

    for (ehs::Char_8 *i = &processed[0], *start = i; i < &processed[processed.Size()];)
    {
		/* Line comments */
		if (*start == '/' && i == start && i + 1 < &processed[processed.Size()] && *(i + 1) == '/')
		{
			i += 2;
			while (i < &processed[processed.Size()] && *i != '\n')
				++i;
			start = i;
			continue;
		}
		/* Block comments — braces inside must not affect encapsulator depth. */
		if (*start == '/' && i == start && i + 1 < &processed[processed.Size()] && *(i + 1) == '*')
		{
			i += 2;
			while (i + 1 < &processed[processed.Size()] && !(*i == '*' && *(i + 1) == '/'))
			{
				if (*i == '\n')
					++line;
				++i;
			}
			if (i + 1 < &processed[processed.Size()])
				i += 2;
			start = i;
			continue;
		}

        if (*start == '\"')
        {
			/* Escape-aware string scan so \" does not end the literal early. */
			ehs::Char_8 *p = start + 1;
			while (p < &processed[processed.Size()])
			{
				if (*p == '\\' && p + 1 < &processed[processed.Size()])
				{
					p += 2;
					continue;
				}
				if (*p == '\"')
					break;
				++p;
			}
			if (p >= &processed[processed.Size()] || *p != '\"')
			{
				LangErr("Unterminated string literal.");
				return {};
			}

			ehs::Str_8 raw(start + 1, p - (start + 1));
			ehs::Str_8 unescaped;
			for (ehs::UInt_64 s = 0; s < raw.Size(); ++s)
			{
				if (raw[s] == '\\' && s + 1 < raw.Size())
				{
					ehs::Char_8 esc = raw[s + 1];
					if (esc == 'n')
						unescaped.Push('\n');
					else if (esc == 't')
						unescaped.Push('\t');
					else if (esc == 'r')
						unescaped.Push('\r');
					else if (esc == '0')
						unescaped.Push('\0');
					else if (esc == '\\' || esc == '\"' || esc == '\'')
						unescaped.Push(esc);
					else if (esc == '{' || esc == '}')
						unescaped.Push(esc);
					else
						unescaped.Push(esc);
					++s;
				}
				else
					unescaped.Push(raw[s]);
			}

			tokens.Push({TokenT::STRING, (ehs::Str_8 &&)unescaped});
			i = p + 1;
			start = i;
        }
        else if (*start == '\'')
        {
			ehs::Char_8 *p = start + 1;
			if (p < &processed[processed.Size()] && *p == '\\' && p + 1 < &processed[processed.Size()])
				p += 2;
			else if (p < &processed[processed.Size()])
				++p;
			if (p >= &processed[processed.Size()] || *p != '\'')
			{
				LangErr("Unterminated character literal.");
				return {};
			}
			ehs::Char_8 *content = start + 1;
			ehs::UInt_64 size = (ehs::UInt_64)(p - content);
			if (size == 2 && content[0] == '\\')
				size = 1; /* store escaped form as one logical char via unescape below */
			ehs::Str_8 raw(content, p - content);
			ehs::Char_8 ch = raw[0];
			if (raw.Size() >= 2 && raw[0] == '\\')
			{
				ehs::Char_8 esc = raw[1];
				if (esc == 'n') ch = '\n';
				else if (esc == 't') ch = '\t';
				else if (esc == 'r') ch = '\r';
				else if (esc == '0') ch = '\0';
				else ch = esc;
			}
			else if (raw.Size() != 1)
			{
				LangErr("Characters cannot extend to more than one.");
				return {};
			}
			ehs::Str_8 one;
			one.Push(ch);
			tokens.Push({TokenT::CHARACTER, (ehs::Str_8 &&)one});
			i = p + 1;
			start = i;
        }
        else if (IsNumber(start))
            ParseNumber(tokens, eols, &start, &i, parenDepth);
        else if (IsEncapsulator(start))
        {
			if (*i == '(' || *i == '[')
				++parenDepth;
			else if (*i == ')' || *i == ']')
			{
				if (parenDepth > 0)
					--parenDepth;
			}
            tokens.Push({TokenT::ENCAPSULATOR, {i++, 1}});
            start = i;
        }
        else if (IsOperator(start))
            ParseOperator(tokens, eols, &start, &i, parenDepth);
        else if (IsAlphabet(start))
        {
	        if (!ParseText(line, tokens, eols, primitives, keywords, &start, &i, parenDepth))
	        	return {};
        }
        else if (*start == ',')
        {
            tokens.Push({TokenT::SEPARATOR, {i++, 1}});
            start = i;
        }
        else if (IsEOL(eols, start))
        {
			/* ';' inside () / [] is a For-separator, not a line break. */
			if (*start == ';' && parenDepth > 0)
			{
				tokens.Push({TokenT::SEPARATOR, {i++, 1}});
				start = i;
				continue;
			}
            if (!tokens.Size() || tokens[tokens.End()].GetType() != TokenT::EOL)
            {
            	++line;
	            tokens.Push({TokenT::EOL, {i, 1}});
				SetErrorLine(line);
            }

            start = ++i;
        }
        else
            start = ++i;
    }

    EHS_LOG_SUCCESS();

    return tokens;
}

struct FnRetSlot
{
	ehs::Str_8 typeName;
	bool pointer = false;
	bool reference = false;
};

bool ParseOperatorDecl(const ehs::Array<Token> &decl, ehs::Str_8 &opName, ehs::UInt_64 &openAt);
bool ParseFnHead(const ehs::Array<Token> &line, ehs::UInt_64 start, ehs::UInt_64 &nameAt, ehs::UInt_64 &openAt,
	ehs::Vector<FnRetSlot> &rets);

/* The tokenizer marks a class name as a type only when a name follows it. Text +(...) has no name, and
   Text *Find(...) has a symbol in between, so the return types of both are marked here. */
static void MarkReturnTypes(ehs::Array<Token> &line)
{
	ehs::UInt_64 at = 0;
	while (at < line.Size() && line[at].GetType() == TokenT::KEYWORD)
		++at;
	ehs::Array<Token> decl;
	for (ehs::UInt_64 i = at; i < line.Size(); ++i)
		decl.Push(line[i]);
	ehs::UInt_64 end = 0;
	while (end < decl.Size() && (decl[end].GetType() == TokenT::IDENTIFIER || decl[end].GetType() == TokenT::TYPE))
	{
		decl[end].SetType(TokenT::TYPE);
		if (end + 1 < decl.Size() && decl[end + 1].GetValue() == ",")
			end += 2;
		else if (end + 2 < decl.Size() && decl[end + 2].GetValue() == "," &&
			(decl[end + 1].GetValue() == "*" || decl[end + 1].GetValue() == "&"))
			end += 3;
		else
			break;
	}
	ehs::Str_8 opName;
	ehs::UInt_64 nameAt = 0;
	ehs::UInt_64 openAt = 0;
	ehs::Vector<FnRetSlot> rets;
	if (!decl.Size() || (!ParseOperatorDecl(decl, opName, openAt) && !ParseFnHead(decl, 0, nameAt, openAt, rets)))
		return;
	for (ehs::UInt_64 i = 0; i <= end && i < decl.Size(); ++i)
		line[at + i].SetType(decl[i].GetType());
}

ehs::Vector<ehs::Array<Token>> SplitLines(const ehs::Vector<Token>& tokens)
{
    ehs::Vector<ehs::Array<Token>> result;
    /* One entry for each open brace: true when it holds declarations, false when it holds statements. */
    ehs::Vector<bool> bodies;
    bool declHead = false;

    for (ehs::UInt_64 i = 0, start = 0; i < tokens.Size(); ++i)
    {
        if (tokens[i].GetType() != TokenT::EOL)
            continue;

        ehs::Array<Token> line(&tokens[start], i - start);
        /* Alias is a declaration keyword only at the start of a line.
           Other uses remain names. */
        for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
        {
            if (line[t].GetType() != TokenT::KEYWORD)
                continue;
            if (line[t].GetValue() != "Alias")
                continue;
            if (t == 0)
                continue;
            line[t].SetType(TokenT::IDENTIFIER);
        }
        if (!bodies.Size() || bodies[bodies.Size() - 1])
            MarkReturnTypes(line);
        for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
        {
            if (line[t].GetType() == TokenT::KEYWORD && (line[t].GetValue() == "Class" ||
                line[t].GetValue() == "Interface" || line[t].GetValue() == "Struct" ||
                line[t].GetValue() == "Namespace"))
                declHead = true;
            else if (line[t].GetType() == TokenT::ENCAPSULATOR && line[t].GetValue() == "{")
            {
                bodies.Push(declHead);
                declHead = false;
            }
            else if (line[t].GetType() == TokenT::ENCAPSULATOR && line[t].GetValue() == "}" && bodies.Size())
                bodies.Pop();
        }
        result.Push((ehs::Array<Token> &&)line);

        start = i + 1;
    }

    return result;
}

ehs::Vector<ehs::Array<Token>> SplitArctyxLines(const ehs::Vector<Token> &tokens)
{
	return SplitLines(tokens);
}

bool IsFunction(const ehs::Array<Token>& line)
{
	if (!line.Size())
		return true;

    for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
    {
    	const bool typeLike = line[i].GetType() == TokenT::TYPE || line[i].GetType() == TokenT::IDENTIFIER;
        if ((line[i].GetType() == TokenT::SEPARATOR && line[i].GetValue() == ",") ||
            (i + 1 < line.Size() && typeLike && line[i + 1].GetType() == TokenT::IDENTIFIER) ||
            (i + 2 < line.Size() && typeLike && line[i + 1].GetValue() == "*" &&
            	(line[i + 2].GetType() == TokenT::IDENTIFIER ||
            		(line[i + 2].GetType() == TokenT::KEYWORD && line[i + 2].GetValue() == "Const" &&
            			i + 3 < line.Size() && line[i + 3].GetType() == TokenT::IDENTIFIER))) ||
            (i + 2 < line.Size() && typeLike && line[i + 1].GetValue() == "&" &&
            	line[i + 2].GetType() == TokenT::IDENTIFIER))
            return true;
    }

    return false;
}

bool IsStart(const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		if (line[i].GetType() == TokenT::ENCAPSULATOR && line[i].GetValue() == "{")
			return true;

	return false;
}

bool IsEnd(const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		if (line[i].GetType() == TokenT::ENCAPSULATOR && line[i].GetValue() == "}")
			return true;

	return false;
}

struct FnRetInfo
{
	ehs::Str_8 name;
	ehs::Vector<FnRetSlot> rets;
	bool platformAbi = false;
};

static ehs::Vector<FnRetInfo> g_fnRets;
static ehs::Vector<ehs::Str_8> g_interfaces;

struct ExtraParentList
{
	ehs::Str_8 className;
	ehs::Vector<ehs::Str_8> parents;
};

static ehs::Vector<ExtraParentList> g_extraParents;
static ehs::UInt_32 g_vtableSlotCount = 2;
static ehs::UInt_32 g_indirectCallOff = 0;
static ehs::UInt_64 g_fnPtrSeq = 0;

void ClearExtraParents()
{
	while (g_extraParents.Size())
		g_extraParents.Pop();
}

void AddExtraParent(const ehs::Str_8 &className, const ehs::Str_8 &parent)
{
	for (ehs::UInt_64 i = 0; i < g_extraParents.Size(); ++i)
	{
		if (g_extraParents[i].className == className)
		{
			g_extraParents[i].parents.Push(ehs::Str_8(parent));
			return;
		}
	}
	ExtraParentList list;
	list.className = className;
	list.parents.Push(ehs::Str_8(parent));
	g_extraParents.Push((ExtraParentList &&)list);
}

ehs::Vector<ehs::Str_8> *FindExtraParents(const ehs::Str_8 &className)
{
	for (ehs::UInt_64 i = 0; i < g_extraParents.Size(); ++i)
		if (g_extraParents[i].className == className)
			return &g_extraParents[i].parents;
	return nullptr;
}

void ClearFnRets()
{
	while (g_fnRets.Size())
		g_fnRets.Pop();
}

FnRetInfo *FindFnRet(const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < g_fnRets.Size(); ++i)
		if (g_fnRets[i].name == name)
			return &g_fnRets[i];
	return nullptr;
}

FnRetInfo *FindFnRetMatch(const ehs::Str_8 &name)
{
	FnRetInfo *exact = FindFnRet(name);
	if (exact)
		return exact;
	for (ehs::UInt_64 i = 0; i < g_fnRets.Size(); ++i)
		if (SymbolNameMatches(g_fnRets[i].name, name))
			return &g_fnRets[i];
	return nullptr;
}

/* Parse `Type [*] [, Type [*]]...` starting at `at`. Leaves `at` on the following token. */
bool ParseRetList(const ehs::Array<Token> &line, ehs::UInt_64 &at, ehs::Vector<FnRetSlot> &rets)
{
	if (at >= line.Size() || line[at].GetType() != TokenT::TYPE)
		return false;
	while (at < line.Size() && line[at].GetType() == TokenT::TYPE)
	{
		FnRetSlot slot;
		slot.typeName = line[at].GetValue();
		++at;
		/* Type *(Type n) declares the * operator. Type *() is a conversion to a pointer. */
		if (at + 2 < line.Size() && (line[at].GetValue() == "*" || line[at].GetValue() == "&") &&
			line[at + 1].GetValue() == "(" && line[at + 2].GetValue() != ")")
		{
			rets.Push((FnRetSlot &&)slot);
			break;
		}
		if (at < line.Size() && line[at].GetValue() == "*")
		{
			slot.pointer = true;
			++at;
		}
		else if (at < line.Size() && line[at].GetValue() == "&")
		{
			slot.reference = true;
			++at;
		}
		rets.Push((FnRetSlot &&)slot);
		if (at < line.Size() && line[at].GetType() == TokenT::SEPARATOR && line[at].GetValue() == ",")
		{
			++at;
			continue;
		}
		break;
	}
	return rets.Size() != 0;
}

bool ParseFnHead(const ehs::Array<Token> &line, ehs::UInt_64 start, ehs::UInt_64 &nameAt, ehs::UInt_64 &openAt,
	ehs::Vector<FnRetSlot> &rets)
{
	ehs::UInt_64 at = start;
	if (!ParseRetList(line, at, rets))
		return false;
	if (at + 1 < line.Size() && line[at].GetValue() == "[" && line[at + 1].GetValue() == "]")
	{
		nameAt = at;
		at += 2;
		if (at >= line.Size() || line[at].GetValue() != "(")
			return false;
		openAt = at;
		return true;
	}
	if (at >= line.Size() || line[at].GetType() != TokenT::IDENTIFIER)
		return false;
	nameAt = at;
	++at;
	if (at >= line.Size() || line[at].GetValue() != "(")
		return false;
	openAt = at;
	return true;
}

void RememberFnRets(const ehs::Str_8 &name, const ehs::Vector<FnRetSlot> &rets, bool platformAbi)
{
	FnRetInfo *old = FindFnRet(name);
	if (old)
	{
		old->rets = rets;
		old->platformAbi = platformAbi;
		return;
	}
	FnRetInfo info;
	info.name = name;
	info.rets = rets;
	info.platformAbi = platformAbi;
	g_fnRets.Push((FnRetInfo &&)info);
}

static bool g_declParseFailed = false;
static bool g_codegenFailed = false;
/* A static local is being stored; errors belong to the current line, not to that of the symbol. */
static bool g_storingStatic = false;
static bool g_overloadConstError = false;

void FillFunctionSignature(Symbol &symbol, const ehs::Array<Token> &line)
{
	ehs::Vector<FnRetSlot> rets;
	ehs::UInt_64 nameAt = 0, openAt = 0;
	if (ParseFnHead(line, 0, nameAt, openAt, rets))
	{
		symbol.SetValueType(rets[0].typeName);
		RememberFnRets(symbol.GetName(), rets, symbol.IsExternal());
		if (!symbol.IsExternal())
			symbol.SetReturnKind(rets[0].pointer ? ReturnKind::POINTER :
				rets[0].reference ? ReturnKind::REFERENCE : ReturnKind::VALUE);
		for (ehs::UInt_64 ri = 0; ri < rets.Size(); ++ri)
		{
			SymbolParam slot;
			slot.typeName = rets[ri].typeName;
			slot.pointer = rets[ri].pointer;
			slot.reference = rets[ri].reference;
			symbol.AddReturn((SymbolParam &&)slot);
		}
	}
	else if (line.Size() && line[0].GetType() == TokenT::TYPE)
		symbol.SetValueType(line[0].GetValue());
	else if (symbol.GetType() == SymbolType::CONSTRUCTOR || symbol.GetType() == SymbolType::DESTRUCTOR)
		symbol.SetValueType(ehs::Str_8());

	ehs::UInt_64 open = 0, close = 0;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (line[i].GetValue() == "(") open = i;
		if (line[i].GetValue() == ")") close = i;
	}

	if (close <= open + 1)
		return;

	for (ehs::UInt_64 i = open + 1; i < close; ++i)
	{
		bool isMove = false;
		bool paramConst = false;
		if (line[i].GetType() == TokenT::KEYWORD && line[i].GetValue() == "Const")
		{
			paramConst = true;
			++i;
			if (i >= close)
				break;
		}
		if (line[i].GetType() == TokenT::KEYWORD && line[i].GetValue() == "Mv")
		{
			isMove = true;
			++i;
			if (i >= close)
				break;
		}

		if (line[i].GetType() != TokenT::TYPE && line[i].GetType() != TokenT::IDENTIFIER)
			continue;

		ehs::Str_8 typeName = line[i].GetValue();
		bool isPtr = false;
		ehs::UInt_64 j = i + 1;
		if (j < close && line[j].GetValue() == "*")
		{
			if (isMove)
			{
				LangErr("Mv parameters are references. Write 'Mv " + typeName + " &name'.");
				g_declParseFailed = true;
			}
			isPtr = true;
			++j;
		}
		if (isPtr && j < close && line[j].GetType() == TokenT::KEYWORD && line[j].GetValue() == "Const")
			++j;
		bool isRef = false;
		if (j < close && line[j].GetValue() == "&")
		{
			isRef = true;
			++j;
		}
		if (isMove && !isRef && !isPtr)
		{
			LangErr("Mv parameters are references. Write 'Mv " + typeName + " &name'.");
			g_declParseFailed = true;
		}

		if (j >= close || line[j].GetType() != TokenT::IDENTIFIER)
			continue;

		SymbolParam param{(ehs::Str_8 &&)typeName, line[j].GetValue(), isPtr, isMove};
		param.pointeeConst = paramConst && (isPtr || isRef);
		param.reference = isRef;
		ehs::UInt_64 after = j;
		if (after + 1 < close && line[after + 1].GetValue() == "=")
		{
			param.hasDefault = true;
			ehs::SInt_64 depth = 0;
			after += 2;
			while (after < close)
			{
				const ehs::Str_8 &v = line[after].GetValue();
				if (v == "(" || v == "[")
					++depth;
				else if (v == ")" || v == "]")
					--depth;
				else if (depth == 0 && line[after].GetType() == TokenT::SEPARATOR && v == ",")
					break;
				param.defaultArg.Push(line[after]);
				++after;
			}
			if (!param.defaultArg.Size())
				param.hasDefault = false;
		}
		symbol.AddParam((SymbolParam &&)param);
		i = after;
	}
}

bool IsOverloadOperator(const ehs::Str_8 &op)
{
	return op == "=" || op == "+" || op == "-" || op == "*" || op == "/" || op == "%" ||
		op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=" ||
		op == "&&" || op == "||" || op == "&" || op == "|" || op == "^" || op == "<<" ||
		op == ">>" || op == "++" || op == "--" ||
		op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" ||
		op == "&=" || op == "|=" || op == "^=" || op == "<<=" || op == ">>=" ||
		op == "[]";
}

bool ParseOperatorDecl(const ehs::Array<Token> &decl, ehs::Str_8 &opName, ehs::UInt_64 &openAt)
{
	ehs::UInt_64 at = 0;
	ehs::Vector<FnRetSlot> rets;
	if (!ParseRetList(decl, at, rets))
		return false;
	if (at + 1 < decl.Size() && decl[at].GetValue() == "[" && decl[at + 1].GetValue() == "]")
	{
		opName = "[]";
		at += 2;
	}
	else if (at < decl.Size() && IsOverloadOperator(decl[at].GetValue()) && decl[at].GetValue() != "[]")
	{
		opName = decl[at].GetValue();
		++at;
	}
	else
		return false;
	if (at >= decl.Size() || decl[at].GetValue() != "(")
		return false;
	openAt = at;
	return true;
}

bool IsCompoundAssignOp(const ehs::Str_8 &op)
{
	return op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" ||
		op == "&=" || op == "|=" || op == "^=" || op == "<<=" || op == ">>=";
}

ehs::Str_8 CompoundAssignBaseOp(const ehs::Str_8 &op)
{
	if (op.Size() < 2)
		return {};
	return ehs::Str_8(&op[0], op.Size() - 1);
}

ehs::Str_8 ConversionShortName(const ehs::Str_8 &destType, bool destPtr, bool destPointeeConst = false)
{
	ehs::Str_8 name = ehs::Str_8("$cast_");
	if (destPtr && destPointeeConst)
		name += "C";
	/* '::' separates the class from this name, so a type spells it "$$". */
	name += MangleScope(destType);
	if (destPtr)
		name += "_p";
	return name;
}

/* UInt_64()  /  Char_8 *()  /  Const Char_8 *() after leading Const is stripped.
   A trailing Const, as in UInt_64() Const, is removed before this parse. */
bool ParseConversionHead(const ehs::Array<Token> &decl, const ehs::Str_8 &className, ehs::Str_8 &destType,
	bool &destPtr)
{
	destType = {};
	destPtr = false;
	ehs::UInt_64 at = 0;
	while (at < decl.Size() && decl[at].GetType() == TokenT::KEYWORD &&
		decl[at].GetValue() == "Const")
		++at;
	if (at >= decl.Size() || (decl[at].GetType() != TokenT::TYPE && decl[at].GetType() != TokenT::IDENTIFIER))
		return false;
	destType = decl[at].GetValue();
	const bool primitiveDest = decl[at].GetType() == TokenT::TYPE;
	++at;
	if (at < decl.Size() && decl[at].GetValue() == "*")
	{
		destPtr = true;
		++at;
	}
	if (at + 1 >= decl.Size() || decl[at].GetValue() != "(" || decl[at + 1].GetValue() != ")")
		return false;
	if (at + 2 != decl.Size())
		return false;
	if (!destPtr && !primitiveDest && destType == className)
		return false;
	return true;
}

bool HasLocalSymbol(Compiler *compiler, const SymbolType &type, const ehs::Str_8 &name)
{
	if (!compiler)
		return false;
	Symbol *sym = compiler->GetSymbol(type, name);
	return sym && !sym->IsExternal();
}

ehs::Str_8 UniqueSymbolName(Compiler *compiler, const SymbolType &type, const ehs::Str_8 &base)
{
	if (!HasLocalSymbol(compiler, type, base))
		return base;
	for (ehs::UInt_64 n = 2; n < 64; ++n)
	{
		ehs::Str_8 cand = base + "#" + ehs::Str_8::FromNum(n);
		if (!HasLocalSymbol(compiler, type, cand))
			return cand;
	}
	return base + "#x";
}

struct DeclMods
{
	bool isPriv = false;
	bool isProt = false;
	bool isStatic = false;
	bool isConst = false;
	bool isVirt = false;
};

bool IsDeclModifier(const Token &tok)
{
	if (tok.GetType() != TokenT::KEYWORD)
		return false;
	const ehs::Str_8 &k = tok.GetValue();
	return k == "Priv" || k == "Prot" || k == "Static" || k == "Const" || k == "Pub" || k == "Virt";
}

bool ParseDeclMods(const ehs::Array<Token> &line, DeclMods &mods, ehs::Array<Token> &decl)
{
	mods = {};
	ehs::UInt_64 i = 0;
	if (line.Size() && line[0].GetValue() == "Pub")
	{
		LangErr("Pub is not a keyword. Declarations are public unless marked Priv or Prot.");
		g_declParseFailed = true;
		return false;
	}
	while (i < line.Size() && IsDeclModifier(line[i]))
	{
		const ehs::Str_8 &k = line[i].GetValue();
		if (k == "Pub")
		{
			LangErr("Pub is not a keyword. Declarations are public unless marked Priv or Prot.");
			g_declParseFailed = true;
			return false;
		}
		if (k == "Priv")
		{
			if (mods.isPriv)
			{
				LangErr("Duplicate Priv modifier.");
				g_declParseFailed = true;
				return false;
			}
			mods.isPriv = true;
		}
		else if (k == "Prot")
		{
			if (mods.isProt)
			{
				LangErr("Duplicate Prot modifier.");
				g_declParseFailed = true;
				return false;
			}
			mods.isProt = true;
		}
		else if (k == "Static")
		{
			if (mods.isStatic)
			{
				LangErr("Duplicate Static modifier.");
				g_declParseFailed = true;
				return false;
			}
			mods.isStatic = true;
		}
		else if (k == "Const")
		{
			if (mods.isConst)
			{
				LangErr("Duplicate Const modifier.");
				g_declParseFailed = true;
				return false;
			}
			mods.isConst = true;
		}
		else if (k == "Virt")
		{
			if (mods.isVirt)
			{
				LangErr("Duplicate Virt modifier.");
				g_declParseFailed = true;
				return false;
			}
			mods.isVirt = true;
		}
		++i;
	}

	if (mods.isPriv && mods.isProt)
	{
		LangErr("A declaration cannot be both Priv and Prot.");
		g_declParseFailed = true;
		return false;
	}

	if (i >= line.Size())
		decl = {};
	else if (i == 0)
		decl = line;
	else
		decl = ehs::Array<Token>(&line[i], line.Size() - i);
	return true;
}

bool TakeTrailingMethodConst(ehs::Array<Token> &decl, bool &methodConst)
{
	methodConst = false;
	if (decl.Size() < 2)
		return true;
	if (decl[decl.End()].GetType() != TokenT::KEYWORD || decl[decl.End()].GetValue() != "Const")
		return true;
	if (decl[decl.Size() - 2].GetValue() != ")")
		return true;
	methodConst = true;
	decl = ehs::Array<Token>(&decl[0], decl.Size() - 1);
	return true;
}

void ApplyDeclFlags(Symbol &symbol, const DeclMods &mods)
{
	symbol.SetPrivate(mods.isPriv);
	symbol.SetProtected(mods.isProt);
	symbol.SetStatic(mods.isStatic);
	symbol.SetConst(mods.isConst);
	symbol.SetVirt(mods.isVirt);
}

void ApplyPointerConst(Symbol &symbol, const DeclMods &mods)
{
	if (!mods.isConst)
		return;
	symbol.SetConst(false);
	symbol.SetPointeeConst(true);
}

bool DeclIsPointer(const ehs::Array<Token> &line)
{
	return line.Size() >= 3 &&
		(line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER;
}

bool TakePointerBindingConst(ehs::Array<Token> &decl, bool &ptrConst)
{
	ptrConst = false;
	if (decl.Size() < 3 ||
		(decl[0].GetType() != TokenT::TYPE && decl[0].GetType() != TokenT::IDENTIFIER) ||
		decl[1].GetValue() != "*")
		return true;
	if (decl[2].GetType() != TokenT::KEYWORD || decl[2].GetValue() != "Const")
		return true;
	if (decl.Size() >= 4 && decl[3].GetValue() == "(")
		return true;
	if (decl.Size() < 4 || decl[3].GetType() != TokenT::IDENTIFIER)
	{
		LangErr("Const pointer needs a name after '*'.");
		return false;
	}
	if (decl.Size() >= 5 && decl[4].GetType() == TokenT::KEYWORD && decl[4].GetValue() == "Const")
	{
		LangErr("Duplicate Const modifier.");
		return false;
	}
	ehs::Array<Token> stripped;
	for (ehs::UInt_64 i = 0; i < decl.Size(); ++i)
	{
		if (i == 2)
			continue;
		stripped.Push(decl[i]);
	}
	decl = stripped;
	ptrConst = true;
	return true;
}

ehs::Array<Token> StripDeclMods(const ehs::Array<Token> &line)
{
	DeclMods mods;
	ehs::Array<Token> decl;
	if (!ParseDeclMods(line, mods, decl))
		return line;
	bool ptrConst = false;
	if (!TakePointerBindingConst(decl, ptrConst))
		return line;
	return decl;
}

bool ScopeIsType(Scope *scope)
{
	return scope && scope->IsValid() &&
		(scope->GetType() == ScopeType::CLASS || scope->GetType() == ScopeType::STRUCTURE);
}

bool DeclIsStructField(const ehs::Array<Token> &decl)
{
	if (decl.Size() < 2)
		return false;
	for (ehs::UInt_64 t = 0; t < decl.Size(); ++t)
		if (decl[t].GetValue() == "(")
			return false;
	if (decl[0].GetType() != TokenT::TYPE && decl[0].GetType() != TokenT::IDENTIFIER)
		return false;

	ehs::UInt_64 at = 1;
	while (at < decl.Size() && decl[at].GetValue() == "*")
		++at;
	if (at >= decl.Size() || (decl[at].GetType() != TokenT::IDENTIFIER && decl[at].GetType() != TokenT::TYPE))
		return false;
	++at;
	if (at < decl.Size() && decl[at].GetValue() == "[")
	{
		while (at < decl.Size() && decl[at].GetValue() != "]")
			++at;
		if (at >= decl.Size())
			return false;
		++at;
	}
	return at == decl.Size();
}

bool ScopeIsCallable(Scope *scope)
{
	return scope && scope->IsValid() &&
		(scope->GetType() == ScopeType::FUNCTION || scope->GetType() == ScopeType::METHOD ||
			scope->GetType() == ScopeType::CONSTRUCTOR || scope->GetType() == ScopeType::DESTRUCTOR);
}

struct LocalVar;

/* The language of this compile, with the enums of the program and its libraries. */
static const Language *g_pathLang = nullptr;

/* The enum with this name, or null for a built-in type. */
static const Primitive *EnumOf(const Language *lang, const ehs::Str_8 &typeName)
{
	const Primitive *found = lang ? lang->GetPrimitive(typeName) : nullptr;
	const Language *shared = found ? Language::Get(lang->GetId()) : nullptr;
	return shared && !shared->HasPrimitive(typeName) ? found : nullptr;
}

/* The type of a constant. A value of an enum names the enum as its parent. */
static ehs::Str_8 ConstTypeName(const Symbol *constant)
{
	return constant->GetParentName().Size() ? constant->GetParentName() : constant->GetValueType();
}

bool TypeIsUnsigned(const Language *lang, const ehs::Str_8 &typeName);
bool TypeIsFloat(const ehs::Str_8 &typeName);
ehs::UInt_8 PrimitiveSize(const Language *lang, const ehs::Str_8 &typeName);

static bool EvalConstTokens(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &toks,
	ehs::UInt_64 from, ehs::UInt_64 to, ehs::SInt_64 &out);

bool ReadConstInit(Compiler *compiler, const Language *lang, const ehs::Array<Token> &decl, ehs::UInt_64 typeAt, ehs::UInt_64 &outVal)
{
	/* Type name = literal  /  Type name = -literal  /  Type name = true */
	if (decl.Size() < typeAt + 4 || decl[typeAt + 2].GetValue() != "=")
		return false;
	ehs::Str_8 dest = decl[typeAt].GetValue();
	if (decl[typeAt + 3].GetType() == TokenT::NUMBER && decl.Size() == typeAt + 4)
	{
		outVal = ConvertConstBits(lang, decl[typeAt + 3], false, dest);
		return true;
	}
	if (decl.Size() == typeAt + 5 && decl[typeAt + 3].GetValue() == "-" &&
		decl[typeAt + 4].GetType() == TokenT::NUMBER)
	{
		outVal = ConvertConstBits(lang, decl[typeAt + 4], true, dest);
		return true;
	}
	if (decl[typeAt + 3].GetType() == TokenT::BOOLEAN && decl.Size() == typeAt + 4)
	{
		outVal = decl[typeAt + 3].GetValue() == "True" ? 1 : 0;
		return true;
	}
	/* Type name = Mode::READ | Mode::WRITE */
	ehs::SInt_64 result = 0;
	if (!lang->GetPrimitive(dest) || TypeIsFloat(dest) ||
		!EvalConstTokens(compiler, nullptr, decl, typeAt + 3, decl.Size(), result))
		return false;
	outVal = (ehs::UInt_64)result;
	return true;
}

bool NameEqIgnoreCase(const ehs::Str_8 &left, const ehs::Str_8 &right)
{
	return left.GetLower() == right.GetLower();
}

bool RejectWrongCaseReservedName(const Language *lang, const ehs::Str_8 &name)
{
	if (!name.Size())
		return true;

	if (lang)
	{
		const ehs::Array<ehs::Str_8> keywords = lang->GetKeywords();
		for (ehs::UInt_64 i = 0; i < keywords.Size(); ++i)
		{
			if (keywords[i] == name)
				return true;
		}

		/* Only built-in types are reserved. The compile's own copy also lists enums, and Side side is fine. */
		const Language *shared = Language::Get(lang->GetId());
		const ehs::Array<Primitive> primitives = (shared ? shared : lang)->GetPrimitives();
		for (ehs::UInt_64 i = 0; i < primitives.Size(); ++i)
		{
			const ehs::Str_8 primName = primitives[i].GetName();
			if (primName == name)
				return true;
			if (NameEqIgnoreCase(primName, name))
			{
				LangErr("'" + name + "' is not valid; the primitive is '" + primName + "'.");
				return false;
			}
		}
	}

	static const char *literals[] = { "True", "False", "Null", "this" };
	for (ehs::UInt_64 i = 0; i < 4; ++i)
	{
		const ehs::Str_8 exact(literals[i]);
		if (exact == name)
			return true;
		if (NameEqIgnoreCase(exact, name))
		{
			LangErr("'" + name + "' is not valid; use '" + exact + "'.");
			return false;
		}
	}

	return true;
}

bool RejectWrongCaseReservedTokens(const Language *lang, const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (line[i].GetType() != TokenT::IDENTIFIER && line[i].GetType() != TokenT::TYPE)
			continue;
		if (!RejectWrongCaseReservedName(lang, line[i].GetValue()))
			return false;
	}
	return true;
}

/* Read what follows the name in Enum Name : UInt_8 {. The type is UInt_64 when none is given. */
static bool ReadEnumHead(const Language *lang, const ehs::Array<Token> &decl, const ehs::Str_8 &enumName,
	ehs::Str_8 &base, bool &opens)
{
	base = "UInt_64";
	ehs::UInt_64 at = 2;
	bool ok = true;
	if (at < decl.Size() && decl[at].GetValue() == ":")
	{
		const ehs::Str_8 type = at + 1 < decl.Size() ? decl[at + 1].GetValue() : ehs::Str_8();
		const Primitive *primitive = lang->GetPrimitive(type);
		if (primitive && type.Size() > 5 && (ehs::Str_8(&type[0], 5) == "UInt_" || ehs::Str_8(&type[0], 5) == "SInt_"))
		{
			base = type;
			at += 2;
		}
		else
		{
			LangErr("Enum '" + enumName + "' needs an integer type after ':', as in Enum " + decl[1].GetValue() +
				" : UInt_8.");
			ok = false;
		}
	}
	for (ehs::UInt_64 t = at; t < decl.Size(); ++t)
		if (decl[t].GetValue() == "{")
			opens = true;
	if (ok && at < decl.Size() && decl[at].GetValue() != "{")
	{
		LangErr("Unexpected '" + decl[at].GetValue() + "' after the name of enum '" + enumName + "'.");
		ok = false;
	}
	return ok;
}

/* Add the values between the braces of an enum. Commas are optional at the end of a line. */
static bool AddEnumValues(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 bodyStart, ehs::UInt_64 bodyEnd, const ehs::Str_8 &enumName, const ehs::Str_8 &base,
	const DeclMods &mods)
{
	const bool uns = TypeIsUnsigned(lang, base);
	const ehs::UInt_64 width = PrimitiveSize(lang, base) * 8;
	const ehs::UInt_64 most = ~0ull >> (64 - width + (uns ? 0 : 1));
	const ehs::Str_8 range = uns ? "0 to " + ehs::Str_8::FromNum(most) :
		"-" + ehs::Str_8::FromNum(most + 1) + " to " + ehs::Str_8::FromNum(most);
	bool ok = true;
	ehs::UInt_64 next = 0;
	bool nextNeg = false;
	bool nextKnown = true;
	/* The value after the largest UInt_64 wraps to 0. */
	bool nextWraps = false;
	ehs::Vector<ehs::Str_8> names;
	bool inside = false;
	for (ehs::UInt_64 i = bodyStart; i <= bodyEnd && i < lines.Size(); ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> &line = lines[i];
		ehs::UInt_64 at = 0;
		while (!inside && at < line.Size())
			inside = line[at++].GetValue() == "{";
		while (inside && at < line.Size())
		{
			if (line[at].GetValue() == "}")
				return ok;
			if (line[at].GetValue() == ",")
			{
				++at;
				continue;
			}
			if (line[at].GetType() != TokenT::IDENTIFIER)
			{
				LangErr("'" + line[at].GetValue() + "' cannot name a value of enum '" + enumName + "'.");
				ok = false;
				break;
			}
			const ehs::Str_8 name = line[at++].GetValue();
			for (ehs::UInt_64 n = 0; n < names.Size(); ++n)
			{
				if (names[n] != name)
					continue;
				LangErr("Enum '" + enumName + "' already has a value named '" + name + "'.");
				ok = false;
				break;
			}
			names.Push(name);
			ehs::UInt_64 bits = next;
			bool neg = nextNeg;
			bool known = nextKnown;
			bool wraps = nextWraps;
			if (at < line.Size() && line[at].GetValue() == "=")
			{
				const ehs::UInt_64 from = ++at;
				ehs::UInt_64 depth = 0;
				wraps = false;
				for (; at < line.Size(); ++at)
				{
					const ehs::Str_8 &tok = line[at].GetValue();
					if (!depth && (tok == "," || tok == "}"))
						break;
					if (tok == "(")
						++depth;
					else if (tok == ")" && depth)
						--depth;
				}
				/* READ stands for Mode::READ in the enum that declares it. */
				ehs::Array<Token> init(&line[0], at);
				for (ehs::UInt_64 t = from; t < at; ++t)
				{
					if (init[t].GetType() != TokenT::IDENTIFIER || init[t - 1].GetValue() == "::" ||
						(t + 1 < at && init[t + 1].GetValue() == "::"))
						continue;
					for (ehs::UInt_64 n = 0; n + 1 < names.Size(); ++n)
						if (names[n] == init[t].GetValue())
							init[t] = Token(TokenT::IDENTIFIER, enumName + "::" + names[n]);
				}
				ehs::SInt_64 result = 0;
				known = EvalConstTokens(compiler, nullptr, init, from, at, result);
				bits = (ehs::UInt_64)result;
				/* A single literal such as 18446744073709551615 is never negative. */
				neg = result < 0 && !(at == from + 1 && line[from].GetType() == TokenT::NUMBER);
				if (!known)
				{
					LangErr("Value '" + name + "' of enum '" + enumName +
						"' needs a whole number that is known when compiling.");
					ok = false;
				}
			}
			/* A value that does not fit is reported once, and the ones after it need no error. */
			const bool fits = !wraps && (neg ? !uns && (ehs::SInt_64)bits >= -(ehs::SInt_64)most - 1 : bits <= most);
			if (known && !fits)
			{
				LangErr("Value '" + name + "' of enum '" + enumName + "' does not fit. " + base + " holds " + range +
					".");
				ok = false;
			}
			next = bits + 1;
			nextNeg = neg && next;
			nextWraps = !neg && !next;
			nextKnown = known && fits;

			Symbol var(SymbolType::VARIABLE, enumName + "::" + name, i);
			var.SetValueType(base);
			/* Stash enum value in size until CompileGlobalSymbol; address set later. */
			var.SetSize(bits);
			var.SetAddress(18446744073709551615ull); /* mark as enum const */
			var.SetConst(true);
			/* A Const in a namespace looks the same otherwise, and tools need to tell them apart. */
			var.SetParentName(enumName);
			var.SetPrivate(mods.isPriv);
			var.SetProtected(mods.isProt);
			compiler->AddSymbol((Symbol &&)var);
		}
	}
	return ok;
}

void ParseGlobalSymbols(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines)
{
	g_declParseFailed = false;
	g_codegenFailed = false;
	ClearFnRets();
	while (g_interfaces.Size())
		g_interfaces.Pop();
	ClearExtraParents();
	for (ehs::UInt_64 i = 0; i < compiler->GetSymbols()->Size(); ++i)
	{
		/* Classes and functions from the libraries on the command line. */
		const Symbol &sym = (*compiler->GetSymbols())[i];
		if (sym.IsExternal() && sym.GetType() == SymbolType::CLASS)
		{
			if (sym.IsPure())
				g_interfaces.Push(sym.GetName());
			for (ehs::UInt_64 p = 0; p < sym.GetParams().Size(); ++p)
				AddExtraParent(sym.GetName(), sym.GetParams()[p].typeName);
		}
		if (!sym.IsExternal() || sym.GetReturnKind() == ReturnKind::UNKNOWN ||
			sym.GetType() == SymbolType::VARIABLE || sym.GetType() == SymbolType::MEMBER)
			continue;
		ehs::Vector<FnRetSlot> rets;
		if (sym.GetReturns().Size())
		{
			for (ehs::UInt_64 ri = 0; ri < sym.GetReturns().Size(); ++ri)
			{
				FnRetSlot slot;
				slot.typeName = sym.GetReturns()[ri].typeName;
				slot.pointer = sym.GetReturns()[ri].pointer;
				slot.reference = sym.GetReturns()[ri].reference;
				rets.Push((FnRetSlot &&)slot);
			}
		}
		else
		{
			FnRetSlot slot;
			slot.typeName = sym.GetValueType();
			slot.pointer = sym.GetReturnKind() == ReturnKind::POINTER;
			slot.reference = sym.GetReturnKind() == ReturnKind::REFERENCE;
			rets.Push((FnRetSlot &&)slot);
		}
		RememberFnRets(sym.GetName(), rets, false);
	}
	g_vtableSlotCount = 2;
	g_fnPtrSeq = 0;
	ehs::UInt_64 encapsulators = 0;
	Scope rootScope;
	Scope *currentScope = &rootScope;
	// Brace depth at which each opened declaration scope should close (avoids While/If `}` popping namespaces).
	ehs::Vector<ehs::UInt_64> scopeCloseDepth;

	auto pushDeclScope = [&]()
	{
		scopeCloseDepth.Push(encapsulators);
	};

	auto popDeclScopeIfNeeded = [&]()
	{
		if (!scopeCloseDepth.Size())
			return;
		if (encapsulators != scopeCloseDepth[scopeCloseDepth.Size() - 1])
			return;
		scopeCloseDepth.Pop();
		if (currentScope->GetParent())
			currentScope = currentScope->GetParent();
		else
		{
			rootScope = {};
			currentScope = &rootScope;
		}
	};

	/* Type *name outside a class and a function. */
	auto addPointerVariable = [&](const ehs::Array<Token> &decl, const DeclMods &mods, bool ptrConst, ehs::UInt_64 at)
	{
		ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + decl[2].GetValue() : decl[2].GetValue();
		Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)name, at);
		if (decl.Size() > 3 && decl[3].GetValue() == "[")
		{
			if (!MemberArrayCount(compiler, decl))
			{
				LangErr("Array '" + decl[2].GetValue() + "' needs a fixed count, as in Type name[4].");
				g_declParseFailed = true;
				return;
			}
			ehs::Str_8 arrType = decl[0].GetValue();
			arrType += "*[]";
			var.SetValueType((ehs::Str_8 &&)arrType);
			var.SetArray(true);
		}
		else
		{
			var.SetValueType(decl[0].GetValue());
			var.SetReturnKind(ReturnKind::POINTER);
		}
		ApplyDeclFlags(var, mods);
		ApplyPointerConst(var, mods);
		if (ptrConst)
			var.SetConst(true);
		compiler->AddSymbol((Symbol &&)var);
	};

	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> line = lines[i];
		for (ehs::UInt_64 l = 0; l < line.Size(); ++l)
		{
			/* Only real encapsulator tokens — never STRING/COMMENT values like "{". */
			if (line[l].GetType() != TokenT::ENCAPSULATOR)
				continue;
			if (IsEncapsulatorStart(line[l].GetValue()))
				encapsulators++;
			else if (IsEncapsulatorEnd(line[l].GetValue()))
			{
				if (encapsulators)
					encapsulators--;
				if (IsScopeEnd(line[l].GetValue()))
					popDeclScopeIfNeeded();
			}
		}

		if (!line.Size())
			continue;
		if (line[0].GetValue() == "#")
		{
			const bool inCallable = currentScope->IsValid() &&
				(currentScope->GetType() == ScopeType::FUNCTION || currentScope->GetType() == ScopeType::METHOD ||
				 currentScope->GetType() == ScopeType::CONSTRUCTOR || currentScope->GetType() == ScopeType::DESTRUCTOR);
			if (!inCallable)
			{
				LangErr("#If is only valid inside a function or class.");
				g_declParseFailed = true;
			}
			continue;
		}
		if (!RejectWrongCaseReservedTokens(lang, line))
		{
			g_declParseFailed = true;
			continue;
		}

		DeclMods mods;
		ehs::Array<Token> decl;
		if (!ParseDeclMods(line, mods, decl))
			continue;
		bool ptrConst = false;
		if (!TakePointerBindingConst(decl, ptrConst))
		{
			g_declParseFailed = true;
			continue;
		}
		bool methodConst = false;
		bool methodPure = false;
		if (decl.Size() >= 4 && decl[decl.End()].GetValue() == "Null" &&
			decl[decl.End() - 1].GetValue() == "=" &&
			(decl[decl.End() - 2].GetValue() == ")" || decl[decl.End() - 2].GetValue() == "Const"))
		{
			methodPure = true;
			decl = ehs::Array<Token>(&decl[0], decl.Size() - 2);
		}
		TakeTrailingMethodConst(decl, methodConst);
		if (decl.Size() < 2)
			continue;

		if (mods.isProt && !ScopeIsType(currentScope))
		{
			LangErr("Prot is only valid on class or struct members.");
			g_declParseFailed = true;
			continue;
		}

		if (currentScope->IsValid() && currentScope->GetType() == ScopeType::STRUCTURE &&
			!DeclIsStructField(decl))
		{
			LangErr("A struct has fields only.");
			g_declParseFailed = true;
			ehs::UInt_64 bodyStart = i;
			bool opens = false;
			for (ehs::UInt_64 t = 0; t < decl.Size(); ++t)
				if (decl[t].GetValue() == "{")
					opens = true;
			if (!opens && i + 1 < lines.Size() && lines[i + 1].Size() && lines[i + 1][0].GetValue() == "{")
				bodyStart = i + 1;
			if (opens || bodyStart != i)
			{
				const ehs::UInt_64 bodyEnd = FindBodyEnd(lines, bodyStart);
				if (bodyEnd < lines.Size() && bodyEnd >= i)
					i = bodyEnd;
			}
			continue;
		}

		if (mods.isVirt)
		{
			ehs::UInt_64 virtNameAt = 0;
			ehs::UInt_64 virtOpenAt = 0;
			ehs::Vector<FnRetSlot> virtRets;
			ehs::Str_8 convDest;
			bool convPtr = false;
			const bool classVirt = currentScope->IsValid() && currentScope->GetType() == ScopeType::CLASS &&
				!mods.isStatic;
			ehs::Str_8 virtOpName;
			ehs::UInt_64 virtOpOpen = 0;
			const bool operatorDecl = classVirt && decl[0].GetType() == TokenT::TYPE &&
				ParseOperatorDecl(decl, virtOpName, virtOpOpen) &&
				decl[decl.End()].GetValue() == ")";
			const bool namedMethod = classVirt && decl[0].GetType() == TokenT::TYPE &&
				!operatorDecl &&
				!ParseConversionHead(decl, currentScope->GetName(), convDest, convPtr) &&
				ParseFnHead(decl, 0, virtNameAt, virtOpenAt, virtRets) && virtNameAt && virtOpenAt &&
				decl[virtNameAt].GetType() == TokenT::IDENTIFIER &&
				decl[decl.End()].GetValue() == ")";
			const bool conversionDecl = classVirt &&
				ParseConversionHead(decl, currentScope->GetName(), convDest, convPtr);
			const bool classMethod = namedMethod || operatorDecl || conversionDecl;
			if (!classMethod)
			{
				LangErr("Virt is only valid on instance methods.");
				g_declParseFailed = true;
				continue;
			}
		}

		// Extern "dll" Type Name(...)  /  Extern Type Name(...)
		if (decl[0].GetType() == TokenT::KEYWORD && decl[0].GetValue() == "Extern")
		{
			ehs::UInt_64 at = 1;
			ehs::Str_8 dll;
			if (at < decl.Size() && decl[at].GetType() == TokenT::STRING)
			{
				dll = decl[at].GetLiteral();
				++at;
			}

			/* Extern Type Name(...)  or  Extern Type *Name(...) */
			ehs::UInt_64 nameAt = 0;
			ehs::UInt_64 typeAt = at;
			ehs::UInt_64 openAt = 0;
			ehs::Vector<FnRetSlot> extRets;
			if (ParseFnHead(decl, at, nameAt, openAt, extRets))
			{
				if (methodConst)
				{
					LangErr("Only instance methods can be marked Const.");
					g_declParseFailed = true;
					continue;
				}
				ehs::Str_8 name = decl[nameAt].GetValue();
				Symbol fn(SymbolType::FUNCTION, (ehs::Str_8 &&)name, i);
				fn.SetExternal(true);
				FillFunctionSignature(fn, ehs::Array<Token>(&decl[typeAt], decl.Size() - typeAt));
				if (dll.Size())
					fn.SetParentName((ehs::Str_8 &&)dll);
				ApplyDeclFlags(fn, mods);
				compiler->AddSymbol((Symbol &&)fn);
			}
			continue;
		}

		ehs::Str_8 convDest;
		bool convPtr = false;
		if (currentScope->IsValid() && currentScope->GetType() == ScopeType::CLASS &&
			ParseConversionHead(decl, currentScope->GetName(), convDest, convPtr))
		{
			if (mods.isStatic)
			{
				LangErr("Conversion operators cannot be Static.");
				g_declParseFailed = true;
				continue;
			}

			bool destPtr = convPtr;
			bool destPointeeConst = destPtr && mods.isConst;
			ehs::Str_8 destType = convDest;
			if (destType == "Void" && !destPtr)
			{
				LangErr("Conversion operator cannot return Void.");
				g_declParseFailed = true;
				continue;
			}

			ehs::Str_8 shortName = ConversionShortName(destType, destPtr, destPointeeConst);
			ehs::Str_8 name = currentScope->ToStr() + shortName;
			if (HasLocalSymbol(compiler, SymbolType::FUNCTION, name))
			{
				ehs::Str_8 destLabel;
				if (destPointeeConst)
					destLabel = "Const ";
				destLabel += destType;
				if (destPtr)
					destLabel += " *";
				LangErr("Class '" + currentScope->GetName() +
					"' already has a conversion to " + destLabel + ".");
				g_declParseFailed = true;
				continue;
			}

			Symbol conv(SymbolType::FUNCTION, ehs::Str_8(name), i);
			conv.SetValueType((ehs::Str_8 &&)destType);
			FillFunctionSignature(conv, decl);
			ehs::Vector<FnRetSlot> rets;
			FnRetSlot slot;
			slot.typeName = destType;
			slot.pointer = destPtr;
			rets.Push((FnRetSlot &&)slot);
			RememberFnRets(conv.GetName(), rets, false);
			DeclMods convMods = mods;
			convMods.isConst = methodConst;
			if (!ResolveVirtMethod(compiler, name, shortName, conv.GetParams(), mods.isVirt, convMods.isVirt))
			{
				g_declParseFailed = true;
				continue;
			}
			if (methodPure && !convMods.isVirt)
			{
				LangErr("= Null is only valid on a Virt method.");
				g_declParseFailed = true;
				continue;
			}
			ApplyDeclFlags(conv, convMods);
			if (destPointeeConst)
				conv.SetPointeeConst(true);
			conv.SetPure(methodPure);
			ehs::Str_8 scopeName = conv.GetName();
			compiler->AddSymbol((Symbol &&)conv);
			if (methodPure)
				continue;

			if (!rootScope.IsValid())
			{
				rootScope = Scope((ehs::Str_8 &&)scopeName, ScopeType::METHOD);
				pushDeclScope();
			}
			else
			{
				currentScope = currentScope->AddChild((ehs::Str_8 &&)scopeName, ScopeType::METHOD);
				pushDeclScope();
			}
			continue;
		}

		ehs::Str_8 parsedOpName;
		ehs::UInt_64 parsedOpOpen = 0;
		if (currentScope->GetType() == ScopeType::CLASS && decl[0].GetType() == TokenT::TYPE &&
			ParseOperatorDecl(decl, parsedOpName, parsedOpOpen))
		{
			ehs::Str_8 opName = parsedOpName;
			ehs::Str_8 base = currentScope->ToStr() + opName;
			ehs::Str_8 name = UniqueSymbolName(compiler, SymbolType::FUNCTION, base);
			ehs::Str_8 scopeName = name;
			Symbol op(SymbolType::FUNCTION, ehs::Str_8(name), i);
			if (methodConst && mods.isStatic)
			{
				LangErr("Only instance methods can be marked Const.");
				g_declParseFailed = true;
				continue;
			}
			FillFunctionSignature(op, decl);
			DeclMods opMods = mods;
			opMods.isConst = methodConst;
			if (!ResolveVirtMethod(compiler, name, opName, op.GetParams(), mods.isVirt, opMods.isVirt))
			{
				g_declParseFailed = true;
				continue;
			}
			if (methodPure && !opMods.isVirt)
			{
				LangErr("= Null is only valid on a Virt method.");
				g_declParseFailed = true;
				continue;
			}
			ApplyDeclFlags(op, opMods);
			op.SetPure(methodPure);
			compiler->AddSymbol((Symbol &&)op);
			if (methodPure)
				continue;

			if (!rootScope.IsValid())
			{
				rootScope = Scope(scopeName, ScopeType::METHOD);
				pushDeclScope();
			}
			else
			{
				currentScope = currentScope->AddChild(scopeName, ScopeType::METHOD);
				pushDeclScope();
			}
		}
		else if (decl[0].GetType() == TokenT::TYPE)
		{
			/* Type Name(...)  /  Type *Name(...)  /  Type, Type Name(...) */
			ehs::UInt_64 nameAt = 0;
			ehs::UInt_64 openAt = 0;
			ehs::Vector<FnRetSlot> declRets;
			ehs::Str_8 freeOp;
			if (!ParseFnHead(decl, 0, nameAt, openAt, declRets) && !ScopeIsType(currentScope) &&
				ParseOperatorDecl(decl, freeOp, openAt))
				nameAt = openAt - 1;

			const bool inCallable = currentScope->IsValid() &&
				(currentScope->GetType() == ScopeType::FUNCTION || currentScope->GetType() == ScopeType::METHOD ||
				 currentScope->GetType() == ScopeType::CONSTRUCTOR);
			if (!inCallable && nameAt && openAt &&
				decl[decl.End()].GetType() == TokenT::ENCAPSULATOR && decl[decl.End()].GetValue() == ")" &&
				IsFunction({&decl[openAt + 1], decl.Size() - openAt - 2}))
			{
				const bool instanceMethod = currentScope->IsValid() && ScopeIsType(currentScope) && !mods.isStatic;
				if (methodConst && !instanceMethod)
				{
					LangErr("Only instance methods can be marked Const.");
					g_declParseFailed = true;
					continue;
				}
				ehs::Str_8 bare = decl[nameAt].GetValue();
				ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + bare : bare;
				/* The probe has the name of the first overload, which keeps its own return types. */
				FnRetInfo *known = FindFnRet(name);
				const bool haveKnown = known != nullptr;
				const FnRetInfo first = known ? *known : FnRetInfo();
				Symbol probe(SymbolType::FUNCTION, ehs::Str_8(name), i);
				FillFunctionSignature(probe, decl);
				if (haveKnown)
					RememberFnRets(name, first.rets, first.platformAbi);
				ehs::Str_8 chosen = ChooseFunctionOverloadName(compiler, name, probe.GetParams());
				if (!chosen.Size())
				{
					LangErr("Function " + bare + " is already defined with the same parameters.");
					g_declParseFailed = true;
					continue;
				}
				DeclMods fnMods = mods;
				fnMods.isConst = methodConst;
				if (ScopeIsType(currentScope) && !mods.isStatic)
				{
					if (!ResolveVirtMethod(compiler, name, bare, probe.GetParams(), mods.isVirt, fnMods.isVirt))
					{
						g_declParseFailed = true;
						continue;
					}
				}
				if (methodPure && (!fnMods.isVirt || !currentScope->IsValid() ||
					currentScope->GetType() != ScopeType::CLASS || mods.isStatic))
				{
					LangErr("= Null is only valid on a Virt method.");
					g_declParseFailed = true;
					continue;
				}
				Symbol fn(SymbolType::FUNCTION, ehs::Str_8(chosen), i);
				FillFunctionSignature(fn, decl);
				ApplyDeclFlags(fn, fnMods);
				if (mods.isConst && declRets.Size() && declRets[0].pointer)
					fn.SetPointeeConst(true);
				fn.SetPure(methodPure);
				compiler->AddSymbol((Symbol &&)fn);
				if (methodPure)
					continue;
				ehs::Str_8 scopeName = bare;
				if (rootScope.IsValid() && currentScope && currentScope->HasChild(scopeName))
					scopeName = chosen;
				if (!rootScope.IsValid())
				{
					rootScope = Scope((ehs::Str_8 &&)scopeName, ScopeType::FUNCTION);
					pushDeclScope();
				}
				else
				{
					Scope *child = currentScope->AddChild((ehs::Str_8 &&)scopeName, ScopeType::FUNCTION);
					if (!child)
					{
						LangErr("Function " + bare + " could not open a declaration scope.");
						g_declParseFailed = true;
						continue;
					}
					currentScope = child;
					pushDeclScope();
				}
			}
			else if (decl.Size() >= 3 && decl[1].GetValue() == "*" && decl[2].GetType() == TokenT::IDENTIFIER &&
				currentScope->IsValid() &&
				(currentScope->GetType() == ScopeType::CLASS || currentScope->GetType() == ScopeType::STRUCTURE))
			{
				ehs::Str_8 typeName = decl[0].GetValue();
				ehs::Str_8 memberName = currentScope->ToStr() + decl[2].GetValue();
				if (mods.isStatic)
				{
					Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)memberName, i);
					var.SetValueType((ehs::Str_8 &&)typeName);
					ApplyDeclFlags(var, mods);
					ApplyPointerConst(var, mods);
					if (ptrConst)
						var.SetConst(true);
					var.SetReturnKind(ReturnKind::POINTER);
					compiler->AddSymbol((Symbol &&)var);
				}
				else
				{
					Symbol member(SymbolType::MEMBER, (ehs::Str_8 &&)memberName, i);
					member.SetValueType((ehs::Str_8 &&)typeName);
					member.SetSize(8);
					member.SetReturnKind(ReturnKind::POINTER);
					if (decl.Size() > 3 && decl[3].GetValue() == "[")
					{
						if (!MemberArrayCount(compiler, decl))
						{
							LangErr("Array field '" + decl[2].GetValue() +
								"' needs a fixed count, as in Type name[4], and no initializer.");
							g_declParseFailed = true;
						}
						member.SetArray(true);
					}
					ApplyDeclFlags(member, mods);
					ApplyPointerConst(member, mods);
					if (ptrConst)
						member.SetConst(true);
					compiler->AddSymbol((Symbol &&)member);
				}
			}
			else if (DeclIsPointer(decl) && !ScopeIsCallable(currentScope))
				addPointerVariable(decl, mods, ptrConst, i);
			else if (decl[1].GetType() == TokenT::IDENTIFIER)
			{
				ehs::Str_8 typeName = decl[0].GetValue();
				const bool classStatic = mods.isStatic && ScopeIsType(currentScope);
				const bool constLiteral = mods.isConst && !inCallable;
				ehs::UInt_64 constVal = 0;
				const bool haveConstLiteral = constLiteral && ReadConstInit(compiler, lang, decl, 0, constVal);

				if (mods.isConst && !inCallable && !haveConstLiteral && !ScopeIsType(currentScope))
				{
					LangErr("Const '" + decl[1].GetValue() +
						"' needs a value that is known when compiling.");
					g_declParseFailed = true;
				}
				else if (haveConstLiteral && (!ScopeIsType(currentScope) || mods.isStatic))
				{
					ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + decl[1].GetValue()
						: decl[1].GetValue();
					Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)name, i);
					var.SetValueType(decl[0].GetValue());
					var.SetSize(constVal);
					var.SetAddress(18446744073709551615ull);
					ApplyDeclFlags(var, mods);
					compiler->AddSymbol((Symbol &&)var);
				}
				else if (currentScope->IsValid())
				{
					if (ScopeIsType(currentScope) && !classStatic)
					{
						Symbol member(SymbolType::MEMBER, currentScope->ToStr() + decl[1].GetValue(), i);
						member.SetValueType((ehs::Str_8 &&)typeName);
						member.SetReturnKind(ReturnKind::VALUE);
						if (decl.Size() > 2 && decl[2].GetValue() == "[")
						{
							if (!MemberArrayCount(compiler, decl))
							{
								LangErr("Array field '" + decl[1].GetValue() +
									"' needs a fixed count, as in Type name[4], and no initializer.");
								g_declParseFailed = true;
							}
							member.SetArray(true);
						}
						ApplyDeclFlags(member, mods);
						compiler->AddSymbol((Symbol &&)member);
					}
					else if (classStatic || !ScopeIsCallable(currentScope))
					{
						ehs::Str_8 name = classStatic ? currentScope->ToStr() + decl[1].GetValue()
							: currentScope->ToStr() + decl[1].GetValue();
						Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)name, i);
						var.SetValueType((ehs::Str_8 &&)typeName);
						ApplyDeclFlags(var, mods);
						compiler->AddSymbol((Symbol &&)var);
					}
				}
				else
				{
					Symbol var(SymbolType::VARIABLE, decl[1].GetValue(), i);
					var.SetValueType((ehs::Str_8 &&)typeName);
					ApplyDeclFlags(var, mods);
					compiler->AddSymbol((Symbol &&)var);
				}
			}
		}
		else if (decl[0].GetType() == TokenT::IDENTIFIER && DeclIsPointer(decl) && !ScopeIsType(currentScope) &&
			!ScopeIsCallable(currentScope))
			addPointerVariable(decl, mods, ptrConst, i);
		else if (decl[0].GetType() == TokenT::IDENTIFIER && decl.Size() >= 3 &&
			decl[1].GetValue() == "*" && decl[2].GetType() == TokenT::IDENTIFIER &&
			currentScope->IsValid() &&
			(currentScope->GetType() == ScopeType::CLASS || currentScope->GetType() == ScopeType::STRUCTURE))
		{
			ehs::Str_8 typeName = decl[0].GetValue();
			ehs::Str_8 memberName = currentScope->ToStr() + decl[2].GetValue();
			if (mods.isStatic)
			{
				Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)memberName, i);
				var.SetValueType((ehs::Str_8 &&)typeName);
				ApplyDeclFlags(var, mods);
				ApplyPointerConst(var, mods);
				if (ptrConst)
					var.SetConst(true);
				var.SetReturnKind(ReturnKind::POINTER);
				compiler->AddSymbol((Symbol &&)var);
			}
			else
			{
				Symbol member(SymbolType::MEMBER, (ehs::Str_8 &&)memberName, i);
				member.SetValueType((ehs::Str_8 &&)typeName);
				member.SetSize(8);
				member.SetReturnKind(ReturnKind::POINTER);
				if (decl.Size() > 3 && decl[3].GetValue() == "[")
				{
					if (!MemberArrayCount(compiler, decl))
					{
						LangErr("Array field '" + decl[2].GetValue() +
							"' needs a fixed count, as in Type name[4], and no initializer.");
						g_declParseFailed = true;
					}
					member.SetArray(true);
				}
				ApplyDeclFlags(member, mods);
				ApplyPointerConst(member, mods);
				if (ptrConst)
					member.SetConst(true);
				compiler->AddSymbol((Symbol &&)member);
			}
		}
		else if (decl[0].GetType() == TokenT::KEYWORD && decl.Size() >= 2 && decl[1].GetType() == TokenT::IDENTIFIER)
		{
			const ehs::Str_8 &kw = decl[0].GetValue();
			if (kw == "Namespace")
			{
				if (!rootScope.IsValid())
				{
					rootScope = Scope(decl[1].GetValue(), ScopeType::NAMESPACE);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(decl[1].GetValue(), ScopeType::NAMESPACE);
					pushDeclScope();
				}
			}
			else if (kw == "Class" || kw == "Interface")
			{
				ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + decl[1].GetValue() : decl[1].GetValue();
				ehs::Str_8 className = name;
				Symbol *imported = compiler->GetSymbol(SymbolType::CLASS, className);
				const bool reopen = imported && imported->IsExternal();
				if (!reopen)
				{
					Symbol cls(SymbolType::CLASS, (ehs::Str_8 &&)name, i);

					// Class Name : Parent
					// Class Name : Parent, IFace, IFace2
					if (decl.Size() >= 4 && decl[2].GetValue() == ":")
					{
						bool firstParent = true;
						for (ehs::UInt_64 pi = 3; pi < decl.Size(); ++pi)
						{
							if (decl[pi].GetValue() == ",")
								continue;
							if (decl[pi].GetType() != TokenT::IDENTIFIER && decl[pi].GetType() != TokenT::TYPE)
							{
								LangErr("Invalid parent list for '" + decl[1].GetValue() + "'.");
								g_declParseFailed = true;
								break;
							}
							ehs::Str_8 parent = decl[pi].GetValue();
							if (firstParent)
							{
								cls.SetParentName((ehs::Str_8 &&)parent);
								firstParent = false;
							}
							else
							{
								AddExtraParent(className, parent);
								/* A library stores the other parents of a class as its parameters. */
								cls.AddParam(SymbolParam(parent, {}, false, false));
							}
						}
					}

					ApplyDeclFlags(cls, mods);
					if (kw == "Interface")
					{
						g_interfaces.Push(cls.GetName());
						cls.SetPure(true);
					}
					compiler->AddSymbol((Symbol &&)cls);
				}

				if (!rootScope.IsValid())
				{
					rootScope = Scope(decl[1].GetValue(), ScopeType::CLASS);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(decl[1].GetValue(), ScopeType::CLASS);
					pushDeclScope();
				}
			}
			else if (kw == "Struct")
			{
				if (decl.Size() >= 3 && decl[2].GetValue() == ":")
				{
					LangErr("A struct cannot inherit.");
					g_declParseFailed = true;
				}
				if (currentScope->IsValid())
					compiler->AddSymbol({SymbolType::STRUCTURE, currentScope->ToStr() + decl[1].GetValue(), i});
				else
					compiler->AddSymbol({SymbolType::STRUCTURE, decl[1].GetValue(), i});

				if (!rootScope.IsValid())
				{
					rootScope = Scope(decl[1].GetValue(), ScopeType::STRUCTURE);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(decl[1].GetValue(), ScopeType::STRUCTURE);
					pushDeclScope();
				}
			}
			else if (kw == "Enum")
			{
				/* Enum Name : UInt_8 { A, B = 5, C } → constants that carry no storage */
				ehs::Str_8 enumName = decl[1].GetValue();
				/* The enum of a class template already has its full name. A class is a scope for it like a
				   namespace, so the name is the path that a program writes. */
				if (!enumName.Contains("::") && currentScope->IsValid())
				{
					const ehs::Str_8 scope = currentScope->ToStr();
					enumName = {};
					for (ehs::UInt_64 c = 0; c < scope.Size(); ++c)
					{
						if (scope[c] == '.')
							enumName += "::";
						else
							enumName.Push(scope[c]);
					}
					enumName += decl[1].GetValue();
				}
				bool opens = false;
				ehs::Str_8 base;
				if (!ReadEnumHead(lang, decl, enumName, base, opens))
					g_declParseFailed = true;
				ehs::UInt_64 bodyStart = i;
				if (!opens && i + 1 < lines.Size() && lines[i + 1].Size() && lines[i + 1][0].GetValue() == "{")
					bodyStart = i + 1;
				const ehs::UInt_64 bodyEnd = FindBodyEnd(lines, bodyStart);
				if (!AddEnumValues(compiler, lang, lines, bodyStart, bodyEnd, enumName, base, mods))
					g_declParseFailed = true;
				/* The brace on the line of the name is counted, and its end is skipped here. */
				if (opens && encapsulators)
					--encapsulators;
				i = bodyEnd;
			}
		}
		else if (currentScope->GetType() == ScopeType::CLASS && decl.Size() >= 4 &&
			(decl[0].GetType() == TokenT::UNARY_OPERATOR || decl[0].GetType() == TokenT::COMPOUND_OPERATOR) &&
			decl[0].GetValue() == "~" &&
			(decl[1].GetType() == TokenT::IDENTIFIER || decl[1].GetType() == TokenT::TYPE) &&
			decl[2].GetValue() == "(" && decl[decl.End()].GetValue() == ")")
		{
			ehs::Str_8 className = currentScope->GetName();
			if (decl[1].GetValue() != className)
			{
				LangErr("Destructor '~" + decl[1].GetValue() +
					"' does not match class '" + className + "'.");
				g_declParseFailed = true;
				continue;
			}
			if (decl.Size() != 4)
			{
				LangErr("Destructor '~" + className + "' takes no parameters.");
				g_declParseFailed = true;
				continue;
			}
			ehs::Str_8 base = currentScope->ToStr() + "~" + className;
			if (mods.isConst || methodConst)
			{
				LangErr("Destructors cannot be Const.");
				g_declParseFailed = true;
				continue;
			}
			if (HasLocalSymbol(compiler, SymbolType::DESTRUCTOR, base))
			{
				LangErr("Class '" + className + "' already has a destructor.");
				g_declParseFailed = true;
				continue;
			}
			Symbol dtor(SymbolType::DESTRUCTOR, (ehs::Str_8 &&)base, i);
			FillFunctionSignature(dtor, decl);
			ApplyDeclFlags(dtor, mods);
			compiler->AddSymbol((Symbol &&)dtor);

			ehs::Str_8 scopeName = currentScope->ToStr() + "~" + className;
			if (!rootScope.IsValid())
			{
				rootScope = Scope((ehs::Str_8 &&)scopeName, ScopeType::DESTRUCTOR);
				pushDeclScope();
			}
			else
			{
				currentScope = currentScope->AddChild((ehs::Str_8 &&)scopeName, ScopeType::DESTRUCTOR);
				pushDeclScope();
			}
		}
		else if (currentScope->GetType() == ScopeType::CLASS && decl[0].GetType() == TokenT::IDENTIFIER &&
			decl.Size() >= 3 && decl[1].GetValue() == "(" && decl[decl.End()].GetValue() == ")")
		{
			if (mods.isConst || methodConst)
			{
				LangErr("Constructors cannot be Const.");
				g_declParseFailed = true;
				continue;
			}
			ehs::Str_8 base = currentScope->IsValid() ? currentScope->ToStr() + decl[0].GetValue() : decl[0].GetValue();
			ehs::Str_8 name = UniqueSymbolName(compiler, SymbolType::CONSTRUCTOR, base);
			ehs::Str_8 scopeName = name;
			Symbol ctor(SymbolType::CONSTRUCTOR, (ehs::Str_8 &&)name, i);
			FillFunctionSignature(ctor, decl);
			ApplyDeclFlags(ctor, mods);
			compiler->AddSymbol((Symbol &&)ctor);

			if (!rootScope.IsValid())
			{
				rootScope = Scope((ehs::Str_8 &&)scopeName, ScopeType::CONSTRUCTOR);
				pushDeclScope();
			}
			else
			{
				currentScope = currentScope->AddChild((ehs::Str_8 &&)scopeName, ScopeType::CONSTRUCTOR);
				pushDeclScope();
			}
		}
	}
}

void EmitBytes(Section *sect, const ehs::Byte *bytes, ehs::UInt_64 size)
{
	sect->Push(bytes, size);
}

void EmitU8(Section *sect, ehs::UInt_8 value)
{
	sect->Push(value);
}


void EmitU32(Section *sect, ehs::UInt_32 value)
{
	sect->Push((ehs::Byte *)&value, sizeof(value));
}

void EmitU64(Section *sect, ehs::UInt_64 value)
{
	sect->Push((ehs::Byte *)&value, sizeof(value));
}

// push rbp; mov rbp, rsp
void EmitPrologue(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitPrologue(sect); return; }
	EmitU8(sect, 0x55);
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x89);
	EmitU8(sect, 0xE5);
}

// mov rsp, rbp; pop rbp; ret
void EmitEpilogue(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitEpilogue(sect); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x89);
	EmitU8(sect, 0xEC);
	EmitU8(sect, 0x5D);
	EmitU8(sect, 0xC3);
}

// sub rsp, imm32
void EmitSubRspImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitSubSpImm32(sect, imm); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x81);
	EmitU8(sect, 0xEC);
	EmitU32(sect, imm);
}

// add rsp, imm32
void EmitAddRspImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitAddSpImm32(sect, imm); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x81);
	EmitU8(sect, 0xC4);
	EmitU32(sect, imm);
}

// mov [rsp+disp], rax
void EmitStoreRaxToRspDisp(Section *sect, ehs::UInt_32 disp)
{
	if (EmitIsAArch64())
	{
		/* str x0, [sp, #disp] — disp 8-byte aligned, < 32768 */
		ehs::UInt_32 imm = (disp / 8) & 0xFFF;
		A64_EmitInsn(sect, 0xF9000000u | (imm << 10) | (31u << 5));
		return;
	}
	if (disp < 0x80)
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0x44); EmitU8(sect, 0x24);
		EmitU8(sect, (ehs::UInt_8)disp);
		return;
	}
	EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0x84); EmitU8(sect, 0x24);
	EmitU32(sect, disp);
}

// mov rax, imm64
void EmitMovRaxImm64(Section *sect, ehs::UInt_64 imm)
{
	if (EmitIsAArch64()) { A64_EmitMovX0Imm64(sect, imm); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0xB8);
	EmitU64(sect, imm);
}

// mov eax, imm32
void EmitMovEaxImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitMovW0Imm32(sect, imm); return; }
	EmitU8(sect, 0xB8);
	EmitU32(sect, imm);
}

// mov rdi, rax
void EmitMovRdiRax(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitMovX0X0(sect); return; } // x0 is both accumulator and arg0
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x89);
	EmitU8(sect, 0xC7);
}

// xor edi, edi
void EmitXorEdi(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitXorX0(sect); return; }
	EmitU8(sect, 0x31);
	EmitU8(sect, 0xFF);
}

// syscall
void EmitSyscall(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitSyscall(sect); return; }
	EmitU8(sect, 0x0F);
	EmitU8(sect, 0x05);
}

// mov rdi, imm32
void EmitMovEdiImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitMovW0Imm32(sect, imm); return; }
	EmitU8(sect, 0xBF);
	EmitU32(sect, imm);
}

// mov rsi, imm64
void EmitMovRsiImm64(Section *sect, ehs::UInt_64 imm)
{
	if (EmitIsAArch64()) { A64_EmitMovXImm64(sect, 1, imm); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0xBE);
	EmitU64(sect, imm);
}

// ModRM + disp for [rbp - offset]; uses disp8 when possible, else disp32.
void EmitRbpDisp(Section *sect, ehs::UInt_8 regField, ehs::UInt_32 offset)
{
	ehs::SInt_32 disp = -((ehs::SInt_32)offset);
	if (disp >= -128 && disp <= 127)
	{
		EmitU8(sect, (ehs::UInt_8)(0x40 | ((regField & 7) << 3) | 0x05));
		EmitU8(sect, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(sect, (ehs::UInt_8)(0x80 | ((regField & 7) << 3) | 0x05));
		EmitU32(sect, (ehs::UInt_32)disp);
	}
}

/* Positive [rbp+disp] — incoming stack arguments above the saved frame. */
void EmitRbpPlusDisp(Section *sect, ehs::UInt_8 regField, ehs::UInt_32 disp)
{
	if (disp < 0x80)
	{
		EmitU8(sect, (ehs::UInt_8)(0x40 | ((regField & 7) << 3) | 0x05));
		EmitU8(sect, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(sect, (ehs::UInt_8)(0x80 | ((regField & 7) << 3) | 0x05));
		EmitU32(sect, disp);
	}
}

ehs::UInt_8 MaxRegArgs(bool sysv)
{
	/* AAPCS64: x0–x7. SysV x64: 6. Win64: 4. */
	if (EmitIsAArch64())
		return 8;
	return sysv ? 6 : 4;
}

void EmitStoreLocalFromRax(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size);

/* Copy an incoming stack argument ([rbp+home] / [x29,#home]) into a local. */
void EmitStoreStackArgToLocal(Section *text, ehs::UInt_32 homeOff, ehs::UInt_32 localOff, ehs::UInt_32 size)
{
	if (EmitIsAArch64())
	{
		/* ldr x0, [x29, #homeOff] — homeOff is 8-byte aligned, < 4096. */
		ehs::UInt_32 imm = (homeOff / 8) & 0xFFF;
		A64_EmitInsn(text, 0xF9400000u | (imm << 10) | (29u << 5) | 0u);
		A64_EmitStoreLocalFromX0(text, localOff, (ehs::UInt_8)(size > 8 ? 8 : size));
		return;
	}

	/* Integer args occupy 8-byte slots; load qword then narrow-store. */
	EmitU8(text, 0x48);
	EmitU8(text, 0x8B);
	EmitRbpPlusDisp(text, 0, homeOff);
	EmitStoreLocalFromRax(text, localOff, (ehs::UInt_8)(size > 8 ? 8 : size));
}

// lea rsi, [rbp - offset]
void EmitLeaRsiLocal(Section *sect, ehs::UInt_32 offset)
{
	if (EmitIsAArch64()) { A64_EmitLeaLocal(sect, 1, offset); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x8D);
	EmitRbpDisp(sect, 6, offset);
}

// mov edx, imm32
void EmitMovEdxImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitMovXImm64(sect, 2, imm); return; }
	EmitU8(sect, 0xBA);
	EmitU32(sect, imm);
}

// call rel32
void EmitCallRel32(Section *sect, ehs::SInt_32 rel)
{
	if (EmitIsAArch64()) { A64_EmitCallRel26(sect, rel); return; }
	EmitU8(sect, 0xE8);
	EmitU32(sect, (ehs::UInt_32)rel);
}

// jmp rel32
void EmitJmpRel32(Section *sect, ehs::SInt_32 rel)
{
	if (EmitIsAArch64()) { A64_EmitBRel26(sect, rel); return; }
	EmitU8(sect, 0xE9);
	EmitU32(sect, (ehs::UInt_32)rel);
}

// jge rel32 (0F 8D)
void EmitJgeRel32(Section *sect, ehs::SInt_32 rel)
{
	if (EmitIsAArch64()) { A64_EmitBCond(sect, 0xA, rel); return; } // GE
	EmitU8(sect, 0x0F);
	EmitU8(sect, 0x8D);
	EmitU32(sect, (ehs::UInt_32)rel);
}

// je rel32 (0F 84)
void EmitJeRel32(Section *sect, ehs::SInt_32 rel)
{
	if (EmitIsAArch64()) { A64_EmitBCond(sect, 0x0, rel); return; } // EQ
	EmitU8(sect, 0x0F);
	EmitU8(sect, 0x84);
	EmitU32(sect, (ehs::UInt_32)rel);
}

// movzx eax, BYTE PTR [rbp - offset]
void EmitLoadLocalZx(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	if (EmitIsAArch64()) { A64_EmitLoadLocalZx(sect, offset, size); return; }
	if (size == 1)
	{
		EmitU8(sect, 0x0F);
		EmitU8(sect, 0xB6);
		EmitRbpDisp(sect, 0, offset);
	}
	else if (size == 2)
	{
		EmitU8(sect, 0x0F);
		EmitU8(sect, 0xB7);
		EmitRbpDisp(sect, 0, offset);
	}
	else if (size == 4)
	{
		EmitU8(sect, 0x8B);
		EmitRbpDisp(sect, 0, offset);
	}
	else
	{
		EmitU8(sect, 0x48);
		EmitU8(sect, 0x8B);
		EmitRbpDisp(sect, 0, offset);
	}
}

// mov [rbp - offset], al/ax/eax/rax from value in rax
void EmitStoreLocalFromRax(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	if (EmitIsAArch64()) { A64_EmitStoreLocalFromX0(sect, offset, size); return; }
	if (size == 1)
	{
		EmitU8(sect, 0x88);
		EmitRbpDisp(sect, 0, offset);
	}
	else if (size == 2)
	{
		EmitU8(sect, 0x66);
		EmitU8(sect, 0x89);
		EmitRbpDisp(sect, 0, offset);
	}
	else if (size == 4)
	{
		EmitU8(sect, 0x89);
		EmitRbpDisp(sect, 0, offset);
	}
	else
	{
		EmitU8(sect, 0x48);
		EmitU8(sect, 0x89);
		EmitRbpDisp(sect, 0, offset);
	}
}

// mov BYTE/DWORD PTR [rbp - offset], imm
void EmitStoreLocalImm(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size, ehs::UInt_64 value)
{
	if (EmitIsAArch64()) { A64_EmitStoreLocalImm(sect, offset, size, value); return; }
	if (size == 1)
	{
		EmitU8(sect, 0xC6);
		EmitRbpDisp(sect, 0, offset);
		EmitU8(sect, (ehs::UInt_8)value);
	}
	else if (size == 4)
	{
		EmitU8(sect, 0xC7);
		EmitRbpDisp(sect, 0, offset);
		EmitU32(sect, (ehs::UInt_32)value);
	}
	else if (size == 8)
	{
		EmitMovRaxImm64(sect, value);
		EmitStoreLocalFromRax(sect, offset, 8);
	}
	else
	{
		EmitMovEaxImm32(sect, (ehs::UInt_32)value);
		EmitStoreLocalFromRax(sect, offset, size);
	}
}

// add eax, imm32
void EmitAddEaxImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitAddW0Imm32(sect, imm); return; }
	EmitU8(sect, 0x05);
	EmitU32(sect, imm);
}

// add eax, ecx
void EmitAddEaxEcx(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitAddW0W1(sect); return; }
	EmitU8(sect, 0x01);
	EmitU8(sect, 0xC8);
}

// inc BYTE/DWORD PTR [rbp - offset]
void EmitIncLocal(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	if (EmitIsAArch64()) { A64_EmitIncLocal(sect, offset, size); return; }
	if (size == 1)
	{
		EmitU8(sect, 0xFE);
		EmitRbpDisp(sect, 0, offset);
	}
	else
	{
		EmitU8(sect, 0xFF);
		EmitRbpDisp(sect, 0, offset);
	}
}

// mov ecx, ... from local; cmp eax, ecx
void EmitCmpEaxLocal(Section *sect, ehs::UInt_32 offset, ehs::UInt_8 size)
{
	if (EmitIsAArch64()) { A64_EmitCmpX0Local(sect, offset, size); return; }
	if (size == 1)
	{
		EmitU8(sect, 0x0F);
		EmitU8(sect, 0xB6);
		EmitRbpDisp(sect, 1, offset);
	}
	else
	{
		EmitU8(sect, 0x8B);
		EmitRbpDisp(sect, 1, offset);
	}

	EmitU8(sect, 0x39);
	EmitU8(sect, 0xC8);
}

struct LocalVar
{
	ehs::Str_8 name;
	ehs::Str_8 typeName;
	ehs::UInt_32 offset;
	ehs::UInt_32 size;
	/* Watch/DWARF type, e.g. UInt_8[10]. Empty → use typeName. */
	ehs::Str_8 dbgType;
	bool isPtr = false;
	bool isConst = false;
	bool pointeeConst = false;
	bool isStatic = false;
	bool isGlobalObj = false;
	bool isClassVal = false;
	bool isRef = false;
	bool isArrayPtr = false;
	bool isFnPtr = false;
	bool hasConstValue = false;
	ehs::UInt_64 constValue = 0;
	ehs::Str_8 staticName;
	ehs::Str_8 fnPtrSym;
	/* Frame slot that is 1 while a temporary holds a constructed object. 0 → not tracked. */
	ehs::UInt_32 liveOff = 0;
	/* The object now belongs to another variable, which destroys it. */
	bool handedOver = false;
};

ehs::Str_8 StackArrayDebugType(const ehs::Str_8 &elemType, ehs::UInt_32 bytes)
{
	ehs::Str_8 t = elemType.Size() ? elemType : ehs::Str_8("UInt_8");
	t += "[";
	t += ehs::Str_8::FromNum(bytes);
	t += "]";
	return t;
}

LocalVar *FindLocal(ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	/* Most recent declaration wins (block shadowing). Braced scopes pop locals on exit. */
	for (ehs::UInt_64 i = locals.Size(); i > 0; --i)
		if (locals[i - 1].name == name)
			return &locals[i - 1];

	return nullptr;
}

bool BindGlobalClassReceiver(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name);

ehs::UInt_8 PrimitiveSize(const Language *lang, const ehs::Str_8 &typeName);

bool NameEndsWith(const ehs::Str_8 &name, const ehs::Str_8 &suffix)
{
	if (name.Size() < suffix.Size())
		return false;

	for (ehs::UInt_64 i = 0; i < suffix.Size(); ++i)
		if (name[name.Size() - suffix.Size() + i] != suffix[i])
			return false;

	return true;
}

bool TypeNameIsArray(const ehs::Str_8 &typeName)
{
	if (typeName == "[]")
		return true;
	return typeName.Size() > 2 && NameEndsWith(typeName, "[]");
}

ehs::Str_8 MakeArrayTypeName(const Language *lang, const ehs::Str_8 &elemType)
{
	/* Signed bytes and enums keep their type, and with it their sign and their overloads. */
	if (lang && lang->GetPrimitive(elemType) && PrimitiveSize(lang, elemType) <= 1 && elemType != "SInt_8" &&
		!EnumOf(lang, elemType))
		return ehs::Str_8("[]");
	ehs::Str_8 t = elemType;
	t += "[]";
	return t;
}

ehs::UInt_8 ArrayElemSizeFromTypeName(const Language *lang, const ehs::Str_8 &arrayType)
{
	if (!TypeNameIsArray(arrayType) || arrayType == "[]")
		return 1;
	ehs::Str_8 elem(&arrayType[0], arrayType.Size() - 2);
	if (elem.Size() && elem[elem.Size() - 1] == '*')
		return 8;
	ehs::UInt_8 sz = PrimitiveSize(lang, elem);
	return sz ? sz : 1;
}

/* Match short name to mangled symbol: exact, or final "::name" / ".name" component only. */
bool NameEndsWithSep(const ehs::Str_8 &full, ehs::Char_8 sep, const ehs::Str_8 &name)
{
	if (full.Size() < name.Size() + 1)
		return false;
	if (full[full.Size() - name.Size() - 1] != sep)
		return false;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
		if (full[full.Size() - name.Size() + i] != name[i])
			return false;
	return true;
}

bool SymbolNameMatches(const ehs::Str_8 &full, const ehs::Str_8 &name)
{
	if (full == name)
		return true;
	if (NameEndsWithSep(full, '.', name))
		return true;
	if (full.Size() >= name.Size() + 2 &&
		full[full.Size() - name.Size() - 2] == ':' &&
		full[full.Size() - name.Size() - 1] == ':')
	{
		for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
			if (full[full.Size() - name.Size() + i] != name[i])
				return false;
		return true;
	}
	return false;
}

ehs::Str_8 MemberShortName(const ehs::Str_8 &fullName)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < fullName.Size(); ++i)
		if (fullName[i] == '.')
			cut = i + 1;

	if (!cut)
		return fullName;

	return ehs::Str_8(&fullName[cut], fullName.Size() - cut);
}

ehs::Str_8 CtorClassName(const ehs::Str_8 &ctorName)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < ctorName.Size(); ++i)
		if (ctorName[i] == '.')
			cut = i;

	if (!cut)
		return ctorName;

	return ehs::Str_8(&ctorName[0], cut);
}

bool CtorBelongsToClass(Compiler *compiler, Symbol *sym, const ehs::Str_8 &className)
{
	if (!sym || sym->GetType() != SymbolType::CONSTRUCTOR)
		return false;
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	ehs::Str_8 ctorOwner = CtorClassName(StripOverloadSuffix(sym->GetName()));
	if (cls || ctorOwner == className)
		return ctorOwner == owner || ctorOwner == className;
	if (NameEndsWithSep(ctorOwner, '.', owner) || NameEndsWithSep(ctorOwner, '.', className))
		return true;
	if (ctorOwner.Size() >= owner.Size() + 2 &&
		ctorOwner[ctorOwner.Size() - owner.Size() - 2] == ':' &&
		ctorOwner[ctorOwner.Size() - owner.Size() - 1] == ':')
	{
		bool match = true;
		for (ehs::UInt_64 i = 0; i < owner.Size(); ++i)
			if (ctorOwner[ctorOwner.Size() - owner.Size() + i] != owner[i])
				match = false;
		if (match)
			return true;
	}
	return false;
}

Symbol *FindClassByName(Compiler *compiler, const ehs::Str_8 &typeName)
{
	Symbol *exact = compiler->GetSymbol(SymbolType::CLASS, typeName);
	if (exact)
		return exact;

	exact = compiler->GetSymbol(SymbolType::STRUCTURE, typeName);
	if (exact)
		return exact;

	ehs::UInt_64 shortStart = 0;
	for (ehs::UInt_64 i = 0; i < typeName.Size(); ++i)
	{
		if (typeName[i] == '.')
			shortStart = i + 1;
		else if (typeName[i] == ':' && i + 1 < typeName.Size() && typeName[i + 1] == ':')
		{
			shortStart = i + 2;
			++i;
		}
	}
	ehs::Str_8 shortName = shortStart ? ehs::Str_8(&typeName[shortStart], typeName.Size() - shortStart) : typeName;

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Array<ehs::UInt_32> classIds;
	ehs::Array<ehs::UInt_32> structIds;
	compiler->CollectByShortName(SymbolType::CLASS, shortName, classIds);
	compiler->CollectByShortName(SymbolType::STRUCTURE, shortName, structIds);
	for (ehs::UInt_64 i = 0; i < structIds.Size(); ++i)
		classIds.Push(structIds[i]);
	ehs::UInt_32 best = 0xFFFFFFFFu;
	Symbol *found = nullptr;
	bool foundVisible = false;
	for (ehs::UInt_64 i = 0; i < classIds.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[classIds[i]];
		if (!SymbolNameMatches(sym->GetName(), typeName))
			continue;
		const ehs::Str_8 ns = CallableNamespaceOf(sym->GetName());
		const bool visible = ns.Size() && NamespaceVisibleUnscoped(ns);
		if (visible == foundVisible ? classIds[i] < best : visible)
		{
			best = classIds[i];
			found = sym;
			foundVisible = visible;
		}
	}
	return found;
}

bool NameHasPrefix(const ehs::Str_8 &full, const ehs::Str_8 &prefix)
{
	if (full.Size() < prefix.Size())
		return false;
	for (ehs::UInt_64 i = 0; i < prefix.Size(); ++i)
		if (full[i] != prefix[i])
			return false;
	return true;
}

bool IsEnumTypeName(Compiler *compiler, const ehs::Str_8 &typeName)
{
	if (!compiler || !typeName.Size())
		return false;
	ehs::Str_8 prefix = typeName + "::";
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		if ((*symbols)[i].GetType() != SymbolType::VARIABLE)
			continue;
		ehs::Str_8 full = (*symbols)[i].GetName();
		if (NameHasPrefix(full, prefix))
			return true;
		for (ehs::UInt_64 c = 0; c + 1 < full.Size(); ++c)
		{
			if (full[c] != ':' || full[c + 1] != ':' || c < typeName.Size())
				continue;
			ehs::Str_8 owner(&full[c - typeName.Size()], typeName.Size());
			if (owner != typeName)
				continue;
			if (c == typeName.Size() || full[c - typeName.Size() - 1] == '.' ||
				(c >= typeName.Size() + 2 && full[c - typeName.Size() - 1] == ':' &&
					full[c - typeName.Size() - 2] == ':'))
				return true;
		}
	}
	return false;
}

bool IsKnownTypeName(Compiler *compiler, const Language *lang, ehs::Str_8 typeName)
{
	if (!typeName.Size() || typeName == "*" || typeName == "[]" || typeName == "*[]")
		return true;
	if (TypeNameIsArray(typeName) && typeName.Size() >= 2)
		typeName = ehs::Str_8(&typeName[0], typeName.Size() - 2);
	while (typeName.Size() && typeName[typeName.Size() - 1] == '*')
		typeName = ehs::Str_8(&typeName[0], typeName.Size() - 1);
	if (!typeName.Size())
		return true;
	if (lang && lang->GetPrimitive(typeName))
		return true;
	if (FindClassByName(compiler, typeName))
		return true;
	return IsEnumTypeName(compiler, typeName);
}

bool RequireKnownType(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName)
{
	if (IsKnownTypeName(compiler, lang, typeName))
		return true;
	LangErr("Unknown type '" + typeName + "'.");
	return false;
}

void ValidateRegisteredTypes(Compiler *compiler, const Language *lang)
{
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->IsExternal())
			continue;
		SymbolType kind = sym->GetType();
		if (kind != SymbolType::VARIABLE && kind != SymbolType::MEMBER &&
			kind != SymbolType::FUNCTION && kind != SymbolType::METHOD)
			continue;
		if (sym->GetName().Size() && sym->GetName()[0] == '$')
			continue;
		if (sym->GetValueType().Size() && !RequireKnownType(compiler, lang, sym->GetValueType()))
		{
			g_declParseFailed = true;
			SetErrorLine(sym->GetLine());
		}
		const ehs::Array<SymbolParam> &params = sym->GetParams();
		for (ehs::UInt_64 p = 0; p < params.Size(); ++p)
		{
			if (!RequireKnownType(compiler, lang, params[p].typeName))
			{
				g_declParseFailed = true;
				SetErrorLine(sym->GetLine());
			}
		}
	}
}

Symbol *FindMemberInTypeOnly(Compiler *compiler, const ehs::Str_8 &typeName, const ehs::Str_8 &memberName)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Array<ehs::UInt_32> ids;
	compiler->CollectByShortName(SymbolType::MEMBER, memberName, ids);
	for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[ids[i]];
		if (MemberShortName(sym->GetName()) != memberName)
			continue;
		if (!IsOwnMemberOf(sym->GetName(), typeName))
			continue;
		return sym;
	}

	return nullptr;
}

Symbol *FindMember(Compiler *compiler, const ehs::Str_8 &typeName, const ehs::Str_8 &memberName)
{
	Symbol *typeSym = FindClassByName(compiler, typeName);
	ehs::Str_8 current = typeSym ? typeSym->GetName() : typeName;

	for (ehs::UInt_64 guard = 0; guard < 64; ++guard)
	{
		Symbol *member = FindMemberInTypeOnly(compiler, current, memberName);
		if (member)
			return member;

		ehs::Vector<ehs::Str_8> *extras = FindExtraParents(current);
		if (extras)
		{
			for (ehs::UInt_64 i = 0; i < extras->Size(); ++i)
			{
				Symbol *extraMember = FindMember(compiler, (*extras)[i], memberName);
				if (extraMember)
					return extraMember;
			}
		}

		Symbol *cls = FindClassByName(compiler, current);
		if (!cls || !cls->GetParentName().Size())
			break;

		Symbol *parent = FindClassByName(compiler, cls->GetParentName());
		if (!parent)
			break;
		current = parent->GetName();
	}

	return nullptr;
}

Symbol *FindConstructor(Compiler *compiler, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Str_8 shortName = MemberShortName(className);
	ehs::Array<ehs::UInt_32> ids;
	compiler->CollectByShortName(SymbolType::CONSTRUCTOR, shortName, ids);
	for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[ids[i]];
		if (CtorBelongsToClass(compiler, sym, className))
			return sym;
	}

	return nullptr;
}

Symbol *FindDestructor(Compiler *compiler, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	ehs::Str_8 want = owner + ".~" + MemberShortName(owner);
	if (owner.Contains("::"))
	{
		ehs::UInt_64 cut = 0;
		for (ehs::UInt_64 i = 0; i + 1 < owner.Size(); ++i)
			if (owner[i] == ':' && owner[i + 1] == ':')
				cut = i + 2;
		want = owner + ".~" + ehs::Str_8(&owner[cut], owner.Size() - cut);
	}
	Symbol *exact = compiler->GetSymbol(SymbolType::DESTRUCTOR, want);
	if (exact)
		return exact;

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Str_8 dtorShort = ehs::Str_8("~") + MemberShortName(owner);
	ehs::Array<ehs::UInt_32> ids;
	compiler->CollectByShortName(SymbolType::DESTRUCTOR, dtorShort, ids);
	for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[ids[i]];
		const ehs::Str_8 &bare = sym->GetName();
		if (bare == want || CtorClassName(bare) == owner)
			return sym;
	}
	return nullptr;
}

bool ClassIsOrDerivesFrom(Compiler *compiler, Symbol *cls, Symbol *base)
{
	if (!cls || !base)
		return false;

	Symbol *current = cls;
	for (ehs::UInt_64 guard = 0; guard < 64 && current; ++guard)
	{
		if (current->GetId() == base->GetId() || current->GetName() == base->GetName())
			return true;

		ehs::Vector<ehs::Str_8> *extras = FindExtraParents(current->GetName());
		if (extras)
		{
			for (ehs::UInt_64 i = 0; i < extras->Size(); ++i)
			{
				Symbol *extra = FindClassByName(compiler, (*extras)[i]);
				if (extra && ClassIsOrDerivesFrom(compiler, extra, base))
					return true;
			}
		}

		if (!current->GetParentName().Size())
			break;

		current = FindClassByName(compiler, current->GetParentName());
	}

	return false;
}

void CollectInheritanceIds(Compiler *compiler, Symbol *cls, ehs::Array<ehs::UInt_64> &outIds)
{
	Symbol *current = cls;
	for (ehs::UInt_64 guard = 0; guard < 64 && current; ++guard)
	{
		outIds.Push(current->GetId());
		if (!current->GetParentName().Size())
			break;
		current = FindClassByName(compiler, current->GetParentName());
	}
}

static bool TypeNameEndsPointer(const ehs::Str_8 &typeName)
{
	return typeName.Size() && typeName[typeName.Size() - 1] == '*';
}

static bool EvalConstTokens(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &toks,
	ehs::UInt_64 from, ehs::UInt_64 to, ehs::SInt_64 &out);

static ehs::SInt_32 FloatOpPrec(const ehs::Str_8 &op);

/* A constant, and its enum when it has one. */
struct ConstVal
{
	ehs::SInt_64 bits = 0;
	const Primitive *enumType = nullptr;
};

static bool EvalConstBinary(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &toks,
	ehs::UInt_64 &at, ehs::UInt_64 to, ehs::SInt_32 minPrec, ConstVal &out);

static bool EvalConstPrimary(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &toks,
	ehs::UInt_64 &at, ehs::UInt_64 to, ConstVal &out)
{
	if (at >= to)
		return false;
	if (toks[at].GetValue() == "(")
	{
		const ehs::UInt_64 open = at++;
		ehs::SInt_64 depth = 1;
		while (at < to && depth)
		{
			if (toks[at].GetValue() == "(")
				++depth;
			else if (toks[at].GetValue() == ")")
				--depth;
			++at;
		}
		if (depth)
			return false;
		ehs::UInt_64 inner = open + 1;
		return EvalConstBinary(compiler, locals, toks, inner, at - 1, 1, out) && inner == at - 1;
	}
	if (toks[at].GetValue() == "-" || toks[at].GetValue() == "+")
	{
		const bool neg = toks[at].GetValue() == "-";
		++at;
		if (!EvalConstPrimary(compiler, locals, toks, at, to, out))
			return false;
		if (neg)
			out.bits = (ehs::SInt_64)(0 - (ehs::UInt_64)out.bits);
		out.enumType = nullptr;
		return true;
	}
	if (toks[at].GetValue() == "~")
	{
		++at;
		if (!EvalConstPrimary(compiler, locals, toks, at, to, out))
			return false;
		out.bits = ~out.bits;
		/* The result is a value of the enum too, so it has no bits above the size of the enum. */
		if (out.enumType && out.enumType->GetSignedness() == Signedness::UNSIGNED && out.enumType->GetByteDepth() < 8)
			out.bits &= ((ehs::SInt_64)1 << (out.enumType->GetByteDepth() * 8)) - 1;
		return true;
	}
	if (toks[at].GetType() == TokenT::NUMBER || toks[at].GetType() == TokenT::CHARACTER)
	{
		if (toks[at].GetType() == TokenT::NUMBER && toks[at].GetValue().Contains("."))
			return false;
		bool ok = false;
		out.bits = (ehs::SInt_64)ParseLiteral(toks[at], ok);
		++at;
		return ok;
	}
	if (toks[at].GetType() != TokenT::IDENTIFIER && toks[at].GetType() != TokenT::TYPE)
		return false;
	ehs::Str_8 name = toks[at].GetValue();
	++at;
	while (at + 1 < to && toks[at].GetValue() == "::" &&
		(toks[at + 1].GetType() == TokenT::IDENTIFIER || toks[at + 1].GetType() == TokenT::TYPE))
	{
		name = name + "::" + toks[at + 1].GetValue();
		at += 2;
	}
	if (locals)
	{
		LocalVar *local = FindLocal(*locals, name);
		if (local && local->hasConstValue)
		{
			out.bits = (ehs::SInt_64)local->constValue;
			out.enumType = EnumOf(g_pathLang, local->typeName);
			return true;
		}
	}
	Symbol *global = compiler ? FindGlobalVariable(compiler, name) : nullptr;
	if (global && global->GetAddress() == 18446744073709551615ull && !TypeIsFloat(global->GetValueType()))
	{
		out.bits = (ehs::SInt_64)global->GetSize();
		out.enumType = EnumOf(g_pathLang, ConstTypeName(global));
		return true;
	}
	return false;
}

/* The operators from minPrec up, with the precedence they have in any other expression. */
static bool EvalConstBinary(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &toks,
	ehs::UInt_64 &at, ehs::UInt_64 to, ehs::SInt_32 minPrec, ConstVal &out)
{
	if (!EvalConstPrimary(compiler, locals, toks, at, to, out))
		return false;
	while (at < to)
	{
		const ehs::Str_8 op = toks[at].GetValue();
		const ehs::SInt_32 prec = FloatOpPrec(op);
		if (prec < minPrec)
			break;
		++at;
		ConstVal rhs;
		if (!EvalConstBinary(compiler, locals, toks, at, to, prec + 1, rhs))
			return false;
		const ehs::UInt_64 l = (ehs::UInt_64)out.bits;
		const ehs::UInt_64 r = (ehs::UInt_64)rhs.bits;
		const bool negative = out.bits < 0 || rhs.bits < 0;
		if ((op != "|" && op != "&" && op != "^") || out.enumType != rhs.enumType)
			out.enumType = nullptr;
		if (op == "+")
			out.bits = (ehs::SInt_64)(l + r);
		else if (op == "-")
			out.bits = (ehs::SInt_64)(l - r);
		else if (op == "*")
			out.bits = (ehs::SInt_64)(l * r);
		else if (op == "&")
			out.bits = (ehs::SInt_64)(l & r);
		else if (op == "|")
			out.bits = (ehs::SInt_64)(l | r);
		else if (op == "^")
			out.bits = (ehs::SInt_64)(l ^ r);
		else if (op == "<<" && r < 64)
			out.bits = (ehs::SInt_64)(l << r);
		/* The result of these depends on the sign of the type, which is unknown here. */
		else if (op == ">>" && !negative && r < 64)
			out.bits = (ehs::SInt_64)(l >> r);
		else if (op == "/" && !negative && r)
			out.bits = (ehs::SInt_64)(l / r);
		else if (op == "%" && !negative && r)
			out.bits = (ehs::SInt_64)(l % r);
		else
			return false;
	}
	return true;
}

static bool EvalConstTokens(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &toks,
	ehs::UInt_64 from, ehs::UInt_64 to, ehs::SInt_64 &out)
{
	ehs::UInt_64 at = from;
	ConstVal val;
	if (!EvalConstBinary(compiler, locals, toks, at, to, 1, val) || at != to)
		return false;
	out = val.bits;
	return true;
}

static bool ArrayBracketCount(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &line,
	ehs::UInt_64 openAt, ehs::UInt_64 &count, ehs::UInt_64 &closeAt)
{
	count = 0;
	closeAt = 0;
	if (openAt >= line.Size() || line[openAt].GetValue() != "[")
		return false;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = openAt; i < line.Size(); ++i)
	{
		if (line[i].GetValue() == "[" || line[i].GetValue() == "(")
			++depth;
		else if (line[i].GetValue() == "]" || line[i].GetValue() == ")")
		{
			--depth;
			if (!depth && line[i].GetValue() == "]")
			{
				closeAt = i;
				break;
			}
		}
	}
	if (!closeAt || closeAt <= openAt + 1)
		return false;
	ehs::SInt_64 value = 0;
	if (!EvalConstTokens(compiler, locals, line, openAt + 1, closeAt, value) || value <= 0 || value > 0x7FFFFFFF)
		return false;
	count = (ehs::UInt_64)value;
	return true;
}

/* Element count of a Type name[N] or Type *name[N] declaration, or 0. */
ehs::UInt_64 MemberArrayCount(Compiler *compiler, const ehs::Array<Token> &decl)
{
	ehs::UInt_64 openAt = decl.Size();
	for (ehs::UInt_64 i = 0; i < decl.Size(); ++i)
		if (decl[i].GetValue() == "[")
		{
			openAt = i;
			break;
		}
	ehs::UInt_64 count = 0, closeAt = 0;
	if (!ArrayBracketCount(compiler, nullptr, decl, openAt, count, closeAt) || closeAt + 1 != decl.Size())
		return 0;
	return count;
}

/* Reports Type name[...] when the count is neither a constant nor given by an initializer. */
static bool ArrayCountIsKnown(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &line)
{
	ehs::UInt_64 openAt = line.Size();
	ehs::UInt_64 nameAt = 1;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		if (line[i].GetValue() == "[")
		{
			openAt = i;
			break;
		}
	if (openAt && openAt < line.Size() && line[openAt - 1].GetType() == TokenT::IDENTIFIER)
		nameAt = openAt - 1;
	if (openAt + 1 < line.Size() && line[openAt + 1].GetValue() == "]" &&
		openAt + 3 < line.Size() && line[openAt + 2].GetValue() == "=")
		return true;
	if (openAt + 1 < line.Size() && line[openAt + 1].GetValue() == "]")
	{
		LangErr("Unsized array " + line[nameAt].GetValue() + " needs a brace initializer.");
		return false;
	}
	ehs::UInt_64 count = 0, closeAt = 0;
	if (ArrayBracketCount(compiler, locals, line, openAt, count, closeAt))
		return true;
	LangErr("Array '" + line[nameAt].GetValue() + "' needs a fixed count, as in Type name[4].");
	return false;
}

bool IsOwnMemberOf(const ehs::Str_8 &memberFullName, const ehs::Str_8 &typeName)
{
	return memberFullName == typeName + "." + MemberShortName(memberFullName);
}

void LayoutTypeMembers(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	Symbol *typeSym, ehs::Array<ehs::UInt_64> &laidOut)
{
	for (ehs::UInt_64 i = 0; i < laidOut.Size(); ++i)
		if (laidOut[i] == typeSym->GetId())
			return;

	if (typeSym->IsExternal() && typeSym->GetSize())
	{
		laidOut.Push(typeSym->GetId());
		return;
	}

	if (typeSym->GetParentName().Size())
	{
		Symbol *parent = FindClassByName(compiler, typeSym->GetParentName());
		if (parent)
			LayoutTypeMembers(compiler, lang, lines, parent, laidOut);
	}

	laidOut.Push(typeSym->GetId());

	ehs::UInt_64 offset = 0;
	const bool isClass = typeSym->GetType() == SymbolType::CLASS;

	// Classes reserve a leading vptr for dispatch. The vtable holds the type id.
	if (isClass)
		offset = 8;

	if (typeSym->GetParentName().Size())
	{
		Symbol *parent = FindClassByName(compiler, typeSym->GetParentName());
		if (parent && parent->GetSize())
			offset = parent->GetSize();
	}

	ehs::Str_8 typeName = typeSym->GetName();
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();

	for (ehs::UInt_64 m = 0; m < symbols->Size(); ++m)
	{
		Symbol *member = &(*symbols)[m];
		if (member->GetType() != SymbolType::MEMBER)
			continue;

		if (!IsOwnMemberOf(member->GetName(), typeName))
			continue;

		ehs::Array<Token> line = StripDeclMods(lines[member->GetLine()]);
		ehs::UInt_64 size = 1;
		if (line.Size() >= 2 && line[1].GetValue() == "*")
			size = 8;
		else if (line.Size() && (line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER))
		{
			Symbol *memberClass = FindClassByName(compiler, line[0].GetValue());
			if (memberClass)
			{
				if (!memberClass->GetSize())
					LayoutTypeMembers(compiler, lang, lines, memberClass, laidOut);
				size = memberClass->GetSize() ? memberClass->GetSize() : 1;
			}
			else if (line[0].GetType() == TokenT::TYPE)
				size = PrimitiveSize(lang, line[0].GetValue());
		}

		if (size > 1)
		{
			ehs::UInt_64 rem = offset % size;
			if (rem)
				offset += size - rem;
		}
		if (member->IsArray())
		{
			const ehs::UInt_64 count = MemberArrayCount(compiler, line);
			if (!count)
			{
				LangErr("Array field needs a fixed count.");
				g_declParseFailed = true;
			}
			size *= count ? count : 1;
		}

		member->SetAddress(offset);
		member->SetSize(size);
		offset += size;
	}

	typeSym->SetSize(offset ? offset : (isClass ? 8 : 1));
}

/* Finds a chain of parents and by-value fields that leads from typeSym back to target. */
static bool TypeHoldsType(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines, Symbol *typeSym,
	ehs::UInt_64 target, ehs::Array<ehs::UInt_64> &seen, ehs::UInt_64 &fieldLine)
{
	for (ehs::UInt_64 i = 0; i < seen.Size(); ++i)
		if (seen[i] == typeSym->GetId())
			return false;
	seen.Push(typeSym->GetId());
	if (typeSym->IsExternal())
		return false;

	Symbol *parent = typeSym->GetParentName().Size() ?
		FindClassByName(compiler, typeSym->GetParentName()) : nullptr;
	if (parent)
	{
		fieldLine = typeSym->GetLine();
		if (parent->GetId() == target || TypeHoldsType(compiler, lines, parent, target, seen, fieldLine))
			return true;
	}

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 m = 0; m < symbols->Size(); ++m)
	{
		Symbol *member = &(*symbols)[m];
		if (member->GetType() != SymbolType::MEMBER || member->IsExternal() || member->GetLine() >= lines.Size() ||
			!IsOwnMemberOf(member->GetName(), typeSym->GetName()))
			continue;
		const ehs::Array<Token> decl = StripDeclMods(lines[member->GetLine()]);
		if (decl.Size() < 2 || decl[1].GetValue() == "*")
			continue;
		Symbol *held = FindClassByName(compiler, decl[0].GetValue());
		if (!held)
			continue;
		ehs::UInt_64 inner = 0;
		if (held->GetId() == target || TypeHoldsType(compiler, lines, held, target, seen, inner))
		{
			fieldLine = member->GetLine();
			return true;
		}
	}
	return false;
}

/* A type that holds itself by value has no finite size. */
void ValidateTypeContainment(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *typeSym = &(*symbols)[i];
		if ((typeSym->GetType() != SymbolType::CLASS && typeSym->GetType() != SymbolType::STRUCTURE) ||
			typeSym->IsExternal())
			continue;
		ehs::Array<ehs::UInt_64> seen;
		ehs::UInt_64 fieldLine = typeSym->GetLine();
		if (!TypeHoldsType(compiler, lines, typeSym, typeSym->GetId(), seen, fieldLine))
			continue;
		SetErrorLine(fieldLine);
		LangErr("'" + typeSym->GetName() + "' contains itself. Use a pointer field instead.");
		g_declParseFailed = true;
	}
}

void LayoutTypes(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Array<ehs::UInt_64> laidOut;

	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *typeSym = &(*symbols)[i];
		if (typeSym->GetType() != SymbolType::CLASS && typeSym->GetType() != SymbolType::STRUCTURE)
			continue;
		if (typeSym->IsExternal())
			continue;

		LayoutTypeMembers(compiler, lang, lines, typeSym, laidOut);
	}
}

ehs::Str_8 DestructorShortClassName(const ehs::Str_8 &owner)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i + 1 < owner.Size(); ++i)
		if (owner[i] == ':' && owner[i + 1] == ':')
			cut = i + 2;
	if (cut)
		return ehs::Str_8(&owner[cut], owner.Size() - cut);
	return MemberShortName(owner);
}

static bool MemberIsPointerStorage(Compiler *compiler, const Language *lang, Symbol *member)
{
	if (MemberIsPointer(compiler, lang, member))
		return true;
	return member && member->IsArray() && member->GetReturnKind() == ReturnKind::POINTER;
}

static bool ClassNeedsDestructionWalk(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	const ehs::Str_8 &className, ehs::Array<ehs::UInt_64> &seen)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls || cls->GetType() != SymbolType::CLASS)
		return false;
	for (ehs::UInt_64 s = 0; s < seen.Size(); ++s)
		if (seen[s] == cls->GetId())
			return false;
	seen.Push(cls->GetId());
	ehs::Str_8 owner = cls->GetName();
	if (FindDestructor(compiler, owner))
		return true;
	if (cls->GetParentName().Size() && ClassNeedsDestructionWalk(compiler, lang, lines, cls->GetParentName(), seen))
		return true;
	ehs::Vector<ehs::Str_8> *extras = FindExtraParents(owner);
	if (extras)
	{
		for (ehs::UInt_64 i = 0; i < extras->Size(); ++i)
			if (ClassNeedsDestructionWalk(compiler, lang, lines, (*extras)[i], seen))
				return true;
	}

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 m = 0; m < symbols->Size(); ++m)
	{
		Symbol *member = &(*symbols)[m];
		if (member->GetType() != SymbolType::MEMBER)
			continue;
		if (!IsOwnMemberOf(member->GetName(), owner))
			continue;
		if (!MemberIsPointerStorage(compiler, lang, member) &&
			ClassNeedsDestructionWalk(compiler, lang, lines, member->GetValueType(), seen))
			return true;
	}
	return false;
}

bool ClassNeedsDestruction(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	const ehs::Str_8 &className)
{
	ehs::Array<ehs::UInt_64> seen;
	return ClassNeedsDestructionWalk(compiler, lang, lines, className, seen);
}

// lea rdi, [rbp - offset]
void EmitLeaRdiLocal(Section *sect, ehs::UInt_32 offset)
{
	if (EmitIsAArch64()) { A64_EmitLeaLocal(sect, 0, offset); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x8D);
	EmitRbpDisp(sect, 7, offset);
}

// mov [rbp - offset], rdi
void EmitStoreLocalRdi(Section *sect, ehs::UInt_32 offset)
{
	if (EmitIsAArch64()) { A64_EmitStoreArgToLocal(sect, true, 0, offset, 8); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x89);
	EmitRbpDisp(sect, 7, offset);
}

// mov esi, imm32
void EmitMovEsiImm32(Section *sect, ehs::UInt_32 imm)
{
	if (EmitIsAArch64()) { A64_EmitMovXImm64(sect, 1, imm); return; }
	EmitU8(sect, 0xBE);
	EmitU32(sect, imm);
}

// mov rax, [rbp - offset]  (8-byte pointer local)
void EmitLoadLocalRax64(Section *sect, ehs::UInt_32 offset)
{
	if (EmitIsAArch64()) { A64_EmitLoadLocalZx(sect, offset, 8); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x8B);
	EmitRbpDisp(sect, 0, offset);
}

// mov BYTE PTR [rax + disp], cl
void EmitStoreClViaRax(Section *sect, ehs::UInt_8 disp)
{
	if (EmitIsAArch64()) { A64_EmitStoreByteViaX0(sect, disp, 1); return; } // w1 as "cl"
	EmitU8(sect, 0x88);
	EmitU8(sect, 0x48);
	EmitU8(sect, disp);
}

// mov rax, [rax]
void EmitLoadTypeIdFromRax(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitLoadTypeIdFromX0(sect); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x8B);
	EmitU8(sect, 0x00);
}

ehs::Str_8 VTableSymbolName(const ehs::Str_8 &className)
{
	return className + ".$vtable";
}

static void UseClassVTable(const ehs::Str_8 &className);
bool ClassChainHasConstructor(Compiler *compiler, const ehs::Str_8 &className);
bool EmitCallVTableInit(Compiler *compiler, Section *text);

bool EmitStoreClassVptr(Compiler *compiler, Section *text, const ehs::Str_8 &className)
{
	if (!compiler || !text)
		return false;
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 vtName = VTableSymbolName(cls ? cls->GetName() : className);
	Symbol *vt = compiler->GetSymbol(SymbolType::VARIABLE, vtName);
	if (!vt)
		return false;
	UseClassVTable(cls ? cls->GetName() : className);
	/* An executable fills the tables at the start, and a constructor does so on its own. */
	if (compiler->GetMode() != CompileMode::Executable && !ClassChainHasConstructor(compiler, className))
	{
		if (EmitIsAArch64())
			A64_EmitInsn(text, 0xA9BF7BE0); // stp x0, x30, [sp, #-16]!
		else
			EmitU8(text, 0x50); // push rax
		EmitCallVTableInit(compiler, text);
		if (EmitIsAArch64())
			A64_EmitInsn(text, 0xA8C17BE0); // ldp x0, x30, [sp], #16
		else
			EmitU8(text, 0x58); // pop rax
	}
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 2, 0); // x2 = object
		if (!EmitLoadGlobalAddrToRax(compiler, text, vt))
			return false;
		A64_EmitInsn(text, 0xF9000040); // str x0, [x2]
		return true;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC2); // mov rdx, rax
	if (!EmitLoadGlobalAddrToRax(compiler, text, vt))
		return false;
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x02); // mov [rdx], rax
	return true;
}

bool EmitCallVTableInit(Compiler *compiler, Section *text)
{
	if (!compiler || !text)
		return false;
	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	if (!sysv)
		EmitSubRspImm32(text, 0x28);
	ehs::UInt_64 callAt = text->Size();
	EmitCallRel32(text, 0);
	if (!sysv)
		EmitAddRspImm32(text, 0x28);
	compiler->AddReloc({EmitCallRelocOffset(callAt), ehs::Str_8("$vtable_init"), RelocType::CALL_REL32});
	return true;
}

void EmitCmpRaxImm64(Section *sect, ehs::UInt_64 value)
{
	if (EmitIsAArch64()) { A64_EmitCmpX0Imm64(sect, value); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0xBA);
	EmitU64(sect, value); // movabs rdx, imm
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x39);
	EmitU8(sect, 0xD0); // cmp rax, rdx
}

// mov cl, BYTE PTR [rax + disp]
void EmitLoadClViaRax(Section *sect, ehs::UInt_8 disp)
{
	if (EmitIsAArch64()) { A64_EmitLoadByteViaX0(sect, disp, 1); return; }
	EmitU8(sect, 0x8A);
	EmitU8(sect, 0x48);
	EmitU8(sect, disp);
}

ehs::UInt_64 ParseIntegerText(const ehs::Str_8 &v, bool &ok)
{
	ok = true;
	if (v.Size() >= 2 && v[0] == '0' && (v[1] == 'x' || v[1] == 'X'))
	{
		if (v.Size() < 3)
		{
			ok = false;
			return 0;
		}
		ehs::UInt_64 out = 0;
		for (ehs::UInt_64 i = 2; i < v.Size(); ++i)
		{
			ehs::UInt_8 d = 0;
			if (v[i] >= '0' && v[i] <= '9')
				d = (ehs::UInt_8)(v[i] - '0');
			else if (v[i] >= 'a' && v[i] <= 'f')
				d = (ehs::UInt_8)(v[i] - 'a' + 10);
			else if (v[i] >= 'A' && v[i] <= 'F')
				d = (ehs::UInt_8)(v[i] - 'A' + 10);
			else
			{
				ok = false;
				return 0;
			}
			out = (out << 4) | d;
		}
		return out;
	}
	if (v.Size() >= 2 && v[0] == '0' && (v[1] == 'b' || v[1] == 'B'))
	{
		if (v.Size() < 3)
		{
			ok = false;
			return 0;
		}
		ehs::UInt_64 out = 0;
		for (ehs::UInt_64 i = 2; i < v.Size(); ++i)
		{
			if (v[i] != '0' && v[i] != '1')
			{
				ok = false;
				return 0;
			}
			out = (out << 1) | (ehs::UInt_64)(v[i] - '0');
		}
		return out;
	}
	return v.ToDecimal<ehs::UInt_64>();
}

ehs::UInt_64 ParseLiteral(const Token &token, bool &ok)
{
	ok = true;

	if (token.GetType() == TokenT::NUMBER)
	{
		ehs::Str_8 v = token.GetValue();
		bool isFloat = false;
		for (ehs::UInt_64 i = 0; i < v.Size(); ++i)
			if (v[i] == '.')
				isFloat = true;
		if (isFloat)
		{
			/* Pack IEEE-754 Float_64 bits into UInt_64 for immediate loads. */
			double d = 0.0;
			ehs::Str_8 tmp = v;
			tmp.Push('\0');
			d = strtod(&tmp[0], nullptr);
			ehs::UInt_64 bits = 0;
			memcpy(&bits, &d, sizeof(bits));
			return bits;
		}
		return ParseIntegerText(v, ok);
	}

	if (token.GetType() == TokenT::BOOLEAN)
		return token.GetValue() == "True" ? 1 : 0;

	if (token.GetType() == TokenT::CHARACTER)
	{
		ehs::Str_8 v = token.GetLiteral();
		return v.Size() ? (ehs::UInt_8)v[0] : 0;
	}

	ok = false;
	return 0;
}

bool ParamListAcceptsArgCount(const ehs::Array<SymbolParam> &params, ehs::UInt_64 n)
{
	if (n > params.Size())
		return false;
	for (ehs::UInt_64 i = n; i < params.Size(); ++i)
		if (!params[i].hasDefault)
			return false;
	return true;
}

bool SplitTernaryExpr(const ehs::Array<Token> &expr, ehs::Array<Token> &cond, ehs::Array<Token> &thenE,
	ehs::Array<Token> &elseE)
{
	ehs::SInt_32 depth = 0;
	ehs::SInt_64 qAt = -1;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if (v == ")" || v == "]")
			--depth;
		else if (depth == 0 && v == "?")
		{
			qAt = (ehs::SInt_64)i;
			break;
		}
	}
	if (qAt <= 0)
		return false;
	ehs::SInt_32 nest = 0;
	depth = 0;
	ehs::SInt_64 cAt = -1;
	for (ehs::UInt_64 i = (ehs::UInt_64)qAt + 1; i < expr.Size(); ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if (v == ")" || v == "]")
			--depth;
		else if (depth == 0 && v == "?")
			++nest;
		else if (depth == 0 && v == ":")
		{
			if (nest)
				--nest;
			else
			{
				cAt = (ehs::SInt_64)i;
				break;
			}
		}
	}
	if (cAt < 0 || (ehs::UInt_64)cAt + 1 >= expr.Size() || (ehs::UInt_64)qAt + 1 >= (ehs::UInt_64)cAt)
		return false;
	cond = ehs::Array<Token>(&expr[0], (ehs::UInt_64)qAt);
	thenE = ehs::Array<Token>(&expr[(ehs::UInt_64)qAt + 1], (ehs::UInt_64)cAt - (ehs::UInt_64)qAt - 1);
	elseE = ehs::Array<Token>(&expr[(ehs::UInt_64)cAt + 1], expr.Size() - (ehs::UInt_64)cAt - 1);
	return cond.Size() && thenE.Size() && elseE.Size();
}

void EmitBitwiseNotRax(Section *text)
{
	if (EmitIsAArch64())
		A64_EmitInsn(text, 0xAA2003E0); /* mvn x0, x0 */
	else
	{
		EmitU8(text, 0x48);
		EmitU8(text, 0xF7);
		EmitU8(text, 0xD0); /* not rax */
	}
}

enum class PathKind : ehs::UInt_8
{
	VALUE,
	POINTER,
	ARRAY
};

/* What a path such as this->items[i].name designates. */
struct PathType
{
	ehs::Str_8 typeName;
	PathKind kind = PathKind::VALUE;
	/* Elements of an array field. */
	ehs::UInt_64 count = 0;
	/* The path crosses an array field or indexes something other than name or obj.name. */
	bool general = false;
	/* The storage, or what the pointer points to, cannot be written. */
	bool isConst = false;
	bool pointeeConst = false;
	/* Members and elements of this are general paths: a returned pointer or reference, or Scope::name. */
	bool viaPath = false;
	/* A call that returns a reference. */
	bool refCall = false;
	/* A call, a constructor or an operator[] that gives a new object. */
	bool built = false;
	/* An element behind the pointer that the object converts to. */
	bool converted = false;
};

/* Names of functions whose overloads return different types. */
static ehs::Vector<ehs::Str_8> g_mixedOverloads;
static bool g_overloadQuiet = false;

/* A global or static class member declared as Type *name. */
static bool GlobalIsPointer(const Symbol *global)
{
	return global && global->GetType() == SymbolType::VARIABLE && global->GetReturnKind() == ReturnKind::POINTER &&
		!TypeNameIsArray(global->GetValueType());
}

bool GeneralPath(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, PathType &out);
static ehs::Str_8 IndexedTypeName(const ehs::Str_8 &typeName);
static bool OpenOfLastBracket(const ehs::Array<Token> &expr, ehs::UInt_64 &open);
ehs::Str_8 PathText(const ehs::Array<Token> &path);
void EmitAddLocalToRax(Section *text, ehs::UInt_32 offset);
void EmitLoadLocalToStoreReg(Section *text, ehs::UInt_32 offset);
void EmitZeroObject(Section *text, ehs::UInt_32 addrSpill, ehs::UInt_32 size);
void EmitZeroLocal(Section *text, ehs::UInt_32 offset, ehs::UInt_32 size);

bool PathTypeOf(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, PathType &out);
static Symbol *CalledOverload(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::UInt_64 open, Symbol *fn, const ehs::Str_8 &callName, const ehs::Str_8 &className);
bool EmitPathSlot(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
bool EmitPathBase(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
bool EmitPathToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const PathType &type);
ehs::UInt_32 PathElemBytes(Compiler *compiler, const Language *lang, const PathType &type);
static bool StepTarget(const Language *lang, const ehs::Array<Token> &expr, ehs::Array<Token> &target, bool &inc,
	bool &post);
static bool StepTypeOf(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &target, PathType &out);
static bool CompileStepToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &target, bool inc, bool post);
bool BindClassPrefixExpr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &objName, ehs::Str_8 &className);

ehs::UInt_32 TypeAllocSize(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName);
bool LocalIsClassArrayPtr(Compiler *compiler, LocalVar *local);

ehs::UInt_32 ArrayElemBytes(Compiler *compiler, const Language *lang, const ehs::Str_8 &arrayType)
{
	if (!TypeNameIsArray(arrayType))
		return 1;
	ehs::Str_8 elem = arrayType == "[]" ? ehs::Str_8("UInt_8") : ehs::Str_8(&arrayType[0], arrayType.Size() - 2);
	if (TypeNameEndsPointer(elem))
		return 8;
	if (compiler && FindClassByName(compiler, elem))
		return TypeAllocSize(compiler, lang, elem);
	ehs::UInt_8 sz = PrimitiveSize(lang, elem);
	return sz ? sz : 1;
}

void EmitSubRaxImm(Section *text, ehs::UInt_32 disp);
void EmitLoadRaxDisp(Section *text, ehs::UInt_8 size);
void EmitStoreImmViaPtr(Section *text, ehs::UInt_32 ptrOff, ehs::UInt_32 disp, ehs::UInt_8 size,
	ehs::UInt_64 value);

bool EmitArrayLengthToRax(Compiler *compiler, const Language *lang, Section *text,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	LocalVar *local = FindLocal(locals, name);
	if (!local)
		return false;
	if (TypeNameIsArray(local->typeName))
	{
		ehs::UInt_32 elemBytes = ArrayElemBytes(compiler, lang, local->typeName);
		if (!elemBytes)
			elemBytes = 1;
		EmitMovEaxImm32(text, local->size / elemBytes);
		return true;
	}
	if (local->isArrayPtr)
	{
		EmitLoadLocalRax64(text, local->offset);
		EmitSubRaxImm(text, 8);
		if (EmitIsAArch64())
			A64_EmitLoadDerefX0(text, 8);
		else
			EmitLoadRaxDisp(text, 8);
		return true;
	}
	return false;
}

bool LocalIsClassArray(Compiler *compiler, LocalVar *local)
{
	if (!local)
		return false;
	if (local->isArrayPtr && FindClassByName(compiler, local->typeName))
		return true;
	if (LocalIsClassArrayPtr(compiler, local))
		return true;
	if (!TypeNameIsArray(local->typeName) || local->typeName == "[]")
		return false;
	ehs::Str_8 elem(&local->typeName[0], local->typeName.Size() - 2);
	return FindClassByName(compiler, elem) != nullptr;
}

static bool HashDeclaredTypeSize(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName,
	ehs::UInt_32 &size);

static bool MatchCallParens(const ehs::Array<Token> &toks, ehs::UInt_64 open, ehs::UInt_64 &closeOut);

static bool TrySizeOfValue(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::UInt_32 &size)
{
	size = 0;
	ehs::UInt_64 close = 0;
	if (expr.Size() < 4 || expr[0].GetType() != TokenT::KEYWORD || expr[0].GetValue() != "SizeOf" ||
		expr[1].GetValue() != "(" || !MatchCallParens(expr, 1, close) || close + 1 != expr.Size())
		return false;
	PathType path;
	if (expr[2].GetType() == TokenT::IDENTIFIER &&
		GeneralPath(compiler, lang, locals, ehs::Array<Token>(&expr[2], expr.Size() - 3), path))
	{
		size = path.kind == PathKind::POINTER ? 8 : PathElemBytes(compiler, lang, path);
		if (path.kind == PathKind::ARRAY)
			size *= (ehs::UInt_32)path.count;
	}
	else if (expr.Size() == 4 && expr[2].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, expr[2].GetValue());
		if (local)
			size = local->isPtr || local->isRef ? 8 : local->size;
		else
		{
			Symbol *global = FindGlobalVariable(compiler, expr[2].GetValue());
			if (global)
				size = (ehs::UInt_32)(global->GetSize() ? global->GetSize() : 8);
			else
			{
				ehs::UInt_32 hashSize = 0;
				if (HashDeclaredTypeSize(compiler, lang, expr[2].GetValue(), hashSize))
					size = hashSize;
				else
					size = TypeAllocSize(compiler, lang, expr[2].GetValue());
			}
		}
	}
	else if (expr.Size() == 4 && expr[2].GetType() == TokenT::TYPE)
	{
		ehs::UInt_32 hashSize = 0;
		if (HashDeclaredTypeSize(compiler, lang, expr[2].GetValue(), hashSize))
			size = hashSize;
		else
			size = TypeAllocSize(compiler, lang, expr[2].GetValue());
	}
	else if (expr.Size() == 5 && (expr[2].GetType() == TokenT::TYPE || expr[2].GetType() == TokenT::IDENTIFIER) &&
		expr[3].GetValue() == "*")
		size = 8;
	else
	{
		ehs::Array<Token> inner(&expr[2], expr.Size() - 3);
		if (inner.Size() == 1 && inner[0].GetType() == TokenT::IDENTIFIER)
		{
			LocalVar *local = FindLocal(locals, inner[0].GetValue());
			if (local)
				size = local->isPtr || local->isRef ? 8 : local->size;
			else
			{
				Symbol *global = FindGlobalVariable(compiler, inner[0].GetValue());
				if (global)
					size = (ehs::UInt_32)(global->GetSize() ? global->GetSize() : 8);
			}
		}
		if (!size)
			size = 8;
	}
	if (!size)
		size = 1;
	return true;
}

bool TryCompileSizeOfToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	ehs::UInt_32 size = 0;
	if (!TrySizeOfValue(compiler, lang, locals, expr, size))
		return false;
	EmitMovEaxImm32(text, size);
	return true;
}

ehs::UInt_64 ConvertConstBits(const Language *lang, const Token &tok, bool neg, const ehs::Str_8 &destType);

ehs::UInt_8 PrimitiveSize(const Language *lang, const ehs::Str_8 &typeName)
{
	const Primitive *primitive = lang->GetPrimitive(typeName);
	if (!primitive)
		return 1;

	ehs::UInt_8 depth = primitive->GetByteDepth();
	return depth ? depth : 1;
}

bool ParseArrayInitValue(const Token &token, ehs::UInt_64 &value)
{
	if (token.GetType() == TokenT::CHARACTER)
	{
		ehs::Str_8 v = token.GetLiteral();
		value = v.Size() ? (ehs::UInt_8)v[0] : 0;
		return true;
	}

	bool ok = false;
	value = ParseLiteral(token, ok);
	return ok;
}

/* Parse `{ v, v, ... }` starting at line[open]. Trailing commas are allowed. */
bool ParseBraceInitializer(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &line,
	ehs::UInt_64 open, ehs::Vector<ehs::UInt_64> &values, ehs::UInt_64 &outEnd)
{
	if (open >= line.Size() || line[open].GetValue() != "{")
		return false;

	ehs::UInt_64 i = open + 1;
	while (i < line.Size())
	{
		if (line[i].GetValue() == "}")
		{
			outEnd = i + 1;
			return true;
		}

		const ehs::UInt_64 from = i;
		ehs::UInt_64 depth = 0;
		for (; i < line.Size(); ++i)
		{
			if (line[i].GetType() == TokenT::CHARACTER)
				continue;
			const ehs::Str_8 &tok = line[i].GetValue();
			if (!depth && (tok == "," || tok == "}"))
				break;
			if (tok == "(")
				++depth;
			else if (tok == ")" && depth)
				--depth;
		}

		const bool neg = i == from + 2 && line[from].GetValue() == "-";
		ehs::UInt_64 val = 0;
		ehs::SInt_64 result = 0;
		if (i == from + (neg ? 2 : 1) && ParseArrayInitValue(line[i - 1], val))
		{
			if (neg)
				val = (ehs::UInt_64)(-(ehs::SInt_64)val);
		}
		else if (EvalConstTokens(compiler, locals, line, from, i, result))
			val = (ehs::UInt_64)result;
		else
			return false;
		values.Push(val);

		if (i < line.Size() && line[i].GetValue() == ",")
			++i;
	}

	return false;
}

/* After Type name[N] or Type name[], parse optional `= { ... }`.
   Returns false on malformed trailing tokens. */
bool ParseOptionalArrayBraceInit(Compiler *compiler, ehs::Vector<LocalVar> *locals, const ehs::Array<Token> &line,
	ehs::UInt_64 at, ehs::Vector<ehs::UInt_64> &inits, bool &hasInits)
{
	hasInits = false;
	if (at >= line.Size())
		return true;

	if (at + 1 >= line.Size() || line[at].GetValue() != "=" || line[at + 1].GetValue() != "{")
		return false;

	ehs::UInt_64 end = 0;
	if (!ParseBraceInitializer(compiler, locals, line, at + 1, inits, end))
		return false;
	if (end != line.Size())
		return false;

	hasInits = true;
	return true;
}

ehs::UInt_64 FindBodyEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 startLine)
{
	ehs::SInt_64 depth = 0;
	bool started = false;

	for (ehs::UInt_64 i = startLine; i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (line[t].GetType() != TokenT::ENCAPSULATOR)
				continue;

			if (line[t].GetValue() == "{")
			{
				++depth;
				started = true;
			}
			else if (line[t].GetValue() == "}")
			{
				--depth;
				if (started && depth <= 0)
					return i;
			}
		}
	}

	return lines.Size();
}

void PatchU32(Section *sect, ehs::UInt_64 at, ehs::UInt_32 value)
{
	(*sect)[at] = (ehs::Byte)(value & 0xFF);
	(*sect)[at + 1] = (ehs::Byte)((value >> 8) & 0xFF);
	(*sect)[at + 2] = (ehs::Byte)((value >> 16) & 0xFF);
	(*sect)[at + 3] = (ehs::Byte)((value >> 24) & 0xFF);
}

ehs::UInt_32 PointeeSize(Compiler *compiler, const Language *lang, const LocalVar *local)
{
	if (!local)
		return 1;

	if (local->typeName == "*" || local->typeName == "*[]")
		return 1;

	if (TypeNameIsArray(local->typeName))
		return ArrayElemBytes(compiler, lang, local->typeName);

	if (local->typeName.Size())
	{
		if (lang && lang->GetPrimitive(local->typeName) && local->size == 8)
			return PrimitiveSize(lang, local->typeName);
		if (local->isPtr && !local->isGlobalObj && !local->isClassVal && compiler)
		{
			Symbol *cls = FindClassByName(compiler, local->typeName);
			if (cls)
				return (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
		}
	}

	if (local->size > 1 && !local->typeName.Size())
		return 1; // stack byte buffer

	return 1;
}

bool LocalIsPointerLike(const LocalVar *local)
{
	if (!local)
		return false;
	/* Stack buffers use typeName "[]" / "UInt_64[]" — never treat as pointer (len==8 LEA trap). */
	if (TypeNameIsArray(local->typeName))
		return false;
	if (local->isRef)
		return false;
	if (local->typeName == "*" || local->typeName == "*[]")
		return true;
	if (local->size == 8 && local->typeName.Size())
		return true;
	return false;
}

void EmitSetccEax(Section *sect, ehs::UInt_8 setOpcode)
{
	if (EmitIsAArch64()) { A64_EmitSetccW0(sect, setOpcode); return; }
	// setcc al; movzx eax, al
	EmitU8(sect, 0x0F);
	EmitU8(sect, setOpcode);
	EmitU8(sect, 0xC0);
	EmitU8(sect, 0x0F);
	EmitU8(sect, 0xB6);
	EmitU8(sect, 0xC0);
}

void EmitJzRel32(Section *sect, ehs::SInt_32 rel)
{
	if (EmitIsAArch64()) { A64_EmitBCond(sect, 0x0, rel); return; } // EQ
	EmitU8(sect, 0x0F);
	EmitU8(sect, 0x84);
	EmitU32(sect, (ehs::UInt_32)rel);
}

void EmitJnzRel32(Section *sect, ehs::SInt_32 rel)
{
	if (EmitIsAArch64()) { A64_EmitBCond(sect, 0x1, rel); return; } // NE
	EmitU8(sect, 0x0F);
	EmitU8(sect, 0x85);
	EmitU32(sect, (ehs::UInt_32)rel);
}

bool LocalIsClassObject(Compiler *compiler, LocalVar *local);

bool RejectBadDeref(Compiler *compiler, LocalVar *local, const ehs::Str_8 &name)
{
	if (!local)
	{
		LangErr("Cannot dereference '" + name + "'; '" + name + "' is not a pointer.");
		return true;
	}
	if (LocalIsPointerLike(local))
		return false;
	ehs::Str_8 typeName = local->typeName.Size() ? local->typeName : ehs::Str_8("value");
	if (LocalIsClassObject(compiler, local))
		LangErr("Cannot dereference '" + name + "'; '" + name + "' is a " + typeName +
			" object, not a pointer.");
	else
		LangErr("Cannot dereference '" + name + "'; '" + name + "' is " + typeName + ", not a pointer.");
	return true;
}

bool EmitLoadDerefToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	LocalVar *local = FindLocal(locals, name);
	if (RejectBadDeref(compiler, local, name))
		return false;

	if (local->isStatic)
	{
		Symbol *stat = FindGlobalVariable(compiler, local->staticName);
		if (!EmitLoadGlobalToRax(compiler, text, stat))
			return false;
	}
	else
		EmitLoadLocalRax64(text, local->offset);
	ehs::UInt_32 elem = PointeeSize(compiler, lang, local);
	if (EmitIsAArch64())
	{
		A64_EmitLoadDerefX0(text, elem ? elem : 8);
		return true;
	}
	if (elem == 1)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00); // movzx eax, BYTE PTR [rax]
	}
	else if (elem == 2)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
	}
	else if (elem == 4)
	{
		EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	return true;
}

Symbol *FindFunctionByCallName(Compiler *compiler, const ehs::Str_8 &name);
ehs::Str_8 UnknownCallMessage(Compiler *compiler, const ehs::Str_8 &name);
ehs::Str_8 StripOverloadSuffix(const ehs::Str_8 &name);
ehs::Str_8 CallableShortName(const ehs::Str_8 &full);
bool FunctionVisibleUnscoped(Compiler *compiler, const ehs::Str_8 &fullName);
ehs::Str_8 ChooseFunctionOverloadName(Compiler *compiler, const ehs::Str_8 &base,
	const ehs::Array<SymbolParam> &params);
Symbol *ResolveFunctionOverload(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name, const ehs::Vector<ehs::Vector<Token>> &args);
Symbol *FindClassMethodOverload(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Str_8 &method, const ehs::Vector<ehs::Vector<Token>> &args);
bool MethodHiddenByDerived(Compiler *compiler, const ehs::Str_8 &recvClass, Symbol *sym, const ehs::Str_8 &method);
Symbol *FindGlobalVariable(Compiler *compiler, const ehs::Str_8 &name);
bool EmitLoadGlobalToRax(Compiler *compiler, Section *text, Symbol *global);
bool EmitLoadGlobalAddrToRax(Compiler *compiler, Section *text, Symbol *global);
bool GlobalIsByteArray(Symbol *global);
bool EmitStoreRaxToGlobal(Compiler *compiler, Section *text, Symbol *global);
bool CollectCallArgs(const ehs::Array<Token> &line, ehs::UInt_64 open, ehs::UInt_64 close,
	ehs::Vector<ehs::Vector<Token>> &outArgs);
bool EmitFunctionCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	Symbol *fn, const ehs::Vector<ehs::Vector<Token>> &args, ehs::SInt_32 vslot = -1, bool hasReceiver = true);
bool EmitStoreClassVptr(Compiler *compiler, Section *text, const ehs::Str_8 &className);
bool EmitCallVTableInit(Compiler *compiler, Section *text);
bool EmitLoadPtrTypeId(Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName);
bool EmitIsAToEax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName,
	const ehs::Str_8 &typeName);
void BuildClassVTables(Compiler *compiler);
void EmitClassVTableData(Compiler *compiler);
void EmitVTableInitFunction(Compiler *compiler, Section *text);
ehs::SInt_32 FindVTableMethodSlot(Compiler *compiler, const ehs::Str_8 &className, Symbol *method);
bool ClassIsAbstract(Compiler *compiler, const ehs::Str_8 &className);
bool CheckConcreteClass(Compiler *compiler, const ehs::Str_8 &className);
bool CompileClassCtorToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<ehs::Vector<Token>> &args);
bool EmitClassConvertedIndexToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Array<Token> &indexExpr);
bool EmitClassConvertedIndexAddrToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Array<Token> &indexExpr,
	ehs::UInt_32 &elemOut);
void EmitScaleRax(Section *text, ehs::UInt_32 factor);
ehs::UInt_32 AllocFrameSlots(ehs::UInt_64 slots);
bool EmitArgExprToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<Token> &arg);
bool CompileExpressionToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
bool EmitCStringLiteralAddrToRax(Compiler *compiler, Section *text, const ehs::Str_8 &str);
bool CompileNewToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
bool ParamListAcceptsArgCount(const ehs::Array<SymbolParam> &params, ehs::UInt_64 n);
bool SplitTernaryExpr(const ehs::Array<Token> &expr, ehs::Array<Token> &cond, ehs::Array<Token> &thenE,
	ehs::Array<Token> &elseE);
void EmitBitwiseNotRax(Section *text);
bool TryCompileSizeOfToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
bool TryCompileMemberChainToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, bool *recognized);
bool TryCompileIndexOverloadToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
bool EmitLValueAddrToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
ehs::UInt_32 ArrayElemBytes(Compiler *compiler, const Language *lang, const ehs::Str_8 &arrayType);
bool LocalIsClassArray(Compiler *compiler, LocalVar *local);
bool EmitMemberIndexLoadToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Array<Token> &indexExpr,
	const ehs::Str_8 &thisType);
bool EmitMemberIndexAddrToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Array<Token> &indexExpr,
	const ehs::Str_8 &thisType, ehs::UInt_32 &elemOut);
bool FindCloseBracket(const ehs::Array<Token> &toks, ehs::UInt_64 openAt, ehs::UInt_64 &closeAt);
bool IndexEndsExpr(const ehs::Array<Token> &expr, ehs::UInt_64 openAt);
bool BeginClassTemp(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name);
void MarkClassTempLive(Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name);
ehs::UInt_32 TypeAllocSize(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName);
ehs::Str_8 ClassOwnerOf(Compiler *compiler, const ehs::Str_8 &fullName);
bool FunctionTakesThis(Compiler *compiler, Symbol *fn);
bool FnReturnsClass(Compiler *compiler, Symbol *fn);
bool FnReturnsClassRef(Compiler *compiler, Symbol *fn);
bool FnYieldsClass(Compiler *compiler, Symbol *fn);
/* The last call left the address of an existing object in rax, not a temporary. */
static bool g_lastCallClassRef = false;
/* The temporary that holds the object an expression just built, or empty when the object belongs to something else. */
static ehs::Str_8 g_valueTemp;
static bool EmitClassTernaryToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &typeName, const ehs::Array<Token> &cond,
	const ehs::Array<Token> &thenE, const ehs::Array<Token> &elseE);
Symbol *FindCallableByName(Compiler *compiler, const ehs::Str_8 &name);
Symbol *FindClassMethod(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &method);
ehs::Str_8 CallableShortName(const ehs::Str_8 &full);
Symbol *FindClassOperator(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &op, bool wantMove);
Symbol *FindClassOperatorInType(Compiler *compiler, const ehs::Str_8 &owner, const ehs::Str_8 &op, bool wantMove);
static Symbol *ClassOperatorFor(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Str_8 &op, const ehs::Array<Token> &arg, bool *fits = nullptr);
static bool NumberForPointer(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const SymbolParam &param, const ehs::Array<Token> &arg);
static bool ExprIsNumber(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
static Symbol *FindMoveAssign(Compiler *compiler, const ehs::Str_8 &className);
static Symbol *FindCopyAssign(Compiler *compiler, const ehs::Str_8 &className);
static bool ExprBuildsObject(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::Array<Token> expr);
static bool EmitImplicitCopyBody(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &className, ehs::UInt_32 thisOff, ehs::UInt_32 srcOff, bool assign);
bool ClassHasUserMove(Compiler *compiler, const ehs::Str_8 &className);
bool ClassHasUserCopy(Compiler *compiler, const ehs::Str_8 &className);
bool CtorIsCopy(Compiler *compiler, Symbol *sym);
bool MethodHiddenByDerived(Compiler *compiler, const ehs::Str_8 &recvClass, Symbol *sym, const ehs::Str_8 &method);
ehs::Str_8 SelectConstructorName(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<ehs::Vector<Token>> &args);
bool ClassHasConstructor(Compiler *compiler, const ehs::Str_8 &className);
bool EmitConstructEmbeddedMembers(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &objName, const ehs::Str_8 &className);
bool EmitFinishClassConstruction(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &objName, const ehs::Str_8 &className, bool ctorCalled);
void ValidateExtraParents(Compiler *compiler);
bool TypeIsInterface(const ehs::Str_8 &className);
void EmitStoreImmViaPtr(Section *text, ehs::UInt_32 ptrOff, ehs::UInt_32 disp, ehs::UInt_8 size,
	ehs::UInt_64 value);
void EmitSubRaxImm(Section *text, ehs::UInt_32 disp);
void EmitLoadRaxDisp(Section *text, ehs::UInt_8 size);
bool EmitArrayLengthToRax(Compiler *compiler, const Language *lang, Section *text,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name);
ehs::SInt_32 ScoreCtorArg(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const SymbolParam &param, const ehs::Vector<Token> &argToks);
bool MaterializeClassPtr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &rhs, bool &namedOut, ehs::Str_8 &nameOut, bool &movedOut);
Symbol *FindFreeOperatorFor(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &lhs,
	const ehs::Array<Token> &rhs, const ehs::Str_8 &op, const ehs::Str_8 *lhsClass = nullptr,
	bool lhsNotClass = false);
bool ParamIsConstRef(const SymbolParam &param);
bool ClassMemberPath(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &className);
bool BindClassMemberPath(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &objName, ehs::Str_8 &className);
bool MemberIsClassValue(Compiler *compiler, Symbol *member);
bool LValueTypeName(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &typeName);
bool SelectConvertingCtor(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<Token> &arg);
bool EmitConstRefArgToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &paramType, const ehs::Vector<Token> &arg);
bool ExprYieldsClass(Compiler *compiler, ehs::Vector<LocalVar> &locals, ehs::Array<Token> expr,
	ehs::Str_8 &className);
bool ClassHasUserMove(Compiler *compiler, const ehs::Str_8 &className);
bool ClassHasUserCopy(Compiler *compiler, const ehs::Str_8 &className);
bool LocalIsClassObject(Compiler *compiler, LocalVar *local);
bool LocalIsClassPointer(Compiler *compiler, LocalVar *local);
bool LocalIsClassArrayPtr(Compiler *compiler, LocalVar *local);
bool ClassConvSource(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &objName, ehs::Str_8 &className);
bool BindClassIndexExpr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &objName, ehs::Str_8 &className);
bool ClassIndexAccessShape(const ehs::Array<Token> &expr, ehs::UInt_64 &closeAt);
bool ClassIndexFieldName(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &fieldType);
bool EmitConstructClassHeapArray(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 ptrOff, ehs::UInt_32 countOff, const ehs::Str_8 &className);
bool TryCompileFnPtrCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &callName, const ehs::Vector<ehs::Vector<Token>> &args);
bool EmitDestroyClassHeapArray(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 ptrOff, const ehs::Str_8 &className);
void EmitPlantClassArrayCookie(Section *text, ehs::UInt_32 rawOff, ehs::UInt_32 countOff);
bool EmitClassElemAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &rhs);
Symbol *FindClassConversion(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &destType,
	bool destPtr, bool destPointeeConst = false);
bool TryConvertExprTo(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const ehs::Str_8 &destType, bool destPtr, bool allowExplicit, bool &converted,
	bool destPointeeConst = false);
Symbol *FindDestructor(Compiler *compiler, const ehs::Str_8 &className);
bool ClassNeedsDestruction(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	const ehs::Str_8 &className);
bool EmitCallDestructorLocal(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, LocalVar *local);
bool EmitCallDestructorPtr(Compiler *compiler, Section *text, const ehs::Str_8 &dtorName, ehs::UInt_32 ptrOff);
bool EmitVirtualDestructorPtr(Compiler *compiler, Section *text, ehs::UInt_32 ptrOff);
Symbol *FindHeapOperator(Compiler *compiler, const ehs::Str_8 &name);
bool EmitCallSymbol(Compiler *compiler, Section *text, Symbol *fn);
void EmitStoreRaxViaPtr(Section *text, ehs::UInt_32 ptrOff, ehs::UInt_8 size);
bool EmitDestroyClassLocals(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, ehs::UInt_64 keepCount);
bool EmitDestructorCleanup(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &className);
bool EmitReturnDestructors(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<ehs::Array<Token>> &lines, bool saveRax);
bool CompileStatement(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &line, const ehs::Str_8 &thisType);
void ResetDefers();
void PushDeferScope();
bool EmitDefersDownTo(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Str_8 &thisType, ehs::UInt_64 keepCount, bool pop);
bool LeaveDeferScope(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Str_8 &thisType);
bool EmitObjectAddrToRax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name);
bool EmitMemberLoadToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Str_8 &thisType);
bool TryCompileClassBinary(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &lhs, const ehs::Array<Token> &rhs, const ehs::Str_8 &op);
bool TryCompileFreeBinary(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &lhs, const ehs::Array<Token> &rhs, const ehs::Str_8 &op);
bool ClassCompoundReceiver(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &lhs,
	ehs::Str_8 &recvName, ehs::Str_8 &className);
bool EmitClassCompoundAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &recvName, const ehs::Str_8 &className, const ehs::Array<Token> &rhs, const ehs::Str_8 &op);
bool TryCompileMethodCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, bool *recognized = nullptr, ehs::Str_8 *called = nullptr);
bool EmitVirtualInstanceCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &recvName, const ehs::Str_8 &declaredClass, Symbol *method,
	const ehs::Vector<ehs::Vector<Token>> &callArgs);
bool EmitResolvedCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &callName, Symbol *fn, const ehs::Vector<ehs::Vector<Token>> &args);
bool EmitClassTransfer(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &srcName, bool move);
bool EmitClassInit(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Str_8 &className, const ehs::Str_8 &objName, const ehs::Array<Token> &rhs);
bool EmitClassAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Array<Token> &rhs);
bool EmitClassReturn(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line);

struct ExprVal
{
	ehs::UInt_8 floatW = 0;
	ehs::UInt_8 intSize = 8;
	bool uns = true;
	/* A literal that is not negative. It takes the signedness of the other operand. */
	bool literal = false;
	/* The enum of the value, or null for a plain number. */
	const Primitive *enumType = nullptr;
};

ehs::UInt_8 TypeFloatWidth(const ehs::Str_8 &typeName);
bool TypeIsFloat(const ehs::Str_8 &typeName);
bool TypeIsUnsigned(const Language *lang, const ehs::Str_8 &typeName);
ExprVal InferExprVal(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
ehs::UInt_32 ExprAddrStride(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);
void EmitConvertRaxToType(Section *text, const Language *lang, const ExprVal &from, const ehs::Str_8 &toType);
void ConvertRaxFromExpr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const ehs::Str_8 &toType);
bool CompileExprToType(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const ehs::Str_8 &toType);
void ConvertRaxFromValueType(Section *text, const Language *lang, const ehs::Str_8 &fromType, const ehs::Str_8 &toType);
ehs::UInt_64 ConvertConstBits(const Language *lang, const Token &tok, bool neg, const ehs::Str_8 &destType);
void EmitRaxTruthyTest(Section *text, const ExprVal &val);
void EmitSignExtendRax(Section *text, const ExprVal &val);
void EmitFloatAddOne(Section *text, ehs::UInt_8 width);
void EmitFloatBinOp(Section *text, ehs::UInt_8 width, const ehs::Str_8 &op);
void EmitFloatCmp(Section *text, ehs::UInt_8 width, const ehs::Str_8 &op);
void EmitNegateRax(Section *text, ehs::UInt_8 floatW);

/* A narrow signed index keeps its sign. */
static bool EmitIndexToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &indexExpr)
{
	if (!CompileExpressionToRax(compiler, text, lang, locals, indexExpr))
		return false;
	EmitSignExtendRax(text, InferExprVal(compiler, lang, locals, indexExpr));
	return true;
}

bool EmitEffectiveAddressToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name, const Token &indexTok)
{
	LocalVar *local = FindLocal(locals, name);
	Symbol *global = local ? nullptr : FindGlobalVariable(compiler, name);
	if (!local && !global)
		return false;

	bool ok = false;
	ehs::UInt_64 indexLit = ParseLiteral(indexTok, ok);
	LocalVar *indexLocal = nullptr;
	Symbol *indexGlobal = nullptr;
	if (indexTok.GetType() == TokenT::IDENTIFIER)
	{
		indexLocal = FindLocal(locals, indexTok.GetValue());
		if (!indexLocal)
			indexGlobal = FindGlobalVariable(compiler, indexTok.GetValue());
	}
	if (!ok && !indexLocal && !indexGlobal)
		return false;

	ehs::UInt_32 elem = 1;
	if (local)
	{
		elem = PointeeSize(compiler, lang, local);
		if (LocalIsPointerLike(local))
		{
			if (local->isStatic)
			{
				Symbol *stat = FindGlobalVariable(compiler, local->staticName);
				if (!EmitLoadGlobalToRax(compiler, text, stat))
					return false;
			}
			else
				EmitLoadLocalRax64(text, local->offset);
		}
		else if (TypeNameIsArray(local->typeName) || (local->size >= 1 && !local->typeName.Size()))
		{
			/* Stack buffer (incl. Char_8 name[] = "..." and empty ""). */
			if (EmitIsAArch64())
				A64_EmitLeaLocal(text, 0, local->offset);
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0x8D);
				EmitRbpDisp(text, 0, local->offset);
			}
			elem = TypeNameIsArray(local->typeName) ? ArrayElemBytes(compiler, lang, local->typeName) : 1;
		}
		else
			return false;
	}
	else if (GlobalIsByteArray(global))
	{
		if (!EmitLoadGlobalAddrToRax(compiler, text, global))
			return false;
		elem = ArrayElemSizeFromTypeName(lang, global->GetValueType());
	}
	else
		return false;

	if (ok)
	{
		ehs::UInt_64 byteOff = indexLit * elem;
		if (byteOff)
		{
			if (EmitIsAArch64())
			{
				if (byteOff <= 4095)
					A64_EmitInsn(text, 0x91000000u | ((ehs::UInt_32)byteOff << 10)); // add x0, x0, #imm
				else
				{
					A64_EmitMovXImm64(text, 1, byteOff);
					A64_EmitInsn(text, 0x8B010000); // add x0, x0, x1
				}
			}
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0x05); EmitU32(text, (ehs::UInt_32)byteOff); // add rax, imm32
			}
		}
	}
	else
	{
		if (EmitIsAArch64())
		{
			A64_EmitMovXnXm(text, 1, 0); // x1 = base
			if (!EmitIndexToRax(compiler, text, lang, locals, ehs::Array<Token>(&indexTok, 1)))
				return false;
			if (elem > 1)
			{
				A64_EmitMovXImm64(text, 2, elem);
				A64_EmitInsn(text, 0x9B027C00); // mul x0, x0, x2
			}
			A64_EmitInsn(text, 0x8B010000); // add x0, x0, x1
		}
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax (base)
			if (!EmitIndexToRax(compiler, text, lang, locals, ehs::Array<Token>(&indexTok, 1)))
				return false;
			if (elem > 1)
			{
				EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC0); EmitU32(text, elem); // imul rax, rax, elem
			}
			EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC1); // add rcx, rax
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC8); // mov rax, rcx
		}
	}

	return true;
}

/* Index expression already in rax → byte offset in rax; base address computed separately. */
bool EmitEffectiveAddressExprIndexToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Array<Token> &indexExpr)
{
	LocalVar *local = FindLocal(locals, name);
	Symbol *global = local ? nullptr : FindGlobalVariable(compiler, name);
	if (!local && !global)
		return false;

	ehs::UInt_32 elem = 1;
	if (local)
	{
		elem = PointeeSize(compiler, lang, local);
		if (TypeNameIsArray(local->typeName))
			elem = ArrayElemBytes(compiler, lang, local->typeName);
		else if (local->size >= 1 && !local->typeName.Size())
			elem = 1;
	}
	else if (GlobalIsByteArray(global))
		elem = ArrayElemSizeFromTypeName(lang, global->GetValueType());
	else
		return false;

	/* Evaluate index into rax, spill to rcx. */
	if (!EmitIndexToRax(compiler, text, lang, locals, indexExpr))
		return false;
	if (EmitIsAArch64())
		A64_EmitMovXnXm(text, 1, 0); // x1 = index
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax (index)
	}

	if (local && LocalIsPointerLike(local))
	{
		if (local->isStatic)
		{
			Symbol *stat = FindGlobalVariable(compiler, local->staticName);
			if (!EmitLoadGlobalToRax(compiler, text, stat))
				return false;
		}
		else
			EmitLoadLocalRax64(text, local->offset);
	}
	else if (local && (TypeNameIsArray(local->typeName) || (local->size >= 1 && !local->typeName.Size())))
	{
		if (EmitIsAArch64())
			A64_EmitLeaLocal(text, 0, local->offset);
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x8D);
			EmitRbpDisp(text, 0, local->offset);
		}
	}
	else if (global && GlobalIsByteArray(global))
	{
		if (!EmitLoadGlobalAddrToRax(compiler, text, global))
			return false;
	}
	else
		return false;

	if (EmitIsAArch64())
	{
		if (elem > 1)
		{
			A64_EmitMovXImm64(text, 2, elem);
			A64_EmitInsn(text, 0x9B027C21); // mul x1, x1, x2
		}
		A64_EmitInsn(text, 0x8B010000); // add x0, x0, x1
	}
	else
	{
		if (elem > 1)
		{
			EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC9); EmitU32(text, elem); // imul rcx, rcx, elem
		}
		EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC8); // add rax, rcx
	}
	return true;
}

Symbol *FindClassPointerConversion(Compiler *compiler, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	if (!symbols)
		return nullptr;
	Symbol *current = FindClassByName(compiler, className);
	for (ehs::UInt_64 guard = 0; guard < 64; ++guard)
	{
		ehs::Str_8 owner = current ? current->GetName() : className;
		Symbol *constPtrConv = nullptr;
		for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
		{
			Symbol *sym = &(*symbols)[i];
			if (sym->GetType() != SymbolType::FUNCTION)
				continue;
			if (ClassOwnerOf(compiler, sym->GetName()) != owner)
				continue;
			if (CallableShortName(sym->GetName()) !=
				ConversionShortName(sym->GetValueType(), true, sym->IsPointeeConst()))
				continue;
			if (!sym->IsPointeeConst())
				return sym;
			if (!constPtrConv)
				constPtrConv = sym;
		}
		if (constPtrConv)
			return constPtrConv;
		if (!current || !current->GetParentName().Size())
			break;
		current = FindClassByName(compiler, current->GetParentName());
		if (!current)
			break;
	}
	return nullptr;
}

bool EmitClassConvertedIndexAddrToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Array<Token> &indexExpr,
	ehs::UInt_32 &elemOut)
{
	elemOut = 1;
	LocalVar *local = FindLocal(locals, name);
	if (!local)
		BindGlobalClassReceiver(compiler, text, locals, name);
	local = FindLocal(locals, name);
	if (!local || !LocalIsClassObject(compiler, local))
		return false;
	Symbol *conv = FindClassPointerConversion(compiler, local->typeName);
	if (!conv)
		return false;
	ehs::Str_8 convName = conv->GetName();
	ehs::Str_8 destType = conv->GetValueType();
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, name));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	Symbol *fn = FindCallableByName(compiler, convName);
	if (!fn || !EmitVirtualInstanceCall(compiler, text, lang, locals, name, local->typeName, fn, callArgs))
		return false;
	ehs::UInt_32 ptrSpill = AllocFrameSlots(1);
	if (!ptrSpill)
		return false;
	EmitStoreLocalFromRax(text, ptrSpill, 8);
	if (!EmitIndexToRax(compiler, text, lang, locals, indexExpr))
		return false;
	ehs::UInt_8 elem = PrimitiveSize(lang, destType);
	if (!elem)
		elem = 1;
	elemOut = elem;
	if (elem > 1)
		EmitScaleRax(text, elem);
	ehs::UInt_32 idxSpill = AllocFrameSlots(1);
	if (!idxSpill)
		return false;
	EmitStoreLocalFromRax(text, idxSpill, 8);
	EmitLoadLocalRax64(text, ptrSpill);
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0); /* x1 = pointer */
		EmitLoadLocalRax64(text, idxSpill);
		A64_EmitInsn(text, 0x8B010000); /* add x0, x0, x1 */
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, rax */
		EmitLoadLocalRax64(text, idxSpill);
		EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC8); /* add rax, rcx */
	}
	return true;
}

bool EmitClassConvertedIndexToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Array<Token> &indexExpr)
{
	ehs::UInt_32 elem = 1;
	if (!EmitClassConvertedIndexAddrToRax(compiler, text, lang, locals, name, indexExpr, elem))
		return false;
	if (EmitIsAArch64())
		A64_EmitLoadDerefX0(text, elem ? elem : 8);
	else if (elem == 1)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
	}
	else if (elem == 2)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
	}
	else if (elem == 4)
	{
		EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	return true;
}

bool EmitLoadIndexToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name, const Token &indexTok)
{
	LocalVar *local = FindLocal(locals, name);
	Symbol *global = local ? nullptr : FindGlobalVariable(compiler, name);
	if (!local && !global)
		return false;

	ehs::UInt_32 elem = 1;
	if (local)
	{
		elem = PointeeSize(compiler, lang, local);
		if (TypeNameIsArray(local->typeName))
			elem = ArrayElemBytes(compiler, lang, local->typeName);
		else if (!LocalIsPointerLike(local) && local->size >= 1 && !local->typeName.Size())
			elem = 1;
	}
	else if (!GlobalIsByteArray(global))
		return false;
	else
		elem = ArrayElemSizeFromTypeName(lang, global->GetValueType());

	if (!EmitEffectiveAddressToRax(compiler, text, lang, locals, name, indexTok))
		return false;

	if (LocalIsClassArray(compiler, local))
		return true;

	if (EmitIsAArch64())
	{
		A64_EmitLoadDerefX0(text, elem ? elem : 8);
		return true;
	}
	if (elem == 1)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
	}
	else if (elem == 2)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
	}
	else if (elem == 4)
	{
		EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	return true;
}

/* Nested binary ops used to spill LHS into rcx, then RHS eval (e.g. `b + c`)
 * reused rcx and clobbered it — turning `a < b + c` into `b < b + c`. Spill
 * slots are allocated from the active function's stackSize. */
static ehs::UInt_32 g_binOpSpillDepth = 0;
static ehs::UInt_32 g_binOpSpillMax = 0;
static ehs::UInt_32 g_spillSlotsReady = 0;
static ehs::UInt_32 g_spillSlotOff[64];
static ehs::UInt_32 *g_fnStackSizePtr = nullptr;
/* Live flags of class temporaries in the current function, cleared on entry. */
static bool g_trackTemps = false;
static ehs::Vector<ehs::UInt_32> g_tempLiveOffs;
static ehs::UInt_32 g_fnHiddenRetOff = 0;
static ehs::UInt_32 g_fnClassRetOff = 0;
static ehs::UInt_64 g_classTempSeq = 0;
static ehs::Str_8 g_stmtThisType;
/* Static arrays of the function being compiled. Their names stand for a global array. */
struct StaticArray
{
	ehs::Str_8 name;
	ehs::Str_8 symbolName;
};
static ehs::Vector<StaticArray> g_staticArrays;
/* The class whose method is being compiled. */
static ehs::Str_8 g_bodyThisType;
static ehs::Array<Token> ThisMemberPath(const Token &name);
static ehs::UInt_64 g_fnRetCount = 1;
static bool g_fnCustomMulti = false;
static ehs::Vector<FnRetSlot> g_curRets;
static bool g_fnCompileFailed = false;
static ehs::Str_8 g_activeFnName;
static bool g_inConstructor = false;
static bool g_inDestructor = false;
static bool g_thisConst = false;
static ehs::Vector<ehs::Str_8> g_implicitDtors;
static ehs::Vector<ehs::Str_8> g_implicitCtors;
/* Ends the names of the copy constructor and the copy '=' that the compiler writes for a class. It is part of the
   name so that a program knows them in a library as well. */
static const char *const IMPLICIT_COPY_SUFFIX = "#$copy";

static bool IsImplicitCopy(const ehs::Str_8 &name)
{
	return NameEndsWith(name, IMPLICIT_COPY_SUFFIX);
}
static bool g_hasParentCtorLine = false;
static ehs::UInt_64 g_parentCtorLine = 0;
static const ehs::Vector<ehs::Array<Token>> *g_compileLines = nullptr;
static ehs::Vector<LocalVar> g_debugKept;
static bool g_keepDebugLocals = false;

static void KeepDebugLocals(ehs::Vector<LocalVar> &locals, ehs::UInt_64 from)
{
	if (!g_keepDebugLocals)
		return;
	for (ehs::UInt_64 i = from; i < locals.Size(); ++i)
	{
		if (!locals[i].name.Size() || locals[i].name[0] == '$')
			continue;
		g_debugKept.Push(locals[i]);
	}
}

bool IsImplicitDestructor(const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < g_implicitDtors.Size(); ++i)
		if (g_implicitDtors[i] == name)
			return true;
	return false;
}

bool IsImplicitConstructor(const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < g_implicitCtors.Size(); ++i)
		if (g_implicitCtors[i] == name)
			return true;
	return false;
}

void GenerateImplicitDestructors(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines)
{
	while (g_implicitDtors.Size())
		g_implicitDtors.Pop();

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::UInt_64 count = symbols->Size();
	for (ehs::UInt_64 i = 0; i < count; ++i)
	{
		Symbol *cls = &(*compiler->GetSymbols())[i];
		if (cls->GetType() != SymbolType::CLASS || cls->IsExternal())
			continue;
		ehs::Str_8 owner = cls->GetName();
		ehs::UInt_64 line = cls->GetLine();
		if (FindDestructor(compiler, owner))
			continue;
		if (!ClassNeedsDestruction(compiler, lang, lines, owner))
			continue;
		ehs::Str_8 shortName = DestructorShortClassName(owner);
		ehs::Str_8 name = owner + ".~" + shortName;
		Symbol dtor(SymbolType::DESTRUCTOR, ehs::Str_8(name), line);
		dtor.SetValueType(ehs::Str_8());
		compiler->AddSymbol((Symbol &&)dtor);
		g_implicitDtors.Push(name);
	}
}

bool ClassChainHasConstructor(Compiler *compiler, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	for (ehs::UInt_64 guard = 0; cls && guard < 64; ++guard)
	{
		if (ClassHasConstructor(compiler, cls->GetName()))
			return true;
		if (!cls->GetParentName().Size())
			break;
		cls = FindClassByName(compiler, cls->GetParentName());
	}
	return false;
}

void GenerateImplicitConstructors(Compiler *compiler)
{
	while (g_implicitCtors.Size())
		g_implicitCtors.Pop();

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::UInt_64 count = symbols->Size();
	for (ehs::UInt_64 i = 0; i < count; ++i)
	{
		Symbol *cls = &(*compiler->GetSymbols())[i];
		if (cls->GetType() != SymbolType::CLASS || cls->IsExternal())
			continue;
		ehs::Str_8 owner = cls->GetName();
		if (ClassHasConstructor(compiler, owner))
			continue;
		if (!cls->GetParentName().Size() || !ClassChainHasConstructor(compiler, cls->GetParentName()))
			continue;
		ehs::Str_8 name = owner + "." + MemberShortName(owner);
		Symbol ctor(SymbolType::CONSTRUCTOR, ehs::Str_8(name), cls->GetLine());
		ctor.SetValueType(ehs::Str_8());
		compiler->AddSymbol((Symbol &&)ctor);
		g_implicitCtors.Push(name);
	}
}

/* An object inside another one: the base, a field, or an array of objects. */
struct SubObject
{
	ehs::Str_8 className;
	ehs::UInt_32 offset = 0;
	ehs::UInt_32 elemSize = 0;
	/* 0 for a single object. */
	ehs::UInt_64 count = 0;
	bool base = false;
};

/* The objects inside className by offset. */
static void CollectSubObjects(Compiler *compiler, const Language *lang, const ehs::Str_8 &className,
	ehs::Vector<SubObject> &out)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return;
	const ehs::Str_8 owner = cls->GetName();
	Symbol *base = cls->GetParentName().Size() ? FindClassByName(compiler, cls->GetParentName()) : nullptr;
	if (base)
	{
		SubObject sub;
		sub.className = base->GetName();
		sub.elemSize = (ehs::UInt_32)base->GetSize();
		sub.base = true;
		out.Push((SubObject &&)sub);
	}
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *member = &(*symbols)[i];
		if (member->GetType() != SymbolType::MEMBER || !IsOwnMemberOf(member->GetName(), owner) ||
			MemberIsPointerStorage(compiler, lang, member))
			continue;
		Symbol *type = FindClassByName(compiler, member->GetValueType());
		if (!type || type->GetType() != SymbolType::CLASS)
			continue;
		SubObject sub;
		sub.className = type->GetName();
		sub.offset = (ehs::UInt_32)member->GetAddress();
		sub.elemSize = TypeAllocSize(compiler, lang, sub.className);
		sub.count = member->IsArray() && sub.elemSize ? member->GetSize() / sub.elemSize : 0;
		ehs::UInt_64 at = out.Size();
		out.Push(sub);
		for (; at > 0 && !out[at - 1].base && out[at - 1].offset > sub.offset; --at)
			out[at] = out[at - 1];
		out[at] = sub;
	}
}

static Symbol *FindCopyCtor(Compiler *compiler, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() == SymbolType::CONSTRUCTOR && CtorBelongsToClass(compiler, sym, className) &&
			CtorIsCopy(compiler, sym))
			return sym;
	}
	return nullptr;
}

/* The class that stops className from being copied, or nothing. */
static ehs::Str_8 CopyBlockedBy(Compiler *compiler, const Language *lang, const ehs::Str_8 &className)
{
	if (Symbol *copy = FindCopyCtor(compiler, className))
		return copy->IsPrivate() && !IsImplicitCopy(copy->GetName()) ? className : ehs::Str_8();
	if (ClassHasUserMove(compiler, className) && !ClassHasUserCopy(compiler, className))
		return className;
	ehs::Vector<SubObject> subs;
	CollectSubObjects(compiler, lang, className, subs);
	for (ehs::UInt_64 i = 0; i < subs.Size(); ++i)
	{
		const ehs::Str_8 blocked = CopyBlockedBy(compiler, lang, subs[i].className);
		if (blocked.Size())
			return blocked;
	}
	return {};
}

static bool RejectBlockedCopy(Compiler *compiler, const Language *lang, const ehs::Str_8 &className)
{
	const ehs::Str_8 blocked = CopyBlockedBy(compiler, lang, className);
	if (!blocked.Size())
		return false;
	Symbol *cls = FindClassByName(compiler, className);
	if (cls && cls->GetName() != blocked && className != blocked)
		LangErr("Cannot copy " + className + "; it contains " + blocked + ", which cannot be copied.");
	else
		LangErr("Cannot copy " + className + "; the class defines a move and no copy.");
	return true;
}

/* Whether className or an object inside it has a copy constructor, or a copy '=' when assign is set. */
static bool ClassNeedsCopy(Compiler *compiler, const Language *lang, const ehs::Str_8 &className, bool assign)
{
	if (assign ? FindCopyAssign(compiler, className) != nullptr : FindCopyCtor(compiler, className) != nullptr)
		return true;
	ehs::Vector<SubObject> subs;
	CollectSubObjects(compiler, lang, className, subs);
	for (ehs::UInt_64 i = 0; i < subs.Size(); ++i)
		if (ClassNeedsCopy(compiler, lang, subs[i].className, assign))
			return true;
	return false;
}

/* A class whose fields or base know how to copy themselves gets a copy constructor and a copy '=' that use them.
   Copying the bytes would give one resource two owners. */
void GenerateImplicitCopies(Compiler *compiler, const Language *lang)
{
	const ehs::UInt_64 count = compiler->GetSymbols()->Size();
	for (ehs::UInt_64 i = 0; i < count; ++i)
	{
		Symbol *cls = &(*compiler->GetSymbols())[i];
		if (cls->GetType() != SymbolType::CLASS || cls->IsExternal())
			continue;
		const ehs::Str_8 owner = cls->GetName();
		const ehs::UInt_64 line = cls->GetLine();
		Symbol *copy = FindCopyCtor(compiler, owner);
		if ((copy && !IsImplicitCopy(copy->GetName())) || CopyBlockedBy(compiler, lang, owner).Size())
			continue;
		const bool wantCtor = ClassNeedsCopy(compiler, lang, owner, false);
		const bool wantAssign = !FindCopyAssign(compiler, owner) && ClassNeedsCopy(compiler, lang, owner, true);
		auto add = [&](const SymbolType &type, const ehs::Str_8 &name, const ehs::Str_8 &valueType)
		{
			Symbol sym(type, name + IMPLICIT_COPY_SUFFIX, line);
			sym.SetValueType(ehs::Str_8(valueType));
			SymbolParam param(ehs::Str_8(owner), ehs::Str_8("src"), false);
			param.reference = true;
			param.pointeeConst = true;
			sym.AddParam((SymbolParam &&)param);
			compiler->AddSymbol((Symbol &&)sym);
		};
		if (wantCtor)
			add(SymbolType::CONSTRUCTOR, owner + "." + DestructorShortClassName(owner), {});
		if (wantAssign)
			add(SymbolType::FUNCTION, owner + ".=", "Void");
	}
}

ehs::Str_8 SymbolOwnerClass(Compiler *compiler, Symbol *sym)
{
	if (!sym)
		return {};
	ehs::Str_8 full = sym->GetName();
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < full.Size(); ++i)
		if (full[i] == '.')
			cut = i;
	if (!cut)
		return {};
	ehs::Str_8 owner(&full[0], cut);
	Symbol *cls = FindClassByName(compiler, owner);
	return cls ? cls->GetName() : ehs::Str_8();
}

bool ClassDerivesFrom(Compiler *compiler, const ehs::Str_8 &derived, const ehs::Str_8 &base)
{
	if (!derived.Size() || !base.Size())
		return false;
	Symbol *cls = FindClassByName(compiler, derived);
	for (ehs::UInt_64 guard = 0; cls && guard < 64; ++guard)
	{
		if (cls->GetName() == base)
			return true;
		if (!cls->GetParentName().Size())
			break;
		cls = FindClassByName(compiler, cls->GetParentName());
	}
	return false;
}

bool CheckSymbolAccess(Compiler *compiler, Symbol *sym)
{
	if (!sym || (!sym->IsPrivate() && !sym->IsProtected()))
		return true;

	ehs::Str_8 owner = SymbolOwnerClass(compiler, sym);
	if (!owner.Size())
	{
		/* File-scope Priv stays visible inside the defining compilation.
		   Imported Priv symbols stay hidden from consumers. */
		if (sym->IsPrivate() && sym->IsExternal())
		{
			LangErr("'" + sym->GetName() + "' is Priv.");
			return false;
		}
		return true;
	}

	ehs::Str_8 current = g_stmtThisType;
	if (sym->IsPrivate())
	{
		if (current.Size() && (current == owner || (FindClassByName(compiler, current) &&
			FindClassByName(compiler, current)->GetName() == owner)))
			return true;
		LangErr("'" + sym->GetName() + "' is Priv.");
		return false;
	}

	if (current.Size() && ClassDerivesFrom(compiler, current, owner))
		return true;
	LangErr("'" + sym->GetName() + "' is Prot.");
	return false;
}

Symbol *FindStaticMember(Compiler *compiler, const ehs::Str_8 &typeName, const ehs::Str_8 &memberName)
{
	Symbol *cls = FindClassByName(compiler, typeName);
	ehs::Str_8 owner = cls ? cls->GetName() : typeName;
	for (ehs::UInt_64 guard = 0; guard < 64; ++guard)
	{
		Symbol *var = FindGlobalVariable(compiler, owner + "." + memberName);
		if (var && var->IsStatic())
			return var;
		Symbol *typeSym = FindClassByName(compiler, owner);
		if (!typeSym || !typeSym->GetParentName().Size())
			break;
		Symbol *parent = FindClassByName(compiler, typeSym->GetParentName());
		if (!parent)
			break;
		owner = parent->GetName();
	}
	return nullptr;
}

bool RejectConstWrite(const ehs::Str_8 &name)
{
	LangErr("Cannot assign to Const '" + name + "'.");
	return false;
}

bool RejectPointeeWrite(const ehs::Str_8 &name)
{
	LangErr("Cannot write through Const '" + name + "'.");
	return false;
}

static bool StorageIsConst(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	bool byValue);

static bool RejectConstAddress(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	bool destConst)
{
	if (destConst || !expr.Size() || expr[0].GetValue() != "&" || expr.Size() < 2)
		return true;
	const ehs::Array<Token> target(&expr[1], expr.Size() - 1);
	if (!StorageIsConst(compiler, locals, target, false))
		return true;
	ehs::Str_8 name = target[target.Size() - 1].GetValue();
	LangErr("Cannot take the address of constant '" + name + "'.");
	return false;
}

static bool RejectConstBinding(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &rhs,
	bool destConst)
{
	if (destConst || !rhs.Size())
		return true;
	if (rhs[0].GetValue() == "&")
		return RejectConstAddress(compiler, locals, rhs, false);
	if (!StorageIsConst(compiler, locals, rhs, false))
		return true;
	LangErr("Cannot take the address of constant '" + rhs[rhs.Size() - 1].GetValue() + "'.");
	return false;
}

static bool ExprKeepsArrayLength(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr)
{
	if (expr.Size() == 1 && expr[0].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		return local && local->isArrayPtr;
	}
	return expr.Size() >= 4 && expr[0].GetType() == TokenT::KEYWORD && expr[0].GetValue() == "New" &&
		expr[2].GetValue() == "[";
}

static void RememberLocalConst(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &init)
{
	if (!locals.Size() || !init.Size())
		return;
	ehs::SInt_64 value = 0;
	if (!EvalConstTokens(compiler, &locals, init, 0, init.Size(), value))
		return;
	locals[locals.Size() - 1].hasConstValue = true;
	locals[locals.Size() - 1].constValue = (ehs::UInt_64)value;
}

bool LocalPointeeIsConst(LocalVar *local)
{
	return local && local->isPtr && local->pointeeConst;
}

bool ClassReceiverIsConst(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &objName)
{
	if (objName == "this")
		return g_thisConst;
	LocalVar *obj = FindLocal(locals, objName);
	if (!obj)
		return false;
	if (obj->isPtr)
	{
		if (obj->isGlobalObj)
			return obj->isConst && FindClassByName(compiler, obj->typeName);
		if (obj->isClassVal)
			return obj->isConst && FindClassByName(compiler, obj->typeName);
		return obj->pointeeConst && FindClassByName(compiler, obj->typeName);
	}
	if (!obj->isConst)
		return false;
	return FindClassByName(compiler, obj->typeName) != nullptr;
}

bool MemberPointeeIsConst(Compiler *compiler, const ehs::Str_8 &owner, const ehs::Str_8 &memberName)
{
	Symbol *member = FindMember(compiler, owner, memberName);
	return member && member->IsPointeeConst();
}

/* True when expr names storage that cannot be written. byValue: a pointer stands for what it points to. */
static bool StorageIsConst(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	bool byValue)
{
	PathType path;
	if (PathTypeOf(compiler, nullptr, locals, expr, path))
		return path.kind == PathKind::POINTER && byValue ? path.pointeeConst : path.isConst;
	if (expr.Size() != 1 || expr[0].GetType() != TokenT::IDENTIFIER || FindLocal(locals, expr[0].GetValue()))
		return false;
	Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
	return global && global->IsConst();
}

static bool RejectConstArg(const ehs::Array<Token> &expr)
{
	LangErr("Cannot pass Const '" + PathText(expr) + "' to a parameter that can modify it.");
	return false;
}

bool ArgExprPointeeConst(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Vector<Token> &argToks)
{
	PathType path;
	if (argToks.Size())
	{
		const bool addressOf = argToks[0].GetValue() == "&" && argToks.Size() > 1;
		const ehs::Array<Token> expr(&argToks[addressOf ? 1 : 0], argToks.Size() - (addressOf ? 1 : 0));
		if (addressOf)
			return StorageIsConst(compiler, locals, expr, false);
		if (GeneralPath(compiler, nullptr, locals, expr, path))
			return path.kind == PathKind::POINTER ? path.pointeeConst : path.isConst;
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(g_pathLang, expr, target, inc, post))
			return StepTypeOf(compiler, nullptr, locals, target, path) && path.kind == PathKind::POINTER &&
				path.pointeeConst;
	}
	if (argToks.Size() != 1 || argToks[0].GetType() != TokenT::IDENTIFIER)
		return false;
	if (argToks[0].GetValue() == "this")
		return g_thisConst && !g_inConstructor;
	LocalVar *local = FindLocal(locals, argToks[0].GetValue());
	if (local)
		return local->isPtr && local->pointeeConst;
	Symbol *global = FindGlobalVariable(compiler, argToks[0].GetValue());
	if (!global && g_stmtThisType.Size())
		global = FindStaticMember(compiler, g_stmtThisType, argToks[0].GetValue());
	if (global && global->IsPointeeConst())
		return true;
	if (g_stmtThisType.Size())
		return MemberPointeeIsConst(compiler, g_stmtThisType, argToks[0].GetValue());
	return false;
}

bool RejectConstCall(const ehs::Str_8 &objName, const ehs::Str_8 &methodName)
{
	if (objName.Size() && objName[0] == '$')
		LangErr("Cannot call '" + methodName + "' on a Const object.");
	else
		LangErr("Cannot call '" + methodName + "' on Const '" + objName + "'.");
	return false;
}

bool CheckConstReceiverCall(Compiler *compiler, ehs::Vector<LocalVar> &locals, Symbol *fn,
	const ehs::Vector<ehs::Vector<Token>> &args)
{
	if (!fn || !FunctionTakesThis(compiler, fn))
		return true;
	if (fn->GetType() == SymbolType::CONSTRUCTOR || fn->GetType() == SymbolType::DESTRUCTOR)
		return true;
	if (fn->IsConst())
		return true;
	if (!args.Size() || args[0].Size() != 1 || args[0][0].GetType() != TokenT::IDENTIFIER)
		return true;
	if (!ClassReceiverIsConst(compiler, locals, args[0][0].GetValue()))
		return true;
	return RejectConstCall(args[0][0].GetValue(), CallableShortName(fn->GetName()));
}

static ehs::UInt_32 AllocBinOpSpillSlot()
{
	++g_binOpSpillDepth;
	if (g_binOpSpillDepth > g_binOpSpillMax)
		g_binOpSpillMax = g_binOpSpillDepth;
	if (g_binOpSpillDepth < 64 && g_binOpSpillDepth > g_spillSlotsReady && g_fnStackSizePtr)
	{
		ehs::UInt_32 &ss = *g_fnStackSizePtr;
		ss += 8;
		while (ss % 8)
			++ss;
		g_spillSlotOff[g_binOpSpillDepth] = ss;
		g_spillSlotsReady = g_binOpSpillDepth;
	}
	if (g_binOpSpillDepth > 0 && g_binOpSpillDepth < 64 && g_spillSlotOff[g_binOpSpillDepth])
		return g_spillSlotOff[g_binOpSpillDepth];
	return 8;
}

static void ReleaseBinOpSpillSlot()
{
	if (g_binOpSpillDepth)
		--g_binOpSpillDepth;
}

/* open must index the callee's '('; finds the matching ')' with nesting. */
static bool MatchCallParens(const ehs::Array<Token> &toks, ehs::UInt_64 open, ehs::UInt_64 &closeOut)
{
	if (open >= toks.Size() || toks[open].GetValue() != "(")
		return false;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = open; i < toks.Size(); ++i)
	{
		if (toks[i].GetValue() == "(")
			++depth;
		else if (toks[i].GetValue() == ")")
		{
			--depth;
			if (depth == 0)
			{
				closeOut = i;
				return true;
			}
		}
	}
	return false;
}

static bool TokenIsName(const Token &tok)
{
	return tok.GetType() == TokenT::IDENTIFIER || tok.GetType() == TokenT::TYPE;
}

static bool ReadColonColon(const ehs::Array<Token> &toks, ehs::UInt_64 &i)
{
	if (i < toks.Size() && toks[i].GetValue() == "::")
	{
		++i;
		return true;
	}
	if (i + 1 < toks.Size() && toks[i].GetValue() == ":" && toks[i + 1].GetValue() == ":")
	{
		i += 2;
		return true;
	}
	return false;
}

static ehs::Str_8 LastScopeName(const ehs::Str_8 &q)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i + 1 < q.Size(); ++i)
		if (q[i] == ':' && q[i + 1] == ':')
			cut = i + 2;
	if (!cut)
		return q;
	return ehs::Str_8(&q[cut], q.Size() - cut);
}

/* IDENT (:: IDENT)*  — namespace and enum access uses '::'. */
static bool ParseColonQualifiedName(const ehs::Array<Token> &toks, ehs::UInt_64 start, ehs::Str_8 &name,
	ehs::UInt_64 &after, bool needQual)
{
	if (start >= toks.Size() || !TokenIsName(toks[start]))
		return false;
	name = toks[start].GetValue();
	ehs::UInt_64 i = start + 1;
	bool saw = false;
	while (true)
	{
		ehs::UInt_64 sep = i;
		if (!ReadColonColon(toks, i))
			break;
		if (i >= toks.Size() || !TokenIsName(toks[i]))
		{
			i = sep;
			break;
		}
		name = name + "::" + toks[i].GetValue();
		saw = true;
		++i;
	}
	after = i;
	return needQual ? saw : true;
}

static bool LooksLikeDottedClassStaticCall(Compiler *compiler, const ehs::Array<Token> &toks, ehs::UInt_64 start,
	ehs::Str_8 &className, ehs::Str_8 &methodName)
{
	className = {};
	methodName = {};
	if (start + 3 >= toks.Size())
		return false;
	if (!TokenIsName(toks[start]) || toks[start + 1].GetValue() != "." ||
		!TokenIsName(toks[start + 2]) || toks[start + 3].GetValue() != "(")
		return false;
	if (!FindClassByName(compiler, toks[start].GetValue()))
		return false;
	Symbol *method = FindClassMethod(compiler, toks[start].GetValue(), toks[start + 2].GetValue());
	if (!method || !method->IsStatic())
		return false;
	ehs::UInt_64 close = 0;
	if (!MatchCallParens(toks, start + 3, close) || close + 1 != toks.Size())
		return false;
	className = toks[start].GetValue();
	methodName = toks[start + 2].GetValue();
	return true;
}

static bool RejectDottedClassStaticCall(Compiler *compiler, const ehs::Array<Token> &toks, ehs::UInt_64 start)
{
	ehs::Str_8 className;
	ehs::Str_8 methodName;
	if (!LooksLikeDottedClassStaticCall(compiler, toks, start, className, methodName))
		return false;
	LangErr("Static method '" + methodName + "' is called as " + className + "::" + methodName + "().");
	return true;
}

/* Bare Func(, namespace Ns::Func( / ehs::Ns::Func(, or class static Type::Method(. */
static bool ParseCallName(Compiler *compiler, const ehs::Array<Token> &toks, ehs::UInt_64 start,
	ehs::Str_8 &callName, ehs::UInt_64 &open)
{
	callName = {};
	(void)compiler;

	ehs::Str_8 name;
	ehs::UInt_64 after = 0;
	if (!ParseColonQualifiedName(toks, start, name, after, false))
		return false;
	if (after >= toks.Size() || toks[after].GetValue() != "(")
		return false;
	callName = name;
	open = after;
	return true;
}

static bool LooksLikeDottedNamespaceAccess(Compiler *compiler, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &toks, ehs::UInt_64 start)
{
	if (start >= toks.Size() || !TokenIsName(toks[start]))
		return false;
	ehs::Str_8 left = toks[start].GetValue();
	if (left == "this" || FindLocal(locals, left) || FindClassByName(compiler, left))
		return false;
	if (GlobalIsClassObject(compiler, FindGlobalVariable(compiler, left)))
		return false;
	ehs::UInt_64 i = start + 1;
	bool sawDot = false;
	while (i + 1 < toks.Size() && toks[i].GetValue() == "." && TokenIsName(toks[i + 1]))
	{
		sawDot = true;
		i += 2;
	}
	if (!sawDot)
		return false;
	if (i < toks.Size() && toks[i].GetValue() == "(")
	{
		ehs::UInt_64 close = 0;
		if (!MatchCallParens(toks, i, close))
			return false;
		return close + 1 == toks.Size();
	}
	return i == toks.Size();
}

Symbol *FindFunctionByCallName(Compiler *compiler, const ehs::Str_8 &name);
Symbol *FindGlobalVariable(Compiler *compiler, const ehs::Str_8 &name);

static bool NameHasScopeSep(const ehs::Str_8 &name)
{
	return name.Contains("::") || name.Contains(".");
}

static Symbol *FindQualifiedGlobal(Compiler *compiler, const ehs::Str_8 &q)
{
	return FindGlobalVariable(compiler, q);
}

static ehs::UInt_64 ScopePrefixScore(const ehs::Str_8 &full, const ehs::Str_8 &scope)
{
	if (!scope.Size() || !full.Size())
		return 0;
	ehs::UInt_64 n = scope.Size() < full.Size() ? scope.Size() : full.Size();
	ehs::UInt_64 i = 0;
	while (i < n && full[i] == scope[i])
		++i;
	/* Prefer breaks on '::' boundaries. */
	while (i > 0 && full[i - 1] != ':')
		--i;
	return i;
}

ehs::UInt_8 TypeFloatWidth(const ehs::Str_8 &typeName)
{
	if (typeName == "Float_32")
		return 4;
	if (typeName == "Float_64")
		return 8;
	return 0;
}

bool TypeIsFloat(const ehs::Str_8 &typeName)
{
	return TypeFloatWidth(typeName) != 0;
}

bool TypeIsUnsigned(const Language *lang, const ehs::Str_8 &typeName)
{
	if (!typeName.Size() || TypeIsFloat(typeName))
		return false;
	if (lang)
	{
		const Primitive *p = lang->GetPrimitive(typeName);
		if (p)
			return p->GetSignedness() == Signedness::UNSIGNED;
	}
	if (typeName.Size() && (typeName[0] == 'U' || typeName[0] == 'B' || typeName[0] == 'C'))
		return true;
	return typeName == "Bool";
}

static bool TokenHasDot(const Token &tok)
{
	if (tok.GetType() != TokenT::NUMBER)
		return false;
	ehs::Str_8 v = tok.GetValue();
	for (ehs::UInt_64 i = 0; i < v.Size(); ++i)
		if (v[i] == '.')
			return true;
	return false;
}

static double TokenToF64(const Token &tok, bool neg)
{
	bool ok = false;
	ehs::UInt_64 bits = ParseLiteral(tok, ok);
	double d = 0.0;
	if (TokenHasDot(tok))
		memcpy(&d, &bits, sizeof(d));
	else
		d = (double)(ehs::SInt_64)bits;
	if (neg)
		d = -d;
	return d;
}

ehs::UInt_64 ConvertConstBits(const Language *lang, const Token &tok, bool neg, const ehs::Str_8 &destType)
{
	ehs::UInt_8 dw = TypeFloatWidth(destType);
	if (dw)
	{
		double d = TokenToF64(tok, neg);
		if (dw == 4)
		{
			float f = (float)d;
			ehs::UInt_32 bits = 0;
			memcpy(&bits, &f, 4);
			return bits;
		}
		ehs::UInt_64 bits = 0;
		memcpy(&bits, &d, 8);
		return bits;
	}

	if (TokenHasDot(tok))
	{
		double d = TokenToF64(tok, neg);
		if (TypeIsUnsigned(lang, destType))
			return (ehs::UInt_64)d;
		return (ehs::UInt_64)(ehs::SInt_64)d;
	}

	bool ok = false;
	ehs::UInt_64 v = ParseLiteral(tok, ok);
	return neg ? 0 - v : v;
}

static void X64_BitsToXmm0(Section *text, ehs::UInt_8 w)
{
	if (w == 4)
	{
		EmitU8(text, 0x66); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xC0); /* movd xmm0, eax */
	}
	else
	{
		EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xC0);
	}
}

static void X64_Xmm0ToBits(Section *text, ehs::UInt_8 w)
{
	if (w == 4)
	{
		EmitU8(text, 0x66); EmitU8(text, 0x0F); EmitU8(text, 0x7E); EmitU8(text, 0xC0); /* movd eax, xmm0 */
	}
	else
	{
		EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x7E); EmitU8(text, 0xC0);
	}
}

static void X64_BitsToXmm1FromRdx(Section *text, ehs::UInt_8 w)
{
	if (w == 4)
	{
		EmitU8(text, 0x66); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xCA);
	}
	else
	{
		EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xCA);
	}
}

void EmitFloatAddOne(Section *text, ehs::UInt_8 width)
{
	if (EmitIsAArch64())
	{
		A64_EmitBitsToFp(text, width, 0);
		if (width == 4)
		{
			A64_EmitInsn(text, 0x1E2E1001); /* fmov s1, #1.0 */
			A64_EmitInsn(text, 0x1E212800); /* fadd s0, s0, s1 */
		}
		else
		{
			A64_EmitInsn(text, 0x1E6E1001); /* fmov d1, #1.0 */
			A64_EmitInsn(text, 0x1E612800); /* fadd d0, d0, d1 */
		}
		A64_EmitFpToBits(text, width, 0);
		return;
	}
	X64_BitsToXmm0(text, width);
	if (width == 4)
	{
		EmitMovEaxImm32(text, 0x3F800000u);
		EmitU8(text, 0x66); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xC8); /* movd xmm1, eax */
		EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x58); EmitU8(text, 0xC1);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0x3FF0000000000000ull);
		EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xC8);
		EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x58); EmitU8(text, 0xC1);
	}
	X64_Xmm0ToBits(text, width);
}

/* Narrow integers sit zero-extended in rax. Widens a signed one to 64 bits with its sign. */
void EmitSignExtendRax(Section *text, const ExprVal &val)
{
	if (val.floatW || val.uns || val.intSize >= 8)
		return;
	if (EmitIsAArch64())
	{
		A64_EmitInsn(text, val.intSize == 1 ? 0x93401C00u : val.intSize == 2 ? 0x93403C00u : 0x93407C00u); /* sxtb/sxth/sxtw */
		return;
	}
	EmitU8(text, 0x48);
	if (val.intSize == 4)
	{
		EmitU8(text, 0x63); EmitU8(text, 0xC0); /* movsxd rax, eax */
		return;
	}
	EmitU8(text, 0x0F); EmitU8(text, val.intSize == 1 ? 0xBE : 0xBF); EmitU8(text, 0xC0); /* movsx rax, al/ax */
}

/* Drops the bits a narrower return type does not have. */
static void EmitNarrowRax(Section *text, const Language *lang, const ExprVal &from, const ehs::Str_8 &toType)
{
	if (from.floatW || from.literal || !lang || !lang->GetPrimitive(toType) || TypeIsFloat(toType))
		return;
	const ehs::UInt_8 size = PrimitiveSize(lang, toType);
	if (!size || size >= from.intSize)
		return;
	if (EmitIsAArch64())
	{
		A64_EmitInsn(text, size == 1 ? 0x53001C00u : size == 2 ? 0x53003C00u : 0x2A0003E0u); /* uxtb/uxth/mov w0 */
		return;
	}
	if (size == 4)
	{
		EmitU8(text, 0x89); EmitU8(text, 0xC0); /* mov eax, eax */
		return;
	}
	EmitU8(text, 0x0F); EmitU8(text, size == 1 ? 0xB6 : 0xB7); EmitU8(text, 0xC0); /* movzx eax, al/ax */
}

void EmitRaxTruthyTest(Section *text, const ExprVal &val)
{
	const ehs::UInt_8 floatW = val.floatW;
	if (!floatW)
	{
		if (EmitIsAArch64())
		{
			if (val.intSize == 8)
				A64_EmitTestX0(text);
			else
				A64_EmitInsn(text, 0x6A00001F); /* tst w0, w0 */
		}
		else
		{
			if (val.intSize == 8)
				EmitU8(text, 0x48);
			EmitU8(text, 0x85); EmitU8(text, 0xC0);
		}
		return;
	}
	if (EmitIsAArch64())
	{
		A64_EmitAndX0ImmSignClear(text, floatW);
		A64_EmitTestX0(text);
		return;
	}
	if (floatW == 4)
	{
		EmitU8(text, 0xA9); EmitU32(text, 0x7FFFFFFFu); /* test eax, 0x7fffffff */
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0xBA); EmitU64(text, 0x7FFFFFFFFFFFFFFFull);
		EmitU8(text, 0x48); EmitU8(text, 0x85); EmitU8(text, 0xD0); /* test rax, rdx */
	}
}

static void EmitIntToFloatRax(Section *text, const ExprVal &from, ehs::UInt_8 toW)
{
	if (from.intSize < 4)
		EmitSignExtendRax(text, from);
	bool int64 = from.intSize == 8;
	if (EmitIsAArch64())
	{
		if (from.uns && int64)
			A64_EmitIntToFloat(text, toW, true, true);
		else if (from.uns)
			A64_EmitIntToFloat(text, toW, true, false);
		else if (int64)
			A64_EmitIntToFloat(text, toW, false, true);
		else
		{
			if (from.intSize == 4)
			{
				/* sign-extend w0 already in x0 low; use 32-bit scvtf */
				A64_EmitIntToFloat(text, toW, false, false);
			}
			else
				A64_EmitIntToFloat(text, toW, false, false);
		}
		return;
	}

	if (from.uns && int64)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x85); EmitU8(text, 0xC0); /* test rax, rax */
		ehs::UInt_64 jnsAt = text->Size();
		EmitU8(text, 0x0F); EmitU8(text, 0x89); EmitU32(text, 0);
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC2); /* mov rdx, rax */
		EmitU8(text, 0x48); EmitU8(text, 0xD1); EmitU8(text, 0xE8); /* shr rax, 1 */
		EmitU8(text, 0x83); EmitU8(text, 0xE2); EmitU8(text, 0x01); /* and edx, 1 */
		EmitU8(text, 0x48); EmitU8(text, 0x09); EmitU8(text, 0xD0); /* or rax, rdx */
		if (toW == 4)
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x58); EmitU8(text, 0xC0); /* addss xmm0,xmm0 */
		}
		else
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x58); EmitU8(text, 0xC0);
		}
		ehs::UInt_64 jmpAt = text->Size();
		EmitJmpRel32(text, 0);
		ehs::UInt_64 smallAt = text->Size();
		if (toW == 4)
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
		}
		else
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
		}
		ehs::UInt_64 doneAt = text->Size();
		PatchCondBrRel(text, jnsAt, smallAt);
		PatchJmpRel(text, jmpAt, doneAt);
		X64_Xmm0ToBits(text, toW);
		return;
	}

	if (toW == 4)
	{
		if (int64 && !from.uns)
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
		}
		else if (from.uns)
		{
			/* zero-extended already; cvtsi2ss xmm0, rax */
			EmitU8(text, 0xF3); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
		}
		else
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0); /* cvtsi2ss xmm0, eax */
		}
	}
	else
	{
		if (int64 || from.uns)
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
		}
		else
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
		}
	}
	X64_Xmm0ToBits(text, toW);
}

static void EmitFloatToIntRax(Section *text, ehs::UInt_8 fromW, const ehs::Str_8 &toType, const Language *lang)
{
	bool uns = TypeIsUnsigned(lang, toType);
	ehs::UInt_8 sz = 8;
	if (lang && lang->GetPrimitive(toType))
		sz = PrimitiveSize(lang, toType);
	bool int64 = sz == 8;

	if (EmitIsAArch64())
	{
		A64_EmitFloatToInt(text, fromW, uns, int64 || sz > 4);
		if (sz == 1)
			A64_EmitInsn(text, 0x53001C00); /* uxtb w0, w0 */
		else if (sz == 2)
			A64_EmitInsn(text, 0x53003C00); /* uxth w0, w0 */
		return;
	}

	X64_BitsToXmm0(text, fromW);
	if (uns && int64)
	{
		/* Promote to f64, then convert values in [0, 2^64). */
		if (fromW == 4)
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x5A); EmitU8(text, 0xC0); /* cvtss2sd */
		}
		EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xD0); /* movsd xmm2, xmm0 */
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0x43E0000000000000ull); /* 2^63 */
		EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xC8);
		EmitU8(text, 0x66); EmitU8(text, 0x0F); EmitU8(text, 0x2E); EmitU8(text, 0xD1); /* ucomisd xmm2, xmm1 */
		ehs::UInt_64 jbAt = text->Size();
		EmitU8(text, 0x0F); EmitU8(text, 0x82); EmitU32(text, 0); /* jb small */
		EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x5C); EmitU8(text, 0xD1); /* subsd xmm2, xmm1 */
		EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC2); /* cvttsd2si rax, xmm2 */
		EmitU8(text, 0x48); EmitU8(text, 0xBA); EmitU64(text, 0x8000000000000000ull);
		EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xD0); /* add rax, rdx */
		ehs::UInt_64 jmpAt = text->Size();
		EmitJmpRel32(text, 0);
		ehs::UInt_64 smallAt = text->Size();
		EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC2);
		ehs::UInt_64 doneAt = text->Size();
		PatchCondBrRel(text, jbAt, smallAt);
		PatchJmpRel(text, jmpAt, doneAt);
	}
	else if (fromW == 4)
	{
		if (int64)
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC0);
		}
		else
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC0);
		}
	}
	else
	{
		if (int64)
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC0);
		}
		else
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC0);
		}
	}

	if (sz == 1)
	{
		EmitU8(text, 0x25); EmitU32(text, 0xFF);
	}
	else if (sz == 2)
	{
		EmitU8(text, 0x25); EmitU32(text, 0xFFFF);
	}
	else if (sz == 4)
	{
		EmitU8(text, 0x89); EmitU8(text, 0xC0);
	}
}

void EmitConvertRaxToType(Section *text, const Language *lang, const ExprVal &from, const ehs::Str_8 &toType)
{
	ehs::UInt_8 toW = TypeFloatWidth(toType);
	if (!from.floatW && !toW)
	{
		const ehs::UInt_8 size = lang && lang->GetPrimitive(toType) ? PrimitiveSize(lang, toType) : 8;
		if (size > from.intSize)
			EmitSignExtendRax(text, from);
		return;
	}
	if (from.floatW && toW)
	{
		if (from.floatW == toW)
			return;
		if (EmitIsAArch64())
			A64_EmitFloatCvt(text, from.floatW, toW);
		else
		{
			X64_BitsToXmm0(text, from.floatW);
			if (from.floatW == 4)
			{
				EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x5A); EmitU8(text, 0xC0); /* cvtss2sd */
			}
			else
			{
				EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x5A); EmitU8(text, 0xC0); /* cvtsd2ss */
			}
			X64_Xmm0ToBits(text, toW);
		}
		return;
	}
	if (!from.floatW && toW)
	{
		EmitIntToFloatRax(text, from, toW);
		return;
	}
	if (from.floatW && !toW)
		EmitFloatToIntRax(text, from.floatW, toType, lang);
}

static ehs::SInt_32 FloatOpPrec(const ehs::Str_8 &op)
{
	if (op == "||") return 1;
	if (op == "&&") return 2;
	if (op == "|") return 3;
	if (op == "^") return 4;
	if (op == "&") return 5;
	if (op == "==" || op == "!=") return 6;
	if (op == "<" || op == ">" || op == "<=" || op == ">=") return 7;
	if (op == "<<" || op == ">>") return 8;
	if (op == "+" || op == "-") return 9;
	if (op == "*" || op == "/" || op == "%") return 10;
	return -1;
}

/* True for the tokens between the brackets of a cast: UInt_8, Const UInt_8, Item * */
static bool IsCastType(const ehs::Array<Token> &expr, ehs::UInt_64 from, ehs::UInt_64 to)
{
	if (from < to && expr[from].GetType() == TokenT::KEYWORD && expr[from].GetValue() == "Const")
		++from;
	if (to == from + 1)
		return expr[from].GetType() == TokenT::TYPE;
	return to == from + 2 && expr[from + 1].GetValue() == "*" &&
		(expr[from].GetType() == TokenT::TYPE || expr[from].GetType() == TokenT::IDENTIFIER);
}

/* Rightmost binary operator of the lowest precedence, or -1. An operator with no operand before it is unary. */
static ehs::SInt_64 FindBinaryOperator(const ehs::Array<Token> &expr)
{
	ehs::SInt_32 bestPrec = 100;
	ehs::SInt_64 bestIdx = -1;
	ehs::SInt_32 depth = 0;
	bool operand = false;
	bool castStart = false;
	ehs::UInt_64 open = 0;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		const TokenT type = expr[i].GetType();
		const bool isOperator = type == TokenT::UNARY_OPERATOR || type == TokenT::COMPOUND_OPERATOR;
		if (type != TokenT::STRING && type != TokenT::CHARACTER)
		{
			if (v == "(" || v == "[")
			{
				if (depth++ == 0)
				{
					castStart = !operand && v == "(";
					open = i;
				}
			}
			else if ((v == ")" || v == "]") && --depth == 0 && castStart && IsCastType(expr, open + 1, i))
			{
				operand = false;
				continue;
			}
		}
		if (depth == 0 && isOperator)
		{
			const ehs::SInt_32 p = operand ? FloatOpPrec(v) : -1;
			if (p > 0 && p <= bestPrec)
			{
				bestPrec = p;
				bestIdx = (ehs::SInt_64)i;
			}
			if (v != "++" && v != "--")
				operand = false;
			continue;
		}
		operand = true;
	}
	return bestIdx > 0 && (ehs::UInt_64)bestIdx + 1 < expr.Size() ? bestIdx : -1;
}

static bool SplitBinaryExpr(const ehs::Array<Token> &expr, ehs::Array<Token> &lhs, ehs::Array<Token> &rhs, ehs::Str_8 &op)
{
	const ehs::SInt_64 at = FindBinaryOperator(expr);
	if (at < 0)
		return false;
	lhs = ehs::Array<Token>(&expr[0], (ehs::UInt_64)at);
	rhs = ehs::Array<Token>(&expr[(ehs::UInt_64)at + 1], expr.Size() - (ehs::UInt_64)at - 1);
	op = expr[(ehs::UInt_64)at].GetValue();
	return true;
}

/* True when the expression is a single operand with prefix operators, so a leading cast or sign covers all of it. */
static bool IsUnaryExpr(const ehs::Array<Token> &expr)
{
	ehs::Array<Token> cond, thenE, elseE;
	return FindBinaryOperator(expr) < 0 && !SplitTernaryExpr(expr, cond, thenE, elseE);
}

static ExprVal IntVal(ehs::UInt_8 size, bool uns)
{
	ExprVal v;
	v.floatW = 0;
	v.intSize = size ? size : 8;
	v.uns = uns;
	return v;
}

/* Result of an integer operation. A value of the unsigned type fits the signed 64-bit result unless it is UInt_64. */
static ExprVal CombineInt(const ExprVal &l, const ExprVal &r)
{
	ExprVal v = IntVal(8, false);
	if (l.literal && r.literal)
	{
		v.literal = true;
		return v;
	}
	if (l.literal || r.literal)
	{
		v.uns = l.literal ? r.uns : l.uns;
		return v;
	}
	if (l.uns == r.uns)
	{
		v.uns = l.uns;
		v.intSize = l.intSize > r.intSize ? l.intSize : r.intSize;
		if (v.intSize < 4)
			v.intSize = 4;
		return v;
	}
	v.uns = (l.uns ? l.intSize : r.intSize) == 8;
	return v;
}

/* Values of one enum combine to a value of that enum. */
static ExprVal KeepEnum(ExprVal v, const ExprVal &l, const ExprVal &r)
{
	v.enumType = l.enumType == r.enumType ? l.enumType : nullptr;
	return v;
}

static ExprVal WithEnum(ExprVal v, const Language *lang, const ehs::Str_8 &typeName)
{
	v.enumType = EnumOf(lang, typeName);
	return v;
}

/* Value of a declared type. A pointer is an address. */
static ExprVal TypeVal(const Language *lang, const ehs::Str_8 &typeName, bool pointer)
{
	ExprVal v = IntVal(8, true);
	if (pointer || !lang || !lang->GetPrimitive(typeName))
		return v;
	if (TypeIsFloat(typeName))
	{
		v.floatW = v.intSize = TypeFloatWidth(typeName);
		v.uns = false;
		return v;
	}
	return WithEnum(IntVal(PrimitiveSize(lang, typeName), TypeIsUnsigned(lang, typeName)), lang, typeName);
}

static ExprVal GlobalVal(const Language *lang, Symbol *global)
{
	const ehs::Str_8 type = global->GetValueType();
	if (GlobalIsPointer(global))
		return IntVal(8, true);
	/* A constant carries no storage. Its value fills a register, with the sign of its type. */
	if (global->GetAddress() == 18446744073709551615ull && !TypeIsFloat(type))
		return WithEnum(IntVal(8, TypeIsUnsigned(lang, type)), lang, ConstTypeName(global));
	const bool wider = lang && lang->GetPrimitive(type) && global->GetSize() != PrimitiveSize(lang, type);
	return TypeVal(lang, type, wider);
}

static ExprVal CallVal(const Language *lang, Symbol *fn, const ehs::Str_8 &callName)
{
	FnRetInfo *info = FindFnRet(fn->GetName());
	if (!info)
		info = FindFnRetMatch(callName);
	return TypeVal(lang, fn->GetValueType(), info && info->rets.Size() && info->rets[0].pointer);
}

static ExprVal FloatVal(ehs::UInt_8 w)
{
	ExprVal v;
	v.floatW = w;
	v.intSize = w;
	v.uns = false;
	return v;
}

bool ParseCStyleCast(const Language *lang, const ehs::Array<Token> &expr, ehs::SInt_64 close,
	ehs::Str_8 &castType, bool &ptrCast, bool &valueCast)
{
	ptrCast = false;
	valueCast = false;
	castType = {};
	if (close <= 1)
		return false;
	ehs::UInt_64 idx = 1;
	while (idx < (ehs::UInt_64)close && expr[idx].GetType() == TokenT::KEYWORD &&
		expr[idx].GetValue() == "Const")
		++idx;
	if (idx >= (ehs::UInt_64)close)
		return false;
	if (expr[idx].GetType() != TokenT::TYPE && expr[idx].GetType() != TokenT::IDENTIFIER)
		return false;
	ehs::Str_8 parsedType = expr[idx].GetValue();
	++idx;
	bool parsedPtr = false;
	if (idx < (ehs::UInt_64)close && expr[idx].GetValue() == "*")
	{
		parsedPtr = true;
		++idx;
	}
	if (idx != (ehs::UInt_64)close)
		return false;
	const bool parsedValue = !parsedPtr && lang && lang->GetPrimitive(parsedType);
	if (!parsedPtr && !parsedValue)
		return false;
	castType = parsedType;
	ptrCast = parsedPtr;
	valueCast = parsedValue;
	return true;
}

ExprVal InferExprVal(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (!expr.Size())
		return IntVal(8, true);

	{
		ehs::Array<Token> cond, thenE, elseE;
		if (SplitTernaryExpr(expr, cond, thenE, elseE))
		{
			const ExprVal L = InferExprVal(compiler, lang, locals, thenE);
			const ExprVal R = InferExprVal(compiler, lang, locals, elseE);
			if (L.floatW || R.floatW)
				return FloatVal(L.floatW > R.floatW ? L.floatW : R.floatW);
			ExprVal v = CombineInt(L, R);
			/* Each branch widens its own value. */
			if (!v.uns)
				v.intSize = 8;
			return KeepEnum(v, L, R);
		}
	}

	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	if (SplitBinaryExpr(expr, lhs, rhs, op))
	{
		if (op == "||" || op == "&&" || op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=")
			return IntVal(1, true);
		const ExprVal L = InferExprVal(compiler, lang, locals, lhs);
		const ExprVal R = InferExprVal(compiler, lang, locals, rhs);
		if ((op == "+" || op == "-" || op == "*" || op == "/" || op == "%") && (L.floatW || R.floatW))
			return FloatVal(L.floatW == 8 || R.floatW == 8 ? 8 : 4);
		ExprVal v = CombineInt(L, R);
		if (op == "<<" || op == ">>")
			v.uns = L.uns;
		else if (op == "-")
			v.literal = false;
		else if (op == "|" || op == "&" || op == "^")
			return KeepEnum(v, L, R);
		return v;
	}

	{
		ehs::Array<Token> target;
		bool inc = false, post = false;
		PathType step;
		if (StepTarget(lang, expr, target, inc, post) && StepTypeOf(compiler, lang, locals, target, step))
			return TypeVal(lang, step.typeName, step.kind != PathKind::VALUE);
	}

	if (expr.Size() >= 3 && expr[0].GetValue() == "(")
	{
		ehs::SInt_32 depth = 0;
		ehs::SInt_64 close = -1;
		for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
		{
			if (expr[i].GetValue() == "(")
				++depth;
			else if (expr[i].GetValue() == ")")
			{
				--depth;
				if (depth == 0)
				{
					close = (ehs::SInt_64)i;
					break;
				}
			}
		}
		if (close > 0)
		{
			ehs::Str_8 castType;
			bool ptrCast = false;
			bool valueCast = false;
			if ((ehs::UInt_64)close + 1 < expr.Size() &&
				ParseCStyleCast(lang, expr, close, castType, ptrCast, valueCast))
			{
				if (ptrCast)
					return IntVal(8, true);
				if (TypeIsFloat(castType))
					return FloatVal(TypeFloatWidth(castType));
				return TypeVal(lang, castType, false);
			}
			if ((ehs::UInt_64)close + 1 == expr.Size() && close > 1)
			{
				ehs::Array<Token> innerExpr(&expr[1], (ehs::UInt_64)close - 1);
				return InferExprVal(compiler, lang, locals, innerExpr);
			}
		}
	}

	if (expr.Size() >= 2 && (expr[0].GetValue() == "-" || expr[0].GetValue() == "+") &&
		expr[0].GetType() != TokenT::NUMBER)
	{
		ehs::Array<Token> rest(&expr[1], expr.Size() - 1);
		ExprVal v = InferExprVal(compiler, lang, locals, rest);
		if (v.floatW || expr[0].GetValue() == "+")
			return v;
		return IntVal(8, v.uns && v.intSize == 8 && rest[0].GetType() != TokenT::NUMBER);
	}

	if (expr.Size() == 2 && expr[0].GetValue() == "*" && expr[1].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, expr[1].GetValue());
		if (local)
			return TypeVal(lang, IndexedTypeName(local->typeName), false);
		Symbol *global = FindGlobalVariable(compiler, expr[1].GetValue());
		return global ? TypeVal(lang, IndexedTypeName(global->GetValueType()), false) : IntVal(8, true);
	}

	if (expr.Size() == 2 && expr[0].GetValue() == "&")
		return IntVal(8, true);

	{
		PathType path;
		if (PathTypeOf(compiler, lang, locals, expr, path))
		{
			return TypeVal(lang, path.typeName, path.kind != PathKind::VALUE);
		}

		/* o.Method(...) */
		ehs::UInt_64 open = 0;
		if (expr.Size() >= 5 && expr[expr.Size() - 1].GetValue() == ")" && OpenOfLastBracket(expr, open) &&
			open >= 3 && expr[open - 1].GetType() == TokenT::IDENTIFIER &&
			(expr[open - 2].GetValue() == "." || expr[open - 2].GetValue() == "->") &&
			PathTypeOf(compiler, lang, locals, ehs::Array<Token>(&expr[0], open - 2), path) &&
			path.kind != PathKind::ARRAY && FindClassByName(compiler, path.typeName))
		{
			Symbol *method = CalledOverload(compiler, lang, locals, expr, open,
				FindClassMethod(compiler, path.typeName, expr[open - 1].GetValue()), expr[open - 1].GetValue(),
				path.typeName);
			if (method)
			{
				FnRetInfo *info = FindFnRet(method->GetName());
				if (!info)
					info = FindFnRetMatch(method->GetName());
				return TypeVal(lang, method->GetValueType(), info && info->rets.Size() &&
					(info->rets[0].pointer || info->rets[0].reference));
			}
		}
	}

	if (expr.Size() == 1)
	{
		if (expr[0].GetType() == TokenT::NUMBER)
		{
			if (TokenHasDot(expr[0]))
				return FloatVal(8);
			bool ok = false;
			ExprVal v = IntVal(8, ParseLiteral(expr[0], ok) > 9223372036854775807ull);
			v.literal = !v.uns;
			return v;
		}
		if (expr[0].GetType() == TokenT::BOOLEAN)
			return IntVal(1, true);
		if (expr[0].GetType() == TokenT::CHARACTER)
			return IntVal(1, true);
		if (expr[0].GetType() == TokenT::STRING)
			return IntVal(8, true);
		if (expr[0].GetType() == TokenT::IDENTIFIER)
		{
			LocalVar *local = FindLocal(locals, expr[0].GetValue());
			if (local)
			{
				if (local->isRef && TypeIsFloat(local->typeName))
					return FloatVal(TypeFloatWidth(local->typeName));
				if (local->isRef)
					return WithEnum(IntVal(PrimitiveSize(lang, local->typeName), TypeIsUnsigned(lang, local->typeName)),
						lang, local->typeName);
				if (local->isPtr || TypeNameIsArray(local->typeName) || local->typeName == "*")
					return IntVal(8, true);
				if (TypeIsFloat(local->typeName) && local->size == TypeFloatWidth(local->typeName))
					return FloatVal(TypeFloatWidth(local->typeName));
				return WithEnum(IntVal((ehs::UInt_8)local->size, TypeIsUnsigned(lang, local->typeName)), lang,
					local->typeName);
			}
			Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
			if (global)
			{
				return GlobalVal(lang, global);
			}
		}
		return IntVal(8, true);
	}

	/* Qualified global / enum: Ns::Name, ehs::Ns::Name, Enum::Member */
	{
		ehs::Str_8 q;
		ehs::UInt_64 after = 0;
		if (ParseColonQualifiedName(expr, 0, q, after, true) && after == expr.Size())
		{
			Symbol *global = FindQualifiedGlobal(compiler, q);
			if (global)
				return GlobalVal(lang, global);
		}
		if (expr.Size() == 3 && TokenIsName(expr[0]) && expr[1].GetValue() == "." && TokenIsName(expr[2]) &&
			FindClassByName(compiler, expr[0].GetValue()))
		{
			Symbol *stat = FindStaticMember(compiler, expr[0].GetValue(), expr[2].GetValue());
			if (stat)
				return GlobalVal(lang, stat);
		}
	}

	{
		ehs::Str_8 fieldType;
		if (ClassIndexFieldName(compiler, locals, expr, fieldType))
		{
			if (TypeIsFloat(fieldType))
				return FloatVal(TypeFloatWidth(fieldType));
			ehs::UInt_8 sz = lang && lang->GetPrimitive(fieldType) ? PrimitiveSize(lang, fieldType) : 8;
			return WithEnum(IntVal(sz ? sz : 8, TypeIsUnsigned(lang, fieldType)), lang, fieldType);
		}
	}

	if (expr.Size() >= 4 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "[" &&
		IndexEndsExpr(expr, 1))
	{
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		if (local)
			return TypeVal(lang, IndexedTypeName(local->typeName), false);
		Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
		return global ? TypeVal(lang, IndexedTypeName(global->GetValueType()), false) : IntVal(8, true);
	}

	{
		ehs::Str_8 callName;
		ehs::UInt_64 nameEnd = 0;
		if (ParseCallName(compiler, expr, 0, callName, nameEnd) && nameEnd < expr.Size())
		{
			ehs::UInt_64 close = 0;
			if (MatchCallParens(expr, nameEnd, close) && close + 1 == expr.Size())
			{
				Symbol *fn = CalledOverload(compiler, lang, locals, expr, nameEnd,
					FindFunctionByCallName(compiler, callName), callName, {});
				if (fn)
					return CallVal(lang, fn, callName);
				LocalVar *fnPtr = FindLocal(locals, callName);
				Symbol *sig = fnPtr && fnPtr->isFnPtr ? FindCallableByName(compiler, fnPtr->fnPtrSym) : nullptr;
				if (sig)
					return CallVal(lang, sig, sig->GetName());
			}
		}
	}

	if (expr.Size() >= 2 && expr[0].GetValue() == "!")
		return IntVal(1, true);
	if (expr.Size() >= 2 && expr[0].GetValue() == "~")
	{
		const ExprVal v = InferExprVal(compiler, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1));
		return KeepEnum(IntVal(8, v.uns || v.literal), v, v);
	}
	if (expr.Size() && expr[0].GetType() == TokenT::KEYWORD && expr[0].GetValue() == "SizeOf")
		return IntVal(8, true);
	return IntVal(8, true);
}

void ConvertRaxFromExpr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const ehs::Str_8 &toType)
{
	if (!toType.Size() || toType == "Void")
		return;
	ExprVal from = InferExprVal(compiler, lang, locals, expr);
	EmitConvertRaxToType(text, lang, from, toType);
}

bool CompileExprToType(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const ehs::Str_8 &toType)
{
	if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
		return false;
	ConvertRaxFromExpr(compiler, text, lang, locals, expr, toType);
	return true;
}

void ConvertRaxFromValueType(Section *text, const Language *lang, const ehs::Str_8 &fromType, const ehs::Str_8 &toType)
{
	ExprVal from;
	from.floatW = TypeFloatWidth(fromType);
	from.intSize = (lang && lang->GetPrimitive(fromType)) ? PrimitiveSize(lang, fromType) : 8;
	from.uns = TypeIsUnsigned(lang, fromType);
	if (from.floatW)
		from.intSize = from.floatW;
	EmitConvertRaxToType(text, lang, from, toType);
}

void EmitFloatBinOp(Section *text, ehs::UInt_8 width, const ehs::Str_8 &op)
{
	if (EmitIsAArch64())
	{
		A64_EmitBitsToFp(text, width, 0);
		A64_EmitBitsToFp(text, width, 1);
		if (op == "%")
		{
			/* remainder = a - trunc(a/b)*b ; keep a in s2/d2 and b in s3/d3 via extra moves */
			if (width == 4)
			{
				A64_EmitInsn(text, 0x1E204002); /* fmov s2, s0 */
				A64_EmitInsn(text, 0x1E204023); /* fmov s3, s1 */
				A64_EmitInsn(text, 0x1E211800); /* fdiv s0, s0, s1 */
				A64_EmitInsn(text, 0x1E380000); /* fcvtzs w0, s0 */
				A64_EmitInsn(text, 0x1E220000); /* scvtf s0, w0 */
				A64_EmitInsn(text, 0x1E230800); /* fmul s0, s0, s3 */
				A64_EmitInsn(text, 0x1E203841); /* fsub s1, s2, s0 */
				A64_EmitInsn(text, 0x1E204020); /* fmov s0, s1 */
			}
			else
			{
				A64_EmitInsn(text, 0x1E604002); /* fmov d2, d0 */
				A64_EmitInsn(text, 0x1E604023); /* fmov d3, d1 */
				A64_EmitInsn(text, 0x1E611800);
				A64_EmitInsn(text, 0x9E780000); /* fcvtzs x0, d0 */
				A64_EmitInsn(text, 0x9E620000); /* scvtf d0, x0 */
				A64_EmitInsn(text, 0x1E630800);
				A64_EmitInsn(text, 0x1E603841);
				A64_EmitInsn(text, 0x1E604020);
			}
			A64_EmitFpToBits(text, width, 0);
			return;
		}
		const char *cop = "+";
		if (op == "-") cop = "-";
		else if (op == "*") cop = "*";
		else if (op == "/") cop = "/";
		A64_EmitFloatArith(text, width, cop);
		return;
	}

	X64_BitsToXmm0(text, width);
	X64_BitsToXmm1FromRdx(text, width);
	if (op == "%")
	{
		if (width == 4)
		{
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xD0); /* movss xmm2, xmm0 */
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xD9); /* movss xmm3, xmm1 */
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x5E); EmitU8(text, 0xC1);
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC0);
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x59); EmitU8(text, 0xC3);
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x5C); EmitU8(text, 0xD0);
			EmitU8(text, 0xF3); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xC2);
		}
		else
		{
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xD0);
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xD9);
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x5E); EmitU8(text, 0xC1);
			EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2C); EmitU8(text, 0xC0);
			EmitU8(text, 0xF2); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x2A); EmitU8(text, 0xC0);
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x59); EmitU8(text, 0xC3);
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x5C); EmitU8(text, 0xD0);
			EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x10); EmitU8(text, 0xC2);
		}
		X64_Xmm0ToBits(text, width);
		return;
	}
	ehs::UInt_8 opc = 0x58;
	if (op == "-") opc = 0x5C;
	else if (op == "*") opc = 0x59;
	else if (op == "/") opc = 0x5E;
	EmitU8(text, width == 4 ? 0xF3 : 0xF2);
	EmitU8(text, 0x0F); EmitU8(text, opc); EmitU8(text, 0xC1);
	X64_Xmm0ToBits(text, width);
}

void EmitFloatCmp(Section *text, ehs::UInt_8 width, const ehs::Str_8 &op)
{
	if (EmitIsAArch64())
	{
		A64_EmitBitsToFp(text, width, 0);
		A64_EmitBitsToFp(text, width, 1);
		A64_EmitFloatCmp(text, width);
		ehs::UInt_8 cond = 0x0;
		if (op == "!=") cond = 0x1;
		else if (op == "<") cond = 0xB; /* LT ordered */
		else if (op == ">") cond = 0xC; /* GT */
		else if (op == "<=") cond = 0xD; /* LE */
		else if (op == ">=") cond = 0xA; /* GE */
		A64_EmitCsetW0(text, cond);
		return;
	}

	X64_BitsToXmm0(text, width);
	X64_BitsToXmm1FromRdx(text, width);
	if (width == 4)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0x2E); EmitU8(text, 0xC1); /* ucomiss */
	}
	else
	{
		EmitU8(text, 0x66); EmitU8(text, 0x0F); EmitU8(text, 0x2E); EmitU8(text, 0xC1);
	}
	if (op == "==")
	{
		EmitU8(text, 0x0F); EmitU8(text, 0x94); EmitU8(text, 0xC0); /* sete al */
		EmitU8(text, 0x0F); EmitU8(text, 0x9B); EmitU8(text, 0xC1); /* setnp cl */
		EmitU8(text, 0x20); EmitU8(text, 0xC8); /* and al, cl */
	}
	else if (op == "!=")
	{
		EmitU8(text, 0x0F); EmitU8(text, 0x95); EmitU8(text, 0xC0);
		EmitU8(text, 0x0F); EmitU8(text, 0x9A); EmitU8(text, 0xC1); /* setp cl */
		EmitU8(text, 0x08); EmitU8(text, 0xC8); /* or al, cl */
	}
	else if (op == "<")
	{
		EmitSetccEax(text, 0x92);
		return;
	}
	else if (op == ">")
	{
		EmitSetccEax(text, 0x97);
		return;
	}
	else if (op == "<=")
	{
		EmitSetccEax(text, 0x96);
		return;
	}
	else
	{
		EmitSetccEax(text, 0x93);
		return;
	}
	EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0xC0); /* movzx eax, al */
}

void EmitNegateRax(Section *text, ehs::UInt_8 floatW)
{
	if (floatW == 4)
	{
		if (EmitIsAArch64())
		{
			A64_EmitMovXImm64(text, 1, 0x80000000ull);
			A64_EmitInsn(text, 0xCA010000); /* eor x0, x0, x1 */
		}
		else
		{
			EmitU8(text, 0x35); EmitU32(text, 0x80000000u); /* xor eax, imm32 */
		}
		return;
	}
	if (floatW == 8)
	{
		if (EmitIsAArch64())
		{
			A64_EmitMovXImm64(text, 1, 0x8000000000000000ull);
			A64_EmitInsn(text, 0xCA010000);
		}
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0xBA); EmitU64(text, 0x8000000000000000ull);
			EmitU8(text, 0x48); EmitU8(text, 0x31); EmitU8(text, 0xD0);
		}
		return;
	}
	if (EmitIsAArch64())
		A64_EmitNegX0(text, true);
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0xF7); EmitU8(text, 0xD8); /* neg rax */
	}
}

ehs::UInt_32 ExprAddrStride(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (!expr.Size())
		return 0;
	PathType path;
	if (expr.Size() > 1 && expr[0].GetValue() == "&" && IsUnaryExpr(expr))
	{
		const ehs::Array<Token> target(&expr[1], expr.Size() - 1);
		if (PathTypeOf(compiler, lang, locals, target, path) && path.kind != PathKind::VALUE)
			return path.kind == PathKind::POINTER ? 8 : PathElemBytes(compiler, lang, path);
		if (path.typeName.Size())
			return PathElemBytes(compiler, lang, path);
		return 0;
	}
	if (!(expr.Size() == 1 && expr[0].GetValue() == "this") && PathTypeOf(compiler, lang, locals, expr, path))
		return path.kind == PathKind::VALUE ? 0 : PathElemBytes(compiler, lang, path);
	{
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(lang, expr, target, inc, post))
			return StepTypeOf(compiler, lang, locals, target, path) && path.kind == PathKind::POINTER ?
				PathElemBytes(compiler, lang, path) : 0;
	}
	if (expr.Size() == 1 && expr[0].GetType() == TokenT::IDENTIFIER && expr[0].GetValue() != "this")
	{
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		if (local && local->isPtr && !local->isRef && !local->isClassVal && !local->isGlobalObj)
		{
			if (FindClassByName(compiler, local->typeName))
				return TypeAllocSize(compiler, lang, local->typeName);
			ehs::UInt_32 elem = PointeeSize(compiler, lang, local);
			return elem ? elem : 1;
		}
		return 0;
	}

	ehs::Array<Token> lhs;
	ehs::Array<Token> rhs;
	ehs::Str_8 op;
	if ((expr.Size() >= 3) && SplitBinaryExpr(expr, lhs, rhs, op) && (op == "+" || op == "-"))
	{
		ehs::UInt_32 left = ExprAddrStride(compiler, lang, locals, lhs);
		ehs::UInt_32 right = ExprAddrStride(compiler, lang, locals, rhs);
		if (op == "+" && left && !right)
			return left;
		if (op == "+" && right && !left)
			return right;
		if (op == "-" && left && !right)
			return left;
	}
	return 0;
}

static bool RejectRemovedArrayLength(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (expr.Size() < 3 || expr[expr.Size() - 1].GetValue() != "Length")
		return false;
	const ehs::Str_8 &sep = expr[expr.Size() - 2].GetValue();
	if (sep != "." && sep != "->")
		return false;

	ehs::Array<Token> prefix(&expr[0], expr.Size() - 2);
	if (prefix.Size() == 1 && prefix[0].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, prefix[0].GetValue());
		if (local && TypeNameIsArray(local->typeName))
		{
			LangErr("Length is not supported. SizeOf(name) is the byte size of a stack array.");
			return true;
		}
		Symbol *global = FindGlobalVariable(compiler, prefix[0].GetValue());
		if (global && TypeNameIsArray(global->GetValueType()))
		{
			LangErr("Length is not supported. SizeOf(name) is the byte size of a stack array.");
			return true;
		}
	}

	PathType path;
	if (PathTypeOf(compiler, lang, locals, prefix, path))
	{
		if (path.kind == PathKind::ARRAY)
		{
			LangErr("Length is not supported. SizeOf(name) is the byte size of a stack array.");
			return true;
		}
		if (path.kind == PathKind::POINTER &&
			!(FindClassByName(compiler, path.typeName) && FindMember(compiler, path.typeName, ehs::Str_8("Length"))))
		{
			LangErr("Length is not supported.");
			return true;
		}
	}
	else if (prefix.Size() == 1 && prefix[0].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, prefix[0].GetValue());
		if (local && (local->isArrayPtr || (local->isPtr && !local->isRef &&
			!(FindClassByName(compiler, local->typeName) &&
				FindMember(compiler, local->typeName, ehs::Str_8("Length"))))))
		{
			LangErr("Length is not supported.");
			return true;
		}
		Symbol *global = FindGlobalVariable(compiler, prefix[0].GetValue());
		if (GlobalIsPointer(global) &&
			!(FindClassByName(compiler, global->GetValueType()) &&
				FindMember(compiler, global->GetValueType(), ehs::Str_8("Length"))))
		{
			LangErr("Length is not supported.");
			return true;
		}
	}
	return false;
}

static bool TypeCheckName(const ehs::Array<Token> &expr, ehs::Str_8 &name)
{
	if (expr.Size() != 1)
		return false;
	if (expr[0].GetType() != TokenT::IDENTIFIER && expr[0].GetType() != TokenT::TYPE)
		return false;
	name = expr[0].GetValue();
	return name.Size() != 0;
}

static bool NameIsRuntimeValue(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	return FindLocal(locals, name) || FindGlobalVariable(compiler, name);
}

static Symbol *FindRuntimeClass(Compiler *compiler, const ehs::Str_8 &name)
{
	Symbol *cls = FindClassByName(compiler, name);
	if (!cls || cls->GetType() != SymbolType::CLASS)
		return nullptr;
	return cls;
}

static bool NamedLocalIsClassPointer(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	LocalVar *local = FindLocal(locals, name);
	if (!local || !local->isPtr || local->isRef)
		return false;
	return FindRuntimeClass(compiler, local->typeName) != nullptr;
}

static bool TryCompileTypeCheck(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, bool &recognized)
{
	recognized = false;
	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	if (!SplitBinaryExpr(expr, lhs, rhs, op) || (op != "==" && op != "!="))
		return false;
	ehs::Str_8 leftName, rightName;
	if (!TypeCheckName(lhs, leftName) || !TypeCheckName(rhs, rightName))
		return false;

	const bool leftType = FindRuntimeClass(compiler, leftName) &&
		!NameIsRuntimeValue(compiler, locals, leftName);
	const bool rightType = FindRuntimeClass(compiler, rightName) &&
		!NameIsRuntimeValue(compiler, locals, rightName);
	if (leftType == rightType)
		return false;

	const ehs::Str_8 &ptrName = leftType ? rightName : leftName;
	const ehs::Str_8 &typeName = leftType ? leftName : rightName;
	recognized = true;
	if (!NamedLocalIsClassPointer(compiler, locals, ptrName))
	{
		LangErr("Type check needs a class or interface pointer: " + ptrName);
		return false;
	}
	if (!EmitIsAToEax(compiler, text, locals, ptrName, typeName))
		return false;
	if (op == "!=")
	{
		EmitRaxTruthyTest(text, IntVal(1, true));
		EmitSetccEax(text, 0x94);
	}
	return true;
}

static bool PeelOuterParens(const ehs::Array<Token> &expr, ehs::Array<Token> &inner)
{
	if (expr.Size() < 3 || expr[0].GetValue() != "(" || expr[expr.Size() - 1].GetValue() != ")")
		return false;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		if (expr[i].GetValue() == "(")
			++depth;
		else if (expr[i].GetValue() == ")")
		{
			--depth;
			if (depth == 0)
				return i + 1 == expr.Size() && i > 1 &&
					(inner = ehs::Array<Token>(&expr[1], i - 1), true);
		}
	}
	return false;
}

/* Class and struct names collected before symbols exist, so a class #If can compare them. */
static ehs::Vector<ehs::Str_8> g_hashIfTypes;
static const ehs::Vector<ehs::Array<Token>> *g_hashIfLines = nullptr;
static ehs::UInt_64 g_hashIfLine = 0;
static bool g_hashIfLineSet = false;
static ehs::Vector<ehs::Str_8> g_hashSizeBusy;

static bool FindDeclaredHashType(const ehs::Str_8 &name, ehs::Str_8 &canon)
{
	for (ehs::UInt_64 i = 0; i < g_hashIfTypes.Size(); ++i)
	{
		if (g_hashIfTypes[i] == name || SymbolNameMatches(g_hashIfTypes[i], name))
		{
			canon = g_hashIfTypes[i];
			return true;
		}
	}
	return false;
}

/* Type spelling: Name, Ns::Name, and trailing *. A runtime local or global is a value, not a type. */
static bool ParseTypeSpelling(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &spelling)
{
	ehs::Array<Token> peeled;
	if (PeelOuterParens(expr, peeled))
		return ParseTypeSpelling(compiler, lang, locals, peeled, spelling);
	if (!expr.Size() || !TokenIsName(expr[0]))
		return false;
	ehs::UInt_64 at = 0;
	ehs::Str_8 name = expr[at].GetValue();
	++at;
	while (at < expr.Size())
	{
		ehs::UInt_64 colon = at;
		if (!ReadColonColon(expr, colon))
			break;
		if (colon >= expr.Size() || !TokenIsName(expr[colon]))
			return false;
		name = name + "::" + expr[colon].GetValue();
		at = colon + 1;
	}
	ehs::UInt_64 stars = 0;
	while (at < expr.Size() && expr[at].GetValue() == "*")
	{
		++stars;
		++at;
	}
	if (at != expr.Size())
		return false;
	if (!stars && NameIsRuntimeValue(compiler, locals, name))
		return false;

	ehs::Str_8 canon;
	if (lang && lang->GetPrimitive(name))
		canon = name;
	else
	{
		Symbol *type = compiler ? FindClassByName(compiler, name) : nullptr;
		if (type)
			canon = type->GetName();
		else if (!FindDeclaredHashType(name, canon))
			return false;
	}
	for (ehs::UInt_64 i = 0; i < stars; ++i)
		canon = canon + "*";
	spelling = canon;
	return true;
}

/* Pointer stars hide == from the usual binary split, so type equality finds == and != itself. */
static bool SplitTypeCompare(const ehs::Array<Token> &expr, ehs::Array<Token> &lhs, ehs::Array<Token> &rhs,
	ehs::Str_8 &op)
{
	ehs::SInt_64 depth = 0;
	ehs::SInt_64 at = -1;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if (v == ")" || v == "]")
			--depth;
		else if (depth == 0 && (v == "==" || v == "!="))
		{
			if (at >= 0)
				return false;
			at = (ehs::SInt_64)i;
		}
	}
	if (at <= 0 || (ehs::UInt_64)at + 1 >= expr.Size())
		return false;
	lhs = ehs::Array<Token>(&expr[0], (ehs::UInt_64)at);
	rhs = ehs::Array<Token>(&expr[(ehs::UInt_64)at + 1], expr.Size() - (ehs::UInt_64)at - 1);
	op = expr[(ehs::UInt_64)at].GetValue();
	return true;
}

static bool MatchTypeEquality(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, bool &equal)
{
	ehs::Array<Token> peeled;
	if (PeelOuterParens(expr, peeled))
		return MatchTypeEquality(compiler, lang, locals, peeled, equal);
	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	if (!SplitTypeCompare(expr, lhs, rhs, op))
		return false;
	ehs::Str_8 left, right;
	if (!ParseTypeSpelling(compiler, lang, locals, lhs, left) ||
		!ParseTypeSpelling(compiler, lang, locals, rhs, right))
		return false;
	equal = left == right;
	if (op == "!=")
		equal = !equal;
	return true;
}

static bool TryCompileTypeEquality(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr)
{
	bool equal = false;
	if (!MatchTypeEquality(compiler, lang, locals, expr, equal))
		return false;
	EmitMovEaxImm32(text, equal ? 1 : 0);
	return true;
}

static bool EvalCompileTime(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> *locals,
	const ehs::Array<Token> &expr, ehs::SInt_64 &out);

static bool EvalCompileTimeValue(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> *locals,
	const ehs::Array<Token> &expr, ehs::SInt_64 &out)
{
	ehs::Array<Token> peeled;
	if (PeelOuterParens(expr, peeled))
		return EvalCompileTimeValue(compiler, lang, locals, peeled, out);
	if (!expr.Size())
		return false;
	if (expr[0].GetValue() == "!" && expr.Size() >= 2)
	{
		ehs::SInt_64 inner = 0;
		if (!EvalCompileTime(compiler, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1), inner))
			return false;
		out = inner ? 0 : 1;
		return true;
	}
	if (expr[0].GetValue() == "+" && expr.Size() >= 2)
		return EvalCompileTime(compiler, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1), out);
	if (expr[0].GetValue() == "-" && expr.Size() >= 2)
	{
		if (!EvalCompileTime(compiler, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1), out))
			return false;
		out = -out;
		return true;
	}
	if (expr.Size() == 1 && expr[0].GetType() == TokenT::BOOLEAN)
	{
		out = expr[0].GetValue() == "True" ? 1 : 0;
		return true;
	}
	if (expr.Size() == 1 && (expr[0].GetValue() == "Null" || expr[0].GetValue() == "False"))
	{
		out = 0;
		return true;
	}
	ehs::Vector<LocalVar> empty;
	ehs::Vector<LocalVar> &useLocals = locals ? *locals : empty;
	ehs::UInt_32 size = 0;
	if (TrySizeOfValue(compiler, lang, useLocals, expr, size))
	{
		out = (ehs::SInt_64)size;
		return true;
	}
	bool equal = false;
	if (MatchTypeEquality(compiler, lang, useLocals, expr, equal))
	{
		out = equal ? 1 : 0;
		return true;
	}
	return EvalConstTokens(compiler, locals, expr, 0, expr.Size(), out);
}

static bool EvalCompileTime(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> *locals,
	const ehs::Array<Token> &expr, ehs::SInt_64 &out)
{
	ehs::Array<Token> peeled;
	if (PeelOuterParens(expr, peeled))
		return EvalCompileTime(compiler, lang, locals, peeled, out);
	bool equal = false;
	ehs::Vector<LocalVar> empty;
	ehs::Vector<LocalVar> &useLocals = locals ? *locals : empty;
	if (MatchTypeEquality(compiler, lang, useLocals, expr, equal))
	{
		out = equal ? 1 : 0;
		return true;
	}
	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	if (SplitBinaryExpr(expr, lhs, rhs, op))
	{
		ehs::SInt_64 left = 0, right = 0;
		if (op == "||")
		{
			if (!EvalCompileTime(compiler, lang, locals, lhs, left) ||
				!EvalCompileTime(compiler, lang, locals, rhs, right))
				return false;
			out = (left || right) ? 1 : 0;
			return true;
		}
		if (op == "&&")
		{
			if (!EvalCompileTime(compiler, lang, locals, lhs, left) ||
				!EvalCompileTime(compiler, lang, locals, rhs, right))
				return false;
			out = (left && right) ? 1 : 0;
			return true;
		}
		bool equal = false;
		ehs::Vector<LocalVar> empty;
		ehs::Vector<LocalVar> &useLocals = locals ? *locals : empty;
		if ((op == "==" || op == "!=") && MatchTypeEquality(compiler, lang, useLocals, expr, equal))
		{
			out = equal ? 1 : 0;
			return true;
		}
		if (!EvalCompileTime(compiler, lang, locals, lhs, left) ||
			!EvalCompileTime(compiler, lang, locals, rhs, right))
			return false;
		if (op == "==")
			out = left == right ? 1 : 0;
		else if (op == "!=")
			out = left != right ? 1 : 0;
		else if (op == "<")
			out = left < right ? 1 : 0;
		else if (op == ">")
			out = left > right ? 1 : 0;
		else if (op == "<=")
			out = left <= right ? 1 : 0;
		else if (op == ">=")
			out = left >= right ? 1 : 0;
		else if (op == "+")
			out = left + right;
		else if (op == "-")
			out = left - right;
		else if (op == "*")
			out = left * right;
		else if (op == "/")
		{
			if (!right)
				return false;
			out = left / right;
		}
		else if (op == "%")
		{
			if (!right)
				return false;
			out = left % right;
		}
		else
			return false;
		return true;
	}
	return EvalCompileTimeValue(compiler, lang, locals, expr, out);
}

bool CompileExpressionToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (!expr.Size())
		return false;

	if (RejectRemovedArrayLength(compiler, lang, locals, expr))
		return false;

	if (expr[0].GetType() == TokenT::KEYWORD && expr[0].GetValue() == "New")
		return CompileNewToRax(compiler, text, lang, locals, expr);

	{
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(lang, expr, target, inc, post))
			return CompileStepToRax(compiler, text, lang, locals, target, inc, post);
	}

	if (expr[0].GetType() == TokenT::KEYWORD && expr[0].GetValue() == "SizeOf" &&
		TryCompileSizeOfToRax(compiler, text, lang, locals, expr))
		return true;

	if (TryCompileTypeEquality(compiler, text, lang, locals, expr))
		return true;

	// C-style cast: (Type)expr  /  (Type *)expr
	if (expr.Size() >= 3 && expr[0].GetValue() == "(")
	{
		ehs::SInt_32 depth = 0;
		ehs::SInt_64 close = -1;
		for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
		{
			if (expr[i].GetValue() == "(")
				++depth;
			else if (expr[i].GetValue() == ")")
			{
				--depth;
				if (depth == 0)
				{
					close = (ehs::SInt_64)i;
					break;
				}
			}
		}

		if (close > 0)
		{
			bool ptrCast = false;
			bool valueCast = false;
			ehs::Str_8 castType;
			if (!ParseCStyleCast(lang, expr, close, castType, ptrCast, valueCast) || !IsUnaryExpr(expr))
			{
				ptrCast = false;
				valueCast = false;
			}

			if ((ptrCast || valueCast) && (ehs::UInt_64)close + 1 < expr.Size())
			{
				ehs::Array<Token> operand(&expr[(ehs::UInt_64)close + 1],
					expr.Size() - (ehs::UInt_64)close - 1);
				bool converted = false;
				if (!TryConvertExprTo(compiler, text, lang, locals, operand, castType, ptrCast, true, converted))
					return false;
				if (converted)
					return true;
				if (!CompileExpressionToRax(compiler, text, lang, locals, operand))
					return false;

				if (valueCast)
				{
					ExprVal from = InferExprVal(compiler, lang, locals, operand);
					if (from.floatW || TypeIsFloat(castType))
						EmitConvertRaxToType(text, lang, from, castType);
					else
					{
						EmitConvertRaxToType(text, lang, from, castType);
						ehs::UInt_8 size = PrimitiveSize(lang, castType);
						if (EmitIsAArch64())
						{
							if (size == 1)
								A64_EmitInsn(text, 0x53001C00); /* uxtb w0, w0 */
							else if (size == 2)
								A64_EmitInsn(text, 0x53003C00); /* uxth w0, w0 */
							else if (size == 4)
								A64_EmitInsn(text, 0x2A0003E0); /* mov w0, w0 */
						}
						else if (size == 1)
						{
							EmitU8(text, 0x25); EmitU32(text, 0xFF);
						}
						else if (size == 2)
						{
							EmitU8(text, 0x25); EmitU32(text, 0xFFFF);
						}
						else if (size == 4)
						{
							EmitU8(text, 0x89); EmitU8(text, 0xC0); // mov eax, eax
						}
					}
				}
				return true;
			}

			// Parenthesized subexpression: (a + b)
			if (!ptrCast && !valueCast && (ehs::UInt_64)close + 1 == expr.Size() && close > 1)
			{
				ehs::Array<Token> innerExpr(&expr[1], (ehs::UInt_64)close - 1);
				return CompileExpressionToRax(compiler, text, lang, locals, innerExpr);
			}
		}
	}

	{
		PathType path;
		if (GeneralPath(compiler, lang, locals, expr, path))
			return EmitPathToRax(compiler, text, lang, locals, expr, path);
	}

	{
		bool recognized = false;
		if (TryCompileMethodCall(compiler, text, lang, locals, expr, &recognized))
			return true;
		if (recognized)
			return false;
	}

	{
		bool recognized = false;
		if (TryCompileMemberChainToRax(compiler, text, lang, locals, expr, &recognized))
			return true;
		if (recognized)
			return false;
	}

	{
		ehs::UInt_64 close = 0;
		if (ClassIndexAccessShape(expr, close) && close + 3 == expr.Size() &&
			(expr[close + 1].GetValue() == "." || expr[close + 1].GetValue() == "->") &&
			expr[close + 2].GetType() == TokenT::IDENTIFIER)
		{
			ehs::Array<Token> indexExpr(&expr[0], close + 1);
			ehs::Str_8 objName;
			ehs::Str_8 className;
			if (!BindClassIndexExpr(compiler, text, lang, locals, indexExpr, objName, className))
				return false;
			return EmitMemberLoadToRax(compiler, text, lang, locals, objName, expr[close + 2].GetValue(),
				g_stmtThisType);
		}
	}

	if (expr.Size() >= 6 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == "[" &&
		IndexEndsExpr(expr, 3))
	{
		ehs::Array<Token> indexExpr(&expr[4], expr.Size() - 5);
		return EmitMemberIndexLoadToRax(compiler, text, lang, locals, expr[0].GetValue(), expr[2].GetValue(),
			indexExpr, g_stmtThisType);
	}

	if (expr.Size() == 3 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *obj = FindLocal(locals, expr[0].GetValue());
		if (obj || expr[0].GetValue() == "this")
		{
			if (EmitMemberLoadToRax(compiler, text, lang, locals, expr[0].GetValue(), expr[2].GetValue(), g_stmtThisType))
				return true;
		}
	}

	// *ptr
	if (expr.Size() == 2 && expr[0].GetValue() == "*" && expr[1].GetType() == TokenT::IDENTIFIER)
	{
		if (!lang)
			return false;
		return EmitLoadDerefToRax(compiler, text, lang, locals, expr[1].GetValue());
	}

	// &lvalue — address of a local, member, or indexed element
	if (expr.Size() >= 2 && expr[0].GetValue() == "&" && IsUnaryExpr(expr))
	{
		PathType path;
		const ehs::Array<Token> target(&expr[1], expr.Size() - 1);
		if (GeneralPath(compiler, lang, locals, target, path))
			return EmitPathSlot(compiler, text, lang, locals, target);
		if (expr.Size() == 2 && expr[1].GetType() == TokenT::IDENTIFIER)
		{
			LocalVar *local = FindLocal(locals, expr[1].GetValue());
			if (!local)
			{
				if (Symbol *global = FindGlobalVariable(compiler, expr[1].GetValue()))
				{
					if (global->GetAddress() != 18446744073709551615ull)
						return CheckSymbolAccess(compiler, global) && EmitLoadGlobalAddrToRax(compiler, text, global);
					LangErr("Cannot take the address of constant '" + expr[1].GetValue() + "'.");
					return false;
				}
				if (PathTypeOf(compiler, lang, locals, target, path))
					return EmitPathSlot(compiler, text, lang, locals, target);
				LangErr("Unknown local in &expr: " + expr[1].GetValue());
				return false;
			}
			/* The slot of these holds the address of the object they name. */
			if (local->isRef || local->isGlobalObj || local->isClassVal)
			{
				EmitLoadLocalRax64(text, local->offset);
				return true;
			}
			if (local->isStatic)
			{
				Symbol *stat = FindGlobalVariable(compiler, local->staticName);
				return EmitLoadGlobalAddrToRax(compiler, text, stat);
			}
			if (EmitIsAArch64())
				A64_EmitLeaLocal(text, 0, local->offset);
			else
			{
				EmitU8(text, 0x48);
				EmitU8(text, 0x8D);
				EmitRbpDisp(text, 0, local->offset); /* lea rax, [rbp - off] */
			}
			return true;
		}
		ehs::Array<Token> rest(&expr[1], expr.Size() - 1);
		return EmitLValueAddrToRax(compiler, text, lang, locals, rest);
	}

	/* Qualified global / enum: Ns::Name, ehs::Ns::Name, Enum::Member, or Class.Static */
	{
		ehs::Str_8 q;
		ehs::UInt_64 after = 0;
		if (ParseColonQualifiedName(expr, 0, q, after, true) && after == expr.Size())
		{
			Symbol *global = FindQualifiedGlobal(compiler, q);
			if (global)
			{
				if (!CheckSymbolAccess(compiler, global))
					return false;
				return EmitLoadGlobalToRax(compiler, text, global);
			}
			return false;
		}
		if (expr.Size() == 3 && TokenIsName(expr[0]) && expr[1].GetValue() == "." && TokenIsName(expr[2]) &&
			FindClassByName(compiler, expr[0].GetValue()))
		{
			Symbol *global = FindStaticMember(compiler, expr[0].GetValue(), expr[2].GetValue());
			if (!global)
				global = FindGlobalVariable(compiler, expr[0].GetValue() + "." + expr[2].GetValue());
			if (global)
			{
				if (!CheckSymbolAccess(compiler, global))
					return false;
				return EmitLoadGlobalToRax(compiler, text, global);
			}
			return false;
		}
	}

	// (*ptr)[index] — class pointer dereference, then convert and index
	if (expr.Size() >= 7 && expr[0].GetValue() == "(" && expr[1].GetValue() == "*" &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == ")" &&
		expr[4].GetValue() == "[" && IndexEndsExpr(expr, 4))
	{
		if (!lang)
			return false;
		ehs::Array<Token> indexExpr(&expr[5], expr.Size() - 6);
		if (EmitClassConvertedIndexToRax(compiler, text, lang, locals, expr[2].GetValue(), indexExpr))
			return true;
	}

	// ptr[index] / buf[index] — index may be a full expression
	if (expr.Size() >= 4 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "[" &&
		IndexEndsExpr(expr, 1))
	{
		if (!lang)
			return false;
		if (TryCompileIndexOverloadToRax(compiler, text, lang, locals, expr))
		{
			LocalVar *idxLocal = FindLocal(locals, expr[0].GetValue());
			Symbol *idxOp = idxLocal ? ClassOperatorFor(compiler, lang, locals, idxLocal->typeName, ehs::Str_8("[]"),
				ehs::Array<Token>(&expr[2], expr.Size() - 3)) : nullptr;
			FnRetInfo *idxRet = idxOp ? FindFnRet(idxOp->GetName()) : nullptr;
			if (!idxRet && idxOp)
				idxRet = FindFnRetMatch(idxOp->GetName());
			if (idxRet && idxRet->rets.Size() && (idxRet->rets[0].pointer || idxRet->rets[0].reference))
			{
				ehs::UInt_8 sz = PrimitiveSize(lang, idxOp->GetValueType());
				if (!sz)
					sz = 8;
				if (EmitIsAArch64())
					A64_EmitLoadDerefX0(text, sz);
				else if (sz == 1)
				{
					EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
				}
				else if (sz == 2)
				{
					EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
				}
				else if (sz == 4)
				{
					EmitU8(text, 0x8B); EmitU8(text, 0x00);
				}
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
				}
			}
			return true;
		}
		if (expr.Size() == 4)
		{
			ehs::Array<Token> oneIndex(&expr[2], 1);
			if (EmitClassConvertedIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), oneIndex))
				return true;
			if (EmitLoadIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), expr[2]))
				return true;
			return EmitMemberIndexLoadToRax(compiler, text, lang, locals, ehs::Str_8("this"), expr[0].GetValue(),
				oneIndex, g_stmtThisType);
		}
		ehs::Array<Token> indexExpr(&expr[2], expr.Size() - 3);
		if (EmitClassConvertedIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), indexExpr))
			return true;
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		Symbol *global = local ? nullptr : FindGlobalVariable(compiler, expr[0].GetValue());
		if (!local && !global)
			return EmitMemberIndexLoadToRax(compiler, text, lang, locals, ehs::Str_8("this"), expr[0].GetValue(),
				indexExpr, g_stmtThisType);
		ehs::UInt_32 elem = 1;
		if (local)
		{
			elem = PointeeSize(compiler, lang, local);
			if (TypeNameIsArray(local->typeName))
				elem = ArrayElemBytes(compiler, lang, local->typeName);
			else if (local->size >= 1 && !local->typeName.Size())
				elem = 1;
		}
		else if (!GlobalIsByteArray(global))
			return false;
		else
			elem = ArrayElemSizeFromTypeName(lang, global->GetValueType());
		if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), indexExpr))
			return false;
		if (LocalIsClassArray(compiler, local))
			return true;
		if (EmitIsAArch64())
		{
			A64_EmitLoadDerefX0(text, elem ? elem : 8);
			return true;
		}
		if (elem == 1)
		{
			EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
		}
		else if (elem == 2)
		{
			EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
		}
		else if (elem == 4)
		{
			EmitU8(text, 0x8B); EmitU8(text, 0x00);
		}
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
		}
		return true;
	}

	if (expr.Size() == 1)
	{
		if (expr[0].GetType() == TokenT::STRING)
			return EmitCStringLiteralAddrToRax(compiler, text, expr[0].GetLiteral());
		bool ok = false;
		ehs::UInt_64 lit = ParseLiteral(expr[0], ok);
		if (ok)
		{
			if (lit > 0xFFFFFFFFull)
			{
				if (EmitIsAArch64())
					A64_EmitMovX0Imm64(text, lit);
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, lit);
				}
			}
			else
				EmitMovEaxImm32(text, (ehs::UInt_32)lit);
			return true;
		}

		if (expr[0].GetType() == TokenT::IDENTIFIER)
		{
			LocalVar *local = FindLocal(locals, expr[0].GetValue());
			if (local)
			{
				if (local->isRef)
				{
					if (FindClassByName(compiler, local->typeName))
					{
						EmitLoadLocalRax64(text, local->offset);
						return true;
					}
					EmitLoadLocalRax64(text, local->offset);
					ehs::UInt_8 sz = PrimitiveSize(lang, local->typeName);
					if (!sz)
						sz = 8;
					if (EmitIsAArch64())
						A64_EmitLoadDerefX0(text, sz);
					else if (sz == 1)
					{
						EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
					}
					else if (sz == 2)
					{
						EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
					}
					else if (sz == 4)
					{
						EmitU8(text, 0x8B); EmitU8(text, 0x00);
					}
					else
					{
						EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
					}
					return true;
				}
				if (local->isStatic)
				{
					Symbol *stat = FindGlobalVariable(compiler, local->staticName);
					return EmitLoadGlobalToRax(compiler, text, stat);
				}
				if (TypeNameIsArray(local->typeName))
				{
					if (EmitIsAArch64())
						A64_EmitLeaLocal(text, 0, local->offset);
					else
					{
						EmitU8(text, 0x48); EmitU8(text, 0x8D);
						EmitRbpDisp(text, 0, local->offset);
					}
					return true;
				}
				EmitLoadLocalZx(text, local->offset, local->size);
				return true;
			}

			Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
			if (!global && g_stmtThisType.Size())
				global = FindStaticMember(compiler, g_stmtThisType, expr[0].GetValue());
			if (global)
			{
				if (!CheckSymbolAccess(compiler, global))
					return false;
				return EmitLoadGlobalToRax(compiler, text, global);
			}
			if (g_stmtThisType.Size() && FindLocal(locals, ehs::Str_8("this")) &&
				EmitMemberLoadToRax(compiler, text, lang, locals, ehs::Str_8("this"),
					expr[0].GetValue(), g_stmtThisType))
				return true;
			if (expr[0].GetValue() == "Null")
			{
				EmitMovEaxImm32(text, 0);
				return true;
			}
			return false;
		}

		return false;
	}

	/* TypeOf(pointer) */
	if (expr[0].GetType() == TokenT::KEYWORD && expr.Size() > 3 && expr[1].GetValue() == "(" &&
		expr[2].GetType() == TokenT::IDENTIFIER)
	{
		if (expr[0].GetValue() == "TypeOf" && expr.Size() == 4 && expr[3].GetValue() == ")")
			return EmitLoadPtrTypeId(text, locals, expr[2].GetValue());
	}

	bool typeCheckRecognized = false;
	if (TryCompileTypeCheck(compiler, text, locals, expr, typeCheckRecognized))
		return true;
	if (typeCheckRecognized)
		return false;

	// Call expression: Func(...) / ehs::Ns::Func(...) — enables `x = ehs::Window::PumpWait(16)` etc.
	{
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0, nameEnd = 0;
		if (ParseCallName(compiler, expr, 0, callName, nameEnd) && nameEnd < expr.Size() &&
			expr[nameEnd].GetValue() == "(")
		{
			open = nameEnd;
			if (MatchCallParens(expr, open, close))
			{
				/* Only treat as a pure call when ')' ends the expression.
				 * Otherwise `Foo() != 9` must fall through to binary-op split. */
				if (close + 1 == expr.Size())
				{
					ehs::Vector<ehs::Vector<Token>> args;
					CollectCallArgs(expr, open, close, args);
					Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);
					if (fn)
						return EmitResolvedCall(compiler, text, lang, locals, callName, fn, args);
					if (TryCompileFnPtrCall(compiler, text, lang, locals, callName, args))
						return true;
					if (FindLocal(locals, callName) && FindLocal(locals, callName)->isFnPtr)
						return false;
					if (FindClassByName(compiler, callName))
					{
						ehs::Vector<ehs::Vector<Token>> args;
						CollectCallArgs(expr, open, close, args);
						return CompileClassCtorToRax(compiler, text, lang, locals, callName, args);
					}
					if (!g_overloadConstError)
						LangErr(UnknownCallMessage(compiler, callName));
					return false;
				}
			}
		}
		if (RejectDottedClassStaticCall(compiler, expr, 0))
			return false;
		if (LooksLikeDottedNamespaceAccess(compiler, locals, expr, 0))
		{
			LangErr("Namespace access uses '::', as in ehs::Console::Write.");
			return false;
		}
	}

	{
		ehs::Array<Token> cond, thenE, elseE;
		if (SplitTernaryExpr(expr, cond, thenE, elseE))
		{
			ehs::Str_8 className;
			if (ExprYieldsClass(compiler, locals, expr, className))
				return EmitClassTernaryToRax(compiler, text, lang, locals, className, cond, thenE, elseE);
			if (!CompileExpressionToRax(compiler, text, lang, locals, cond))
				return false;
			EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, cond));
			ehs::UInt_64 jzElse = text->Size();
			EmitJzRel32(text, 0);
			const ExprVal thenVal = InferExprVal(compiler, lang, locals, thenE);
			const ExprVal elseVal = InferExprVal(compiler, lang, locals, elseE);
			const ehs::UInt_8 branchW = thenVal.floatW > elseVal.floatW ? thenVal.floatW : elseVal.floatW;
			const ehs::Str_8 branchType = branchW == 4 ? "Float_32" : branchW == 8 ? "Float_64" : "SInt_64";
			if (!CompileExpressionToRax(compiler, text, lang, locals, thenE))
				return false;
			EmitConvertRaxToType(text, lang, thenVal, branchType);
			ehs::UInt_64 jmpDone = text->Size();
			EmitJmpRel32(text, 0);
			ehs::UInt_64 elseAt = text->Size();
			if (!CompileExpressionToRax(compiler, text, lang, locals, elseE))
				return false;
			EmitConvertRaxToType(text, lang, elseVal, branchType);
			ehs::UInt_64 doneAt = text->Size();
			PatchCondBrRel(text, jzElse, elseAt);
			PatchJmpRel(text, jmpDone, doneAt);
			return true;
		}
	}

	if (expr.Size() >= 2 && (expr[0].GetValue() == "-" || expr[0].GetValue() == "+") &&
		(expr[0].GetType() == TokenT::UNARY_OPERATOR || expr[0].GetType() == TokenT::COMPOUND_OPERATOR) &&
		IsUnaryExpr(expr))
	{
		ehs::Array<Token> rest(&expr[1], expr.Size() - 1);
		if (!CompileExpressionToRax(compiler, text, lang, locals, rest))
			return false;
		if (expr[0].GetValue() == "-")
		{
			ExprVal v = InferExprVal(compiler, lang, locals, rest);
			EmitSignExtendRax(text, v);
			EmitNegateRax(text, v.floatW);
		}
		return true;
	}

	// Split on rightmost lowest-precedence binary op (left-associative).
	const ehs::SInt_64 bestIdx = FindBinaryOperator(expr);
	if (bestIdx > 0)
	{
		ehs::Array<Token> lhs(&expr[0], (ehs::UInt_64)bestIdx);
		ehs::Array<Token> rhs(&expr[(ehs::UInt_64)bestIdx + 1], expr.Size() - (ehs::UInt_64)bestIdx - 1);
		ehs::Str_8 op = expr[(ehs::UInt_64)bestIdx].GetValue();
		if (TryCompileClassBinary(compiler, text, lang, locals, lhs, rhs, op))
			return true;
		if (TryCompileFreeBinary(compiler, text, lang, locals, lhs, rhs, op))
			return true;
		ehs::Str_8 lhsClass;
		if (ExprYieldsClass(compiler, locals, lhs, lhsClass) && ExprIsNumber(compiler, lang, locals, rhs) &&
			FindClassOperator(compiler, lhsClass, op, false) &&
			!ClassOperatorFor(compiler, lang, locals, lhsClass, op, rhs))
		{
			LangErr("Class '" + lhsClass + "' has no " + op + " operator that takes the number '" + PathText(rhs) + "'.");
			return false;
		}

		ehs::UInt_32 lhsStride = ExprAddrStride(compiler, lang, locals, lhs);
		ehs::UInt_32 rhsStride = ExprAddrStride(compiler, lang, locals, rhs);
		if ((op == "+" || op == "-") && (lhsStride || rhsStride))
		{
			ehs::Str_8 className;
			if ((lhsStride && ExprYieldsClass(compiler, locals, rhs, className)) ||
				(rhsStride && ExprYieldsClass(compiler, locals, lhs, className)))
			{
				LangErr("Pointer arithmetic needs an integer offset. Dereference the pointer to use a class operator.");
				return false;
			}
		}

		if (op == "&&")
		{
			if (!CompileExpressionToRax(compiler, text, lang, locals, lhs))
				return false;
			EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, lhs));
			ehs::UInt_64 jzFalse = text->Size();
			EmitJzRel32(text, 0);

			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;
			EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, rhs));
			EmitSetccEax(text, 0x95);
			ehs::UInt_64 jmpDone = text->Size();
			EmitJmpRel32(text, 0);

			ehs::UInt_64 falseAt = text->Size();
			EmitMovEaxImm32(text, 0);
			ehs::UInt_64 doneAt = text->Size();
			PatchCondBrRel(text, jzFalse, falseAt);
			PatchJmpRel(text, jmpDone, doneAt);
			return true;
		}
		if (op == "||")
		{
			if (!CompileExpressionToRax(compiler, text, lang, locals, lhs))
				return false;
			EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, lhs));
			ehs::UInt_64 jnzTrue = text->Size();
			EmitJnzRel32(text, 0);

			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;
			EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, rhs));
			EmitSetccEax(text, 0x95);
			ehs::UInt_64 jmpDone = text->Size();
			EmitJmpRel32(text, 0);

			ehs::UInt_64 trueAt = text->Size();
			EmitMovEaxImm32(text, 1);
			ehs::UInt_64 doneAt = text->Size();
			PatchCondBrRel(text, jnzTrue, trueAt);
			PatchJmpRel(text, jmpDone, doneAt);
			return true;
		}

		ExprVal lhsVal = InferExprVal(compiler, lang, locals, lhs);
		ExprVal rhsVal = InferExprVal(compiler, lang, locals, rhs);
		bool cmpOp = (op == "==" || op == "!=" || op == "<" || op == ">" || op == "<=" || op == ">=");
		bool arithOp = (op == "+" || op == "-" || op == "*" || op == "/" || op == "%");
		bool useFloat = (lhsVal.floatW || rhsVal.floatW) && (cmpOp || arithOp);
		/* Signed values are widened before use, so signed work is always 64-bit. */
		const bool signedOp = op == ">>" ? !lhsVal.uns && !lhsVal.literal : !CombineInt(lhsVal, rhsVal).uns;
		bool wide = lhsVal.floatW || rhsVal.floatW || !lhsVal.uns || !rhsVal.uns || lhsVal.intSize == 8 ||
			rhsVal.intSize == 8;
		ehs::UInt_8 floatW = 0;
		if (useFloat)
		{
			floatW = 4;
			if (lhsVal.floatW == 8 || rhsVal.floatW == 8)
				floatW = 8;
			wide = true;
		}

		if (!CompileExpressionToRax(compiler, text, lang, locals, lhs))
			return false;
		if (useFloat)
		{
			if (lhsVal.floatW != floatW)
				EmitConvertRaxToType(text, lang, lhsVal, floatW == 4 ? ehs::Str_8("Float_32") : ehs::Str_8("Float_64"));
		}
		else
			EmitSignExtendRax(text, lhsVal);

		ehs::UInt_32 spillOff = AllocBinOpSpillSlot();
		if (EmitIsAArch64())
			A64_EmitStoreLocalFromX0(text, spillOff, 8);
		else
			EmitStoreLocalFromRax(text, spillOff, 8);

		if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
		{
			ReleaseBinOpSpillSlot();
			return false;
		}
		if (useFloat)
		{
			if (rhsVal.floatW != floatW)
				EmitConvertRaxToType(text, lang, rhsVal, floatW == 4 ? ehs::Str_8("Float_32") : ehs::Str_8("Float_64"));
		}
		else
			EmitSignExtendRax(text, rhsVal);

		if (EmitIsAArch64())
		{
			A64_EmitMovXnXm(text, 1, 0); /* x1 = rhs */
			A64_EmitLoadLocalZx(text, spillOff, 8); /* x0 = lhs */
		}
		else if (wide)
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC2); /* mov rdx, rax (rhs) */
			EmitLoadLocalRax64(text, spillOff); /* rax = lhs */
		}
		else
		{
			EmitU8(text, 0x89); EmitU8(text, 0xC2); /* mov edx, eax */
			EmitLoadLocalZx(text, spillOff, 4);
		}
		ReleaseBinOpSpillSlot();

		if ((op == "+" || op == "-") && (lhsStride || rhsStride))
		{
			if (op == "+" && lhsStride && rhsStride)
			{
				LangErr("Cannot add two pointers.");
				return false;
			}
			if (op == "-" && rhsStride && !lhsStride)
			{
				LangErr("Cannot subtract a pointer from a non-pointer.");
				return false;
			}
			ehs::UInt_32 stride = lhsStride ? lhsStride : rhsStride;
			if (stride > 1 && !(op == "-" && lhsStride && rhsStride))
			{
				if (EmitIsAArch64())
				{
					if (stride > 65535)
						return false;
					A64_EmitInsn(text, 0xD2800000u | (stride << 5) | 2u); /* movz x2, #stride */
					if (lhsStride && !rhsStride)
						A64_EmitInsn(text, 0x9B027C21u); /* mul x1, x1, x2 */
					else
						A64_EmitInsn(text, 0x9B027C00u); /* mul x0, x0, x2 */
				}
				else if ((lhsStride && !rhsStride))
				{
					EmitU8(text, 0x50); /* push rax */
					EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xD0); /* mov rax, rdx */
					EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC0); EmitU32(text, stride);
					EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC2); /* mov rdx, rax */
					EmitU8(text, 0x58); /* pop rax */
				}
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC0); EmitU32(text, stride);
				}
			}
		}

		if (useFloat && arithOp)
		{
			EmitFloatBinOp(text, floatW, op);
			return true;
		}
		if (useFloat && cmpOp)
		{
			EmitFloatCmp(text, floatW, op);
			return true;
		}

		if (EmitIsAArch64())
		{
			A64_EmitIntBinOp(text, wide, op.Size() ? &op[0] : "+", signedOp);
			if (op == "-" && lhsStride && rhsStride && lhsStride > 1)
			{
				if (lhsStride > 65535)
					return false;
				A64_EmitInsn(text, 0xD2800000u | (lhsStride << 5) | 2u); /* movz x2, #stride */
				A64_EmitInsn(text, 0x9AC20C00u); /* sdiv x0, x0, x2 */
			}
			return true;
		}

		if (op == "+")
		{
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xD0); }
			else { EmitU8(text, 0x01); EmitU8(text, 0xD0); }
			return true;
		}
		if (op == "-")
		{
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x29); EmitU8(text, 0xD0); }
			else { EmitU8(text, 0x29); EmitU8(text, 0xD0); }
			if (lhsStride && rhsStride && lhsStride > 1)
			{
				EmitU8(text, 0x48); EmitU8(text, 0x99); /* cqo */
				EmitU8(text, 0x48); EmitU8(text, 0xC7); EmitU8(text, 0xC1); EmitU32(text, lhsStride); /* mov rcx, stride */
				EmitU8(text, 0x48); EmitU8(text, 0xF7); EmitU8(text, 0xF9); /* idiv rcx */
			}
			return true;
		}
		if (op == "*")
		{
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0xAF); EmitU8(text, 0xC2); }
			else { EmitU8(text, 0x0F); EmitU8(text, 0xAF); EmitU8(text, 0xC2); }
			return true;
		}
		if (op == "/" || op == "%")
		{
			if (wide)
			{
				EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xD1);
				if (signedOp)
				{
					EmitU8(text, 0x48); EmitU8(text, 0x99); /* cqo */
				}
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x31); EmitU8(text, 0xD2);
				}
				EmitU8(text, 0x48); EmitU8(text, 0xF7); EmitU8(text, signedOp ? 0xF9 : 0xF1); /* idiv/div rcx */
				if (op == "%") { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xD0); }
			}
			else
			{
				EmitU8(text, 0x89); EmitU8(text, 0xD1);
				EmitU8(text, 0x31); EmitU8(text, 0xD2);
				EmitU8(text, 0xF7); EmitU8(text, 0xF1);
				if (op == "%") { EmitU8(text, 0x89); EmitU8(text, 0xD0); }
			}
			return true;
		}
		if (op == "&")
		{
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x21); EmitU8(text, 0xD0); }
			else { EmitU8(text, 0x21); EmitU8(text, 0xD0); }
			return true;
		}
		if (op == "|")
		{
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x09); EmitU8(text, 0xD0); }
			else { EmitU8(text, 0x09); EmitU8(text, 0xD0); }
			return true;
		}
		if (op == "^")
		{
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x31); EmitU8(text, 0xD0); }
			else { EmitU8(text, 0x31); EmitU8(text, 0xD0); }
			return true;
		}
		if (op == "<<")
		{
			EmitU8(text, 0x89); EmitU8(text, 0xD1);
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0xD3); EmitU8(text, 0xE0); }
			else { EmitU8(text, 0xD3); EmitU8(text, 0xE0); }
			return true;
		}
		if (op == ">>")
		{
			EmitU8(text, 0x89); EmitU8(text, 0xD1);
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0xD3); EmitU8(text, signedOp ? 0xF8 : 0xE8); } /* sar/shr */
			else { EmitU8(text, 0xD3); EmitU8(text, 0xE8); }
			return true;
		}

		if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x39); EmitU8(text, 0xD0); }
		else { EmitU8(text, 0x39); EmitU8(text, 0xD0); }

		if (op == "==") { EmitSetccEax(text, 0x94); return true; }
		if (op == "!=") { EmitSetccEax(text, 0x95); return true; }
		if (op == "<")  { EmitSetccEax(text, signedOp ? 0x9C : 0x92); return true; }
		if (op == ">")  { EmitSetccEax(text, signedOp ? 0x9F : 0x97); return true; }
		if (op == "<=") { EmitSetccEax(text, signedOp ? 0x9E : 0x96); return true; }
		if (op == ">=") { EmitSetccEax(text, signedOp ? 0x9D : 0x93); return true; }
	}

	if (expr.Size() >= 2 && expr[0].GetValue() == "!")
	{
		ehs::Array<Token> rest(&expr[1], expr.Size() - 1);
		if (!CompileExpressionToRax(compiler, text, lang, locals, rest))
			return false;
		EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, rest));
		EmitSetccEax(text, 0x94);
		return true;
	}

	if (expr.Size() >= 2 && expr[0].GetValue() == "~")
	{
		ehs::Array<Token> rest(&expr[1], expr.Size() - 1);
		if (!CompileExpressionToRax(compiler, text, lang, locals, rest))
			return false;
		const ExprVal val = InferExprVal(compiler, lang, locals, rest);
		EmitSignExtendRax(text, val);
		EmitBitwiseNotRax(text);
		/* The result is a value of the enum too, so it has no bits above the size of the enum. */
		if (val.enumType && val.uns)
			EmitNarrowRax(text, lang, IntVal(8, true), val.enumType->GetName());
		return true;
	}

	return false;
}

/* The tokens that a declaration names: a in Type a, Type *a, Type a(..), Type (*a)(..), and a and b in
   Type a, Type b = f(). */
static bool IsDeclaredName(const ehs::Array<Token> &line, ehs::UInt_64 at)
{
	if (!line.Size() || line[0].GetType() != TokenT::TYPE || !at)
		return false;
	const ehs::Str_8 &before = line[at - 1].GetValue();
	if (at == 3 && before == "*" && line[1].GetValue() == "(")
		return true;
	for (ehs::UInt_64 i = 0; i < at; ++i)
	{
		const ehs::Str_8 &v = line[i].GetValue();
		if (v == "=" || v == "(" || v == "[" || v == "{")
			return false;
	}
	return line[at - 1].GetType() == TokenT::TYPE || before == "*" || before == "&" || before == ",";
}

/* Writes a field that is named on its own as this->field. A local hides a field, and a field hides a global.
   Every statement and condition passes here once, so the code after it has one form to compile. */
static ehs::Array<Token> QualifyFields(Compiler *compiler, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line, const ehs::Str_8 &thisType)
{
	if (!thisType.Size() || !FindLocal(locals, ehs::Str_8("this")))
		return line;
	ehs::Array<Token> out;
	bool changed = false;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		const Token &tok = line[i];
		const ehs::Str_8 before = i ? line[i - 1].GetValue() : ehs::Str_8();
		const ehs::Str_8 after = i + 1 < line.Size() ? line[i + 1].GetValue() : ehs::Str_8();
		bool field = tok.GetType() == TokenT::IDENTIFIER && tok.GetValue() != "this" && before != "." &&
			before != "->" && before != "::" && before != "Mv" && after != "::" && after != "(" &&
			!IsDeclaredName(line, i);
		if (field)
		{
			LocalVar *local = FindLocal(locals, tok.GetValue());
			field = !local || local->isGlobalObj;
			for (ehs::UInt_64 a = 0; a < g_staticArrays.Size() && field; ++a)
				field = g_staticArrays[a].name != tok.GetValue();
		}
		if (!field || !FindMember(compiler, thisType, tok.GetValue()))
		{
			out.Push(tok);
			continue;
		}
		const ehs::Array<Token> path = ThisMemberPath(tok);
		for (ehs::UInt_64 t = 0; t < path.Size(); ++t)
			out.Push(path[t]);
		changed = true;
	}
	return changed ? out : line;
}

bool EmitBranchIfFalse(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &condIn, ehs::UInt_64 &jzPatchAt)
{
	const ehs::Array<Token> cond = QualifyFields(compiler, locals, condIn, g_bodyThisType);
	if (!CompileExpressionToRax(compiler, text, lang, locals, cond))
		return false;
	EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, cond));
	jzPatchAt = text->Size();
	EmitJzRel32(text, 0);
	return true;
}


/* [rsp+disp] for outgoing stack arg. Caller must have reserved the frame. */
ehs::UInt_32 OutgoingStackArgDisp(bool sysv, ehs::UInt_8 argIndex)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	ehs::UInt_32 slot = (ehs::UInt_32)(argIndex - maxR);
	if (!sysv && !EmitIsAArch64())
		return 0x20 + slot * 8; /* Win64 past shadow */
	return slot * 8;
}

void EmitMovRegImm32(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 imm)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	if (argIndex >= maxR)
	{
		EmitMovEaxImm32(sect, imm);
		EmitStoreRaxToRspDisp(sect, OutgoingStackArgDisp(sysv, argIndex));
		return;
	}
	if (EmitIsAArch64())
	{
		A64_EmitMovImm64ToArg(sect, sysv, argIndex, imm);
		return;
	}
	if (sysv)
	{
		// rdi, rsi, rdx, rcx, r8, r9
		if (argIndex == 0) { EmitU8(sect, 0xBF); EmitU32(sect, imm); }
		else if (argIndex == 1) { EmitU8(sect, 0xBE); EmitU32(sect, imm); }
		else if (argIndex == 2) { EmitU8(sect, 0xBA); EmitU32(sect, imm); }
		else if (argIndex == 3) { EmitU8(sect, 0xB9); EmitU32(sect, imm); }
		else if (argIndex == 4) { EmitU8(sect, 0x41); EmitU8(sect, 0xB8); EmitU32(sect, imm); }
		else if (argIndex == 5) { EmitU8(sect, 0x41); EmitU8(sect, 0xB9); EmitU32(sect, imm); }
		return;
	}

	// Win64: rcx, rdx, r8, r9
	if (argIndex == 0) { EmitU8(sect, 0xB9); EmitU32(sect, imm); }
	else if (argIndex == 1) { EmitU8(sect, 0xBA); EmitU32(sect, imm); }
	else if (argIndex == 2) { EmitU8(sect, 0x41); EmitU8(sect, 0xB8); EmitU32(sect, imm); }
	else { EmitU8(sect, 0x41); EmitU8(sect, 0xB9); EmitU32(sect, imm); }
}

void EmitLeaArgLocal(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	if (argIndex >= maxR)
	{
		/* lea rax, [local]; store into outgoing stack slot */
		if (EmitIsAArch64())
			A64_EmitLeaLocal(sect, 0, offset);
		else
		{
			EmitU8(sect, 0x48); EmitU8(sect, 0x8D); EmitRbpDisp(sect, 0, offset);
		}
		EmitStoreRaxToRspDisp(sect, OutgoingStackArgDisp(sysv, argIndex));
		return;
	}
	if (EmitIsAArch64()) { A64_EmitLeaArgLocal(sect, sysv, argIndex, offset); return; }
	// SysV: rdi,rsi,rdx,rcx,r8,r9 — Win64: rcx,rdx,r8,r9
	if (sysv)
	{
		if (argIndex <= 3)
		{
			static const ehs::UInt_8 regs[] = {7, 6, 2, 1};
			EmitU8(sect, 0x48); EmitU8(sect, 0x8D); EmitRbpDisp(sect, regs[argIndex], offset);
		}
		else
		{
			static const ehs::UInt_8 regs[] = {0, 1}; // r8, r9 (REX.B)
			EmitU8(sect, 0x4C); EmitU8(sect, 0x8D); EmitRbpDisp(sect, regs[argIndex - 4], offset);
		}
		return;
	}

	if (argIndex <= 1)
	{
		static const ehs::UInt_8 regs[] = {1, 2}; // rcx, rdx
		EmitU8(sect, 0x48); EmitU8(sect, 0x8D); EmitRbpDisp(sect, regs[argIndex], offset);
	}
	else
	{
		static const ehs::UInt_8 regs[] = {0, 1}; // r8, r9
		EmitU8(sect, 0x4C); EmitU8(sect, 0x8D); EmitRbpDisp(sect, regs[argIndex - 2], offset);
	}
}

void EmitLoadArgLocal64(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	if (argIndex >= maxR)
	{
		EmitLoadLocalRax64(sect, offset);
		EmitStoreRaxToRspDisp(sect, OutgoingStackArgDisp(sysv, argIndex));
		return;
	}
	if (EmitIsAArch64()) { A64_EmitLoadArgLocal64(sect, sysv, argIndex, offset); return; }
	if (sysv)
	{
		if (argIndex <= 3)
		{
			static const ehs::UInt_8 regs[] = {7, 6, 2, 1};
			EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitRbpDisp(sect, regs[argIndex], offset);
		}
		else
		{
			static const ehs::UInt_8 regs[] = {0, 1};
			EmitU8(sect, 0x4C); EmitU8(sect, 0x8B); EmitRbpDisp(sect, regs[argIndex - 4], offset);
		}
		return;
	}

	if (argIndex <= 1)
	{
		static const ehs::UInt_8 regs[] = {1, 2};
		EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitRbpDisp(sect, regs[argIndex], offset);
	}
	else
	{
		static const ehs::UInt_8 regs[] = {0, 1};
		EmitU8(sect, 0x4C); EmitU8(sect, 0x8B); EmitRbpDisp(sect, regs[argIndex - 2], offset);
	}
}

void EmitMovEaxToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	if (argIndex >= maxR)
	{
		EmitStoreRaxToRspDisp(sect, OutgoingStackArgDisp(sysv, argIndex));
		return;
	}
	if (EmitIsAArch64()) { A64_EmitMovW0ToArg(sect, sysv, argIndex); return; }
	if (sysv)
	{
		if (argIndex == 0) { EmitU8(sect, 0x89); EmitU8(sect, 0xC7); }
		else if (argIndex == 1) { EmitU8(sect, 0x89); EmitU8(sect, 0xC6); }
		else if (argIndex == 2) { EmitU8(sect, 0x89); EmitU8(sect, 0xC2); }
		else if (argIndex == 3) { EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
		else if (argIndex == 4) { EmitU8(sect, 0x41); EmitU8(sect, 0x89); EmitU8(sect, 0xC0); }
		else if (argIndex == 5) { EmitU8(sect, 0x41); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
		return;
	}

	if (argIndex == 0) { EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
	else if (argIndex == 1) { EmitU8(sect, 0x89); EmitU8(sect, 0xC2); }
	else if (argIndex == 2) { EmitU8(sect, 0x41); EmitU8(sect, 0x89); EmitU8(sect, 0xC0); }
	else if (argIndex == 3) { EmitU8(sect, 0x41); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
}

void EmitMovRaxToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	if (argIndex >= maxR)
	{
		EmitStoreRaxToRspDisp(sect, OutgoingStackArgDisp(sysv, argIndex));
		return;
	}
	if (EmitIsAArch64()) { A64_EmitMovX0ToArg(sect, sysv, argIndex); return; }
	if (sysv)
	{
		if (argIndex == 0) { EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC7); }
		else if (argIndex == 1) { EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC6); }
		else if (argIndex == 2) { EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC2); }
		else if (argIndex == 3) { EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
		else if (argIndex == 4) { EmitU8(sect, 0x49); EmitU8(sect, 0x89); EmitU8(sect, 0xC0); }
		else if (argIndex == 5) { EmitU8(sect, 0x49); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
		return;
	}

	if (argIndex == 0) { EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
	else if (argIndex == 1) { EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC2); }
	else if (argIndex == 2) { EmitU8(sect, 0x49); EmitU8(sect, 0x89); EmitU8(sect, 0xC0); }
	else if (argIndex == 3) { EmitU8(sect, 0x49); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); }
}

void EmitMovImm64ToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_64 imm)
{
	ehs::UInt_8 maxR = MaxRegArgs(sysv);
	if (argIndex >= maxR)
	{
		EmitMovRaxImm64(sect, imm);
		EmitStoreRaxToRspDisp(sect, OutgoingStackArgDisp(sysv, argIndex));
		return;
	}
	if (EmitIsAArch64()) { A64_EmitMovImm64ToArg(sect, sysv, argIndex, imm); return; }
	if (sysv)
	{
		if (argIndex == 0) { EmitU8(sect, 0x48); EmitU8(sect, 0xBF); EmitU64(sect, imm); }
		else if (argIndex == 1) EmitMovRsiImm64(sect, imm);
		else if (argIndex == 2) { EmitU8(sect, 0x48); EmitU8(sect, 0xBA); EmitU64(sect, imm); }
		else if (argIndex == 3) { EmitU8(sect, 0x48); EmitU8(sect, 0xB9); EmitU64(sect, imm); }
		else if (argIndex == 4) { EmitU8(sect, 0x49); EmitU8(sect, 0xB8); EmitU64(sect, imm); }
		else if (argIndex == 5) { EmitU8(sect, 0x49); EmitU8(sect, 0xB9); EmitU64(sect, imm); }
		return;
	}

	if (argIndex == 0) { EmitU8(sect, 0x48); EmitU8(sect, 0xB9); EmitU64(sect, imm); }
	else if (argIndex == 1) { EmitU8(sect, 0x48); EmitU8(sect, 0xBA); EmitU64(sect, imm); }
	else if (argIndex == 2) { EmitU8(sect, 0x49); EmitU8(sect, 0xB8); EmitU64(sect, imm); }
	else if (argIndex == 3) { EmitU8(sect, 0x49); EmitU8(sect, 0xB9); EmitU64(sect, imm); }
}

void EmitStoreLocalRsi(Section *sect, ehs::UInt_32 offset)
{
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x89);
	EmitU8(sect, 0x75);
	EmitU8(sect, (ehs::UInt_8)(-((ehs::SInt_32)offset)));
}

/* Set while compiling a function body — prefer same-namespace callees. */
static ehs::Str_8 g_activeFnScope;
static ehs::Str_8 g_fnRetType;
struct LoopContext
{
	ehs::Vector<ehs::UInt_64> breaks;
	ehs::Vector<ehs::UInt_64> continues;
	ehs::UInt_64 scopeMark = 0;
	ehs::UInt_64 deferKeep = 0;
	ehs::UInt_32 seq = 0;
};
static LoopContext *g_activeLoop = nullptr;

struct SwitchArm
{
	ehs::UInt_64 line = 0;
	ehs::UInt_64 value = 0;
	ehs::UInt_64 jePatch = 0;
	bool isDefault = false;
};

struct SwitchContext
{
	ehs::Vector<ehs::UInt_64> breaks;
	ehs::Vector<SwitchArm> arms;
	ehs::UInt_64 scopeMark = 0;
	ehs::UInt_64 deferKeep = 0;
	ehs::UInt_32 seq = 0;
	ehs::UInt_64 defaultJmp = 0;
	bool hasDefault = false;
};
static SwitchContext *g_activeSwitch = nullptr;
static ehs::UInt_32 g_controlSeq = 0;

struct DeferStmt
{
	ehs::Array<Token> line;
};
static ehs::Vector<DeferStmt> g_defers;
static ehs::Vector<ehs::UInt_64> g_deferScopeStarts;
static bool g_emittingDefer = false;

static ehs::Vector<ehs::UInt_64> g_staticArrayScopes;

void ResetDefers()
{
	while (g_staticArrays.Size())
		g_staticArrays.Pop();
	while (g_staticArrayScopes.Size())
		g_staticArrayScopes.Pop();
	while (g_defers.Size())
		g_defers.Pop();
	while (g_deferScopeStarts.Size())
		g_deferScopeStarts.Pop();
	g_emittingDefer = false;
}

void PushDeferScope()
{
	g_deferScopeStarts.Push(g_defers.Size());
	g_staticArrayScopes.Push(g_staticArrays.Size());
}

ehs::UInt_64 CurrentDeferScopeStart()
{
	if (!g_deferScopeStarts.Size())
		return 0;
	return g_deferScopeStarts[g_deferScopeStarts.Size() - 1];
}

ehs::Str_8 ParentScopeOf(const ehs::Str_8 &fullName)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i + 1 < fullName.Size(); ++i)
		if (fullName[i] == ':' && fullName[i + 1] == ':')
			cut = i;
	if (!cut)
		return {};
	return ehs::Str_8(&fullName[0], cut);
}

bool NameInScope(const ehs::Str_8 &full, const ehs::Str_8 &scope)
{
	if (!scope.Size())
		return false;
	if (full.Size() <= scope.Size() + 2)
		return false;
	for (ehs::UInt_64 i = 0; i < scope.Size(); ++i)
		if (full[i] != scope[i])
			return false;
	return full[scope.Size()] == ':' && full[scope.Size() + 1] == ':';
}

ehs::Str_8 SwapScopeSep(const ehs::Str_8 &name)
{
	ehs::Str_8 out;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
	{
		if (name[i] == ':' && i + 1 < name.Size() && name[i + 1] == ':')
		{
			out.Push('.');
			++i;
		}
		else if (name[i] == '.')
		{
			out.Push(':');
			out.Push(':');
		}
		else
			out.Push(name[i]);
	}
	return out;
}

Symbol *FindFunctionByCallName(Compiler *compiler, const ehs::Str_8 &name)
{
	Symbol *exact = compiler->GetSymbol(SymbolType::FUNCTION, name);
	if (exact)
		return exact;

	ehs::Str_8 swapped = SwapScopeSep(name);
	if (swapped != name)
	{
		exact = compiler->GetSymbol(SymbolType::FUNCTION, swapped);
		if (exact)
			return exact;
	}

	if (NameHasScopeSep(name))
		return nullptr;

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Array<ehs::UInt_32> ids;
	compiler->CollectByShortName(SymbolType::FUNCTION, name, ids);
	Symbol *global = nullptr;
	Symbol *scoped = nullptr;
	Symbol *enclosing = nullptr;
	for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[ids[i]];
		const ehs::Str_8 &full = StripOverloadSuffix(sym->GetName());
		if (full == name || full == swapped)
		{
			global = sym;
			continue;
		}
		if (!FunctionVisibleUnscoped(compiler, sym->GetName()))
			continue;
		if (NameInScope(full, g_activeFnScope) || NameInScope(SwapScopeSep(full), g_activeFnScope))
			scoped = sym;
		else
			enclosing = sym;
	}
	if (global)
		return global;
	if (scoped)
		return scoped;
	return enclosing;
}

ehs::Str_8 CallableNamespaceOf(const ehs::Str_8 &fullName)
{
	ehs::Str_8 bare = StripOverloadSuffix(fullName);
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i + 1 < bare.Size(); ++i)
	{
		if (bare[i] == '.')
			return {};
		if (bare[i] == ':' && bare[i + 1] == ':')
			cut = i;
	}
	if (!cut)
		return {};
	return ehs::Str_8(&bare[0], cut);
}

bool NamespaceVisibleUnscoped(const ehs::Str_8 &fnNs)
{
	if (!fnNs.Size())
		return true;
	if (!g_activeFnScope.Size())
		return false;
	if (g_activeFnScope == fnNs)
		return true;
	if (g_activeFnScope.Size() > fnNs.Size() + 2)
	{
		for (ehs::UInt_64 i = 0; i < fnNs.Size(); ++i)
			if (g_activeFnScope[i] != fnNs[i])
				return false;
		return g_activeFnScope[fnNs.Size()] == ':' && g_activeFnScope[fnNs.Size() + 1] == ':';
	}
	return false;
}

bool FunctionVisibleUnscoped(Compiler *compiler, const ehs::Str_8 &fullName)
{
	ehs::Str_8 bare = StripOverloadSuffix(fullName);
	ehs::UInt_64 classCut = 0;
	bool isMethod = false;
	for (ehs::UInt_64 i = 0; i < bare.Size(); ++i)
	{
		if (bare[i] == '.')
		{
			classCut = i;
			isMethod = true;
		}
	}
	if (isMethod)
	{
		if (!classCut || !g_stmtThisType.Size())
			return false;
		ehs::Str_8 owner(&bare[0], classCut);
		if (owner == g_stmtThisType)
			return true;
		return compiler && ClassDerivesFrom(compiler, g_stmtThisType, owner);
	}
	return NamespaceVisibleUnscoped(CallableNamespaceOf(bare));
}

ehs::Str_8 UnknownCallMessage(Compiler *compiler, const ehs::Str_8 &name)
{
	if (!compiler || NameHasScopeSep(name))
		return "Unknown function '" + name + "'.";

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Str_8 example;
	ehs::UInt_64 namespaced = 0;
	if (symbols)
	{
		for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
		{
			const Symbol &sym = (*symbols)[i];
			if (sym.GetType() != SymbolType::FUNCTION)
				continue;
			if (CallableShortName(sym.GetName()) != name)
				continue;
			ehs::Str_8 ns = CallableNamespaceOf(sym.GetName());
			if (!ns.Size())
				continue;
			++namespaced;
			if (!example.Size())
				example = ns + "::" + name;
		}
	}
	if (namespaced)
		return "Function '" + name + "' requires a namespace, as in " + example + ".";
	return "Unknown function '" + name + "'.";
}

Symbol *FindGlobalVariable(Compiler *compiler, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = g_staticArrays.Size(); i > 0; --i)
		if (g_staticArrays[i - 1].name == name)
			return compiler->GetSymbol(SymbolType::VARIABLE, g_staticArrays[i - 1].symbolName);
	Symbol *exact = compiler->GetSymbol(SymbolType::VARIABLE, name);
	if (exact)
		return exact;
	if (NameHasScopeSep(name))
		return nullptr;

	const ehs::Array<Symbol> *syms = compiler->GetSymbols();
	ehs::Array<ehs::UInt_32> ids;
	compiler->CollectByShortName(SymbolType::VARIABLE, name, ids);
	Symbol *scoped = nullptr;
	Symbol *bestSuffix = nullptr;
	ehs::UInt_64 bestScore = 0;
	bool suffixAmbiguous = false;
	for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
	{
		Symbol *sym = &(*syms)[ids[i]];
		const ehs::Str_8 &full = sym->GetName();
		if (full == name)
			return sym;
		if (!SymbolNameMatches(full, name))
			continue;
		/* Prefer the active function's namespace when bare names collide
		 * (e.g. Buffer::g_ready vs OutLog::g_ready). */
		if (NameInScope(full, g_activeFnScope))
			scoped = sym;
		else
		{
			ehs::UInt_64 score = ScopePrefixScore(full, g_activeFnScope);
			if (!bestSuffix || score > bestScore)
			{
				bestScore = score;
				bestSuffix = sym;
				suffixAmbiguous = false;
			}
			else if (score == bestScore)
				suffixAmbiguous = true;
		}
	}
	if (scoped)
		return scoped;
	/* Ambiguous bare name across unrelated namespaces — require qualification. */
	if (suffixAmbiguous && bestScore == 0)
		return nullptr;
	return bestSuffix;
}

bool GlobalIsByteArray(Symbol *global)
{
	return global && TypeNameIsArray(global->GetValueType());
}

/* NUL-terminated bytes in .data; address in rax. Safe to Return / store past the frame. */
bool EmitCStringLiteralAddrToRax(Compiler *compiler, Section *text, const ehs::Str_8 &str)
{
	Section *data = compiler->GetSection(".data");
	ehs::UInt_64 dataOff = data->Size();
	if (str.Size())
		data->Push((ehs::Byte *)&str[0], str.Size());
	ehs::UInt_8 z = 0;
	data->Push(&z, 1);

	ehs::Str_8 litName = "$lit.";
	litName += dataOff;
	Symbol lit(SymbolType::VARIABLE, litName, 0);
	lit.SetAddress(dataOff);
	lit.SetSize(str.Size() + 1);
	lit.SetValueType(ehs::Str_8("[]"));
	compiler->AddSymbol((Symbol &&)lit);

	if (EmitIsAArch64())
	{
		ehs::UInt_64 immAt = text->Size();
		A64_EmitMovXImm64(text, 0, 0);
		compiler->AddReloc({immAt, litName, RelocType::ABS64});
		return true;
	}
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48);
	EmitU8(text, 0xB8);
	EmitU64(text, 0);
	compiler->AddReloc({immAt, litName, RelocType::ABS64});
	return true;
}

void EmitDerefImportedGlobal(Section *text, Symbol *global)
{
	/* Only a shared import goes through a pointer slot. A static library global
	   is external too, but the linker places it in this image. */
	if (!global || !global->IsExternal() || !global->GetParentName().Size())
		return;
	if (EmitIsAArch64())
	{
		A64_EmitLoadDerefX0(text, 8);
		return;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00); // mov rax, [rax]
}

bool EmitLoadGlobalAddrToRax(Compiler *compiler, Section *text, Symbol *global)
{
	if (!global)
		return false;
	ehs::Str_8 globalName = global->GetName();
	if (EmitIsAArch64())
	{
		ehs::UInt_64 immAt = text->Size();
		A64_EmitMovXImm64(text, 0, 0);
		compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
		EmitDerefImportedGlobal(text, global);
		return true;
	}
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
	EmitDerefImportedGlobal(text, global);
	return true;
}

bool EmitLoadGlobalToRax(Compiler *compiler, Section *text, Symbol *global)
{
	if (!global)
		return false;
	ehs::Str_8 globalName = global->GetName();
	ehs::UInt_64 addr = global->GetAddress();
	ehs::UInt_64 val = global->GetSize();
	bool byteArray = GlobalIsByteArray(global);
	/* Enum constants: address sentinel, value stored in size. */
	if (addr == 18446744073709551615ull)
	{
		if (val > 0xFFFFFFFFull)
		{
			if (EmitIsAArch64())
				A64_EmitMovX0Imm64(text, val);
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, val);
			}
		}
		else
			EmitMovEaxImm32(text, (ehs::UInt_32)val);
		return true;
	}
	/* Byte arrays decay to pointer (address) in value context. */
	if (byteArray)
		return EmitLoadGlobalAddrToRax(compiler, text, global);
	if (EmitIsAArch64())
	{
		ehs::UInt_64 immAt = text->Size();
		A64_EmitMovXImm64(text, 0, 0);
		compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
		EmitDerefImportedGlobal(text, global);
		ehs::UInt_8 sz = 8;
		if (global->GetSize() && global->GetSize() <= 8)
			sz = (ehs::UInt_8)global->GetSize();
		A64_EmitLoadDerefX0(text, sz);
		return true;
	}
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
	EmitDerefImportedGlobal(text, global);
	ehs::UInt_8 sz = 8;
	if (global->GetSize() && global->GetSize() <= 8)
		sz = (ehs::UInt_8)global->GetSize();
	if (sz == 1)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
	}
	else if (sz == 2)
	{
		EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
	}
	else if (sz == 4)
	{
		EmitU8(text, 0x8B); EmitU8(text, 0x00);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00); // mov rax, [rax]
	}
	return true;
}

bool EmitStoreRaxToGlobal(Compiler *compiler, Section *text, Symbol *global)
{
	if (!global)
		return false;
	if (global->IsConst())
		return RejectConstWrite(global->GetName());
	if (!CheckSymbolAccess(compiler, global))
		return false;
	ehs::Str_8 globalName = global->GetName();
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0); // value -> x1
		ehs::UInt_64 immAt = text->Size();
		A64_EmitMovXImm64(text, 0, 0);
		compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
		EmitDerefImportedGlobal(text, global);
		ehs::UInt_8 sz = 8;
		if (global->GetSize() && global->GetSize() <= 8)
			sz = (ehs::UInt_8)global->GetSize();
		A64_EmitStoreViaX0(text, sz);
		return true;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
	EmitDerefImportedGlobal(text, global);
	ehs::UInt_8 sz = 8;
	if (global->GetSize() && global->GetSize() <= 8)
		sz = (ehs::UInt_8)global->GetSize();
	if (sz == 1)
	{
		EmitU8(text, 0x88); EmitU8(text, 0x08);
	}
	else if (sz == 2)
	{
		EmitU8(text, 0x66); EmitU8(text, 0x89); EmitU8(text, 0x08);
	}
	else if (sz == 4)
	{
		EmitU8(text, 0x89); EmitU8(text, 0x08);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x08); // mov [rax], rcx
	}
	return true;
}

bool EmitCallArg(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, ehs::UInt_8 argIndex, const Token &arg)
{
	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());

	if (arg.GetType() == TokenT::NUMBER || arg.GetType() == TokenT::BOOLEAN)
	{
		bool ok = false;
		ehs::UInt_64 lit = ParseLiteral(arg, ok);
		if (!ok)
			return false;
		EmitMovRegImm32(text, sysv, argIndex, (ehs::UInt_32)lit);
		return true;
	}

	if (arg.GetType() == TokenT::STRING)
	{
		Section *data = compiler->GetSection(".data");
		ehs::Str_8 str = arg.GetLiteral();
		ehs::UInt_64 dataOff = data->Size();
		data->Push((ehs::Byte *)&str[0], str.Size());
		ehs::Str_8 litName = "$lit.";
		litName += dataOff;
		Symbol lit(SymbolType::VARIABLE, litName, 0);
		lit.SetAddress(dataOff);
		lit.SetSize(str.Size());
		compiler->AddSymbol((Symbol &&)lit);
		ehs::UInt_64 immAt = text->Size() + 2;
		EmitMovImm64ToArg(text, sysv, argIndex, 0);
		compiler->AddReloc({immAt, litName, RelocType::ABS64});
		return true;
	}

	if (arg.GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, arg.GetValue());
		if (local)
		{
			if (local->isStatic)
			{
				Symbol *stat = FindGlobalVariable(compiler, local->staticName);
				if (!EmitLoadGlobalToRax(compiler, text, stat))
					return false;
				EmitMovRaxToArg(text, sysv, argIndex);
				return true;
			}
			// Arrays / buffers marked "[]" or "UInt_64[]": pass address (not a loaded u64)
			if (TypeNameIsArray(local->typeName))
			{
				EmitLeaArgLocal(text, sysv, argIndex, local->offset);
				return true;
			}

			// Pointer params / 8-byte values: load the stored address/value
			if (local->typeName == "*" || (local->size == 8 && local->typeName.Size()))
			{
				EmitLoadArgLocal64(text, sysv, argIndex, local->offset);
				return true;
			}

			if (local->size == 8)
			{
				EmitLoadArgLocal64(text, sysv, argIndex, local->offset);
				return true;
			}

			// Legacy unmarked byte buffers (size!=8 primitives use typed locals)
			if (local->size > 1 && !local->typeName.Size())
			{
				EmitLeaArgLocal(text, sysv, argIndex, local->offset);
				return true;
			}

			EmitLoadLocalZx(text, local->offset, (ehs::UInt_8)local->size);
			EmitMovEaxToArg(text, sysv, argIndex);
			return true;
		}

		Symbol *global = FindGlobalVariable(compiler, arg.GetValue());
		if (!global)
			return false;
		if (!EmitLoadGlobalToRax(compiler, text, global))
			return false;
		EmitMovRaxToArg(text, sysv, argIndex);
		return true;
	}

	return false;
}

bool EmitSyscallArgValue(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const Token &arg)
{
	if (arg.GetType() == TokenT::NUMBER || arg.GetType() == TokenT::BOOLEAN || arg.GetType() == TokenT::CHARACTER)
	{
		bool ok = false;
		ehs::UInt_64 lit = ParseLiteral(arg, ok);
		if (!ok)
			return false;
		if (lit > 0xFFFFFFFFull)
		{
			if (EmitIsAArch64())
				A64_EmitMovX0Imm64(text, lit);
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, lit);
			}
		}
		else
			EmitMovEaxImm32(text, (ehs::UInt_32)lit);
		return true;
	}

	if (arg.GetType() == TokenT::STRING)
	{
		Section *data = compiler->GetSection(".data");
		ehs::Str_8 str = arg.GetLiteral();
		ehs::UInt_64 dataOff = data->Size();
		/* Always NUL-terminate, including empty "" (never pass a zero-length data blob). */
		if (str.Size())
			data->Push((ehs::Byte *)&str[0], str.Size());
		ehs::Byte nul = 0;
		data->Push(&nul, 1);
		ehs::Str_8 litName = "$lit.";
		litName += dataOff;
		Symbol lit(SymbolType::VARIABLE, litName, 0);
		lit.SetAddress(dataOff);
		lit.SetSize(str.Size() + 1);
		compiler->AddSymbol((Symbol &&)lit);
		if (EmitIsAArch64())
		{
			ehs::UInt_64 immAt = text->Size();
			A64_EmitMovXImm64(text, 0, 0);
			compiler->AddReloc({immAt, litName, RelocType::ABS64});
		}
		else
		{
			ehs::UInt_64 immAt = text->Size() + 2;
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
			compiler->AddReloc({immAt, litName, RelocType::ABS64});
		}
		return true;
	}

	if (arg.GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, arg.GetValue());
		if (local)
		{
			if (local->isStatic)
			{
				Symbol *stat = FindGlobalVariable(compiler, local->staticName);
				return EmitLoadGlobalToRax(compiler, text, stat);
			}
			if (TypeNameIsArray(local->typeName))
			{
				if (EmitIsAArch64())
					A64_EmitLeaLocal(text, 0, local->offset);
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x8D);
					EmitRbpDisp(text, 0, local->offset);
				}
				return true;
			}

			if (local->typeName == "*" || (local->size == 8 && local->typeName.Size()) || local->size == 8)
			{
				EmitLoadLocalRax64(text, local->offset);
				return true;
			}

			if (local->size > 1 && !local->typeName.Size())
			{
				if (EmitIsAArch64())
					A64_EmitLeaLocal(text, 0, local->offset);
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x8D);
					EmitRbpDisp(text, 0, local->offset);
				}
				return true;
			}

			EmitLoadLocalZx(text, local->offset, (ehs::UInt_8)local->size);
			return true;
		}

		Symbol *global = FindGlobalVariable(compiler, arg.GetValue());
		if (!global)
		{
			if (arg.GetValue() == "Null")
			{
				EmitMovEaxImm32(text, 0);
				return true;
			}
			return false;
		}
		return EmitLoadGlobalToRax(compiler, text, global);
	}

	return false;
}

void EmitMovRaxToSyscallArg(Section *text, ehs::UInt_8 argIndex)
{
	if (EmitIsAArch64()) { A64_EmitMovX0ToSyscallArg(text, argIndex); return; }
	// Linux/macOS syscall regs: rdi, rsi, rdx, r10, r8, r9
	if (argIndex == 0) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC7); }
	else if (argIndex == 1) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC6); }
	else if (argIndex == 2) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC2); }
	else if (argIndex == 3) { EmitU8(text, 0x49); EmitU8(text, 0x89); EmitU8(text, 0xC2); } // r10
	else if (argIndex == 4) { EmitU8(text, 0x49); EmitU8(text, 0x89); EmitU8(text, 0xC0); } // r8
	else if (argIndex == 5) { EmitU8(text, 0x49); EmitU8(text, 0x89); EmitU8(text, 0xC1); } // r9
}

bool EmitSyscallCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<ehs::Vector<Token>> &args)
{
	if (!Target::SupportsSyscall(compiler->GetTargetOS()))
	{
		LangErr("Syscall is only available for --target linux or macos.");
		return false;
	}

	if (args.Size() < 1 || args.Size() > 7)
		return false;

	/* Spill all args (including syscall number) so expression args are safe. */
	ehs::UInt_32 spillBytes = (ehs::UInt_32)args.Size() * 8;
	if (spillBytes & 0xF)
		spillBytes += 8;
	EmitSubRspImm32(text, spillBytes);

	for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
	{
		if (!EmitArgExprToRax(compiler, text, lang, locals, args[i]))
			return false;
		EmitStoreRaxToRspDisp(text, (ehs::UInt_32)(i * 8));
	}

	if (EmitIsAArch64())
	{
		/* Linux: number in x8, svc #0. Darwin: number in x16, svc #0x80. */
		const bool darwin = compiler->GetTargetOS() == TargetOS::MacOS;
		ehs::UInt_32 imm0 = 0;
		A64_EmitInsn(text, 0xF9400000u | (imm0 << 10) | (31u << 5) | 0); /* ldr x0, [sp] */
		A64_EmitMovXnXm(text, darwin ? 16 : 8, 0);
		/* Load high args first so the final ldr into x0 is the first syscall argument. */
		if (args.Size() > 1)
		{
			ehs::UInt_8 i = (ehs::UInt_8)(args.Size() - 1);
			while (true)
			{
				ehs::UInt_32 imm = ((ehs::UInt_32)(i * 8) / 8) & 0xFFF;
				A64_EmitInsn(text, 0xF9400000u | (imm << 10) | (31u << 5) | 0);
				EmitMovRaxToSyscallArg(text, (ehs::UInt_8)(i - 1));
				if (i == 1)
					break;
				--i;
			}
		}
		if (darwin)
			A64_EmitDarwinSyscall(text);
		else
			EmitSyscall(text);
		EmitAddRspImm32(text, spillBytes);
		return true;
	}

	/* number in [sp]; args in [sp+8..] */
	EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x44); EmitU8(text, 0x24); EmitU8(text, 0); /* mov rax,[rsp] */
	EmitU8(text, 0x50); /* push rax — shifts spill by 8 */

	for (ehs::UInt_8 i = 1; i < args.Size(); ++i)
	{
		ehs::UInt_32 disp = (ehs::UInt_32)(i * 8) + 8; /* +8 for the push */
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x44); EmitU8(text, 0x24);
		EmitU8(text, (ehs::UInt_8)disp);
		EmitMovRaxToSyscallArg(text, (ehs::UInt_8)(i - 1));
	}

	EmitU8(text, 0x58); /* pop rax */
	EmitSyscall(text);
	EmitAddRspImm32(text, spillBytes);
	return true;
}

bool CollectCallArgs(const ehs::Array<Token> &line, ehs::UInt_64 open, ehs::UInt_64 close,
	ehs::Vector<ehs::Vector<Token>> &outArgs)
{
	/* Split on top-level commas so each argument keeps its full expression
	   (e.g. `ty + 2`, `th - 4`), not just the first token. */
	ehs::UInt_64 start = open + 1;
	ehs::SInt_32 depth = 0;
	for (ehs::UInt_64 i = open + 1; i <= close; ++i)
	{
		const ehs::Str_8 &v = (i < close) ? line[i].GetValue() : ehs::Str_8();
		if (i < close)
		{
			if (v == "(" || v == "[")
				++depth;
			else if (v == ")" || v == "]")
				--depth;
		}

		const bool atEnd = (i == close);
		const bool topComma = (i < close && depth == 0 && line[i].GetType() == TokenT::SEPARATOR && v == ",");
		if (atEnd || topComma)
		{
			if (i > start)
			{
				ehs::Vector<Token> arg;
				for (ehs::UInt_64 t = start; t < i; ++t)
					arg.Push(line[t]);
				outArgs.Push((ehs::Vector<Token> &&)arg);
			}
			start = i + 1;
		}
	}
	return true;
}

bool EmitArgExprToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<Token> &arg)
{
	if (!arg.Size())
		return false;
	const LocalVar *ref = arg.Size() == 1 ? FindLocal(locals, arg[0].GetValue()) : nullptr;
	/* A reference to a primitive passes the value it refers to. */
	const bool refValue = ref && ref->isRef && lang && lang->GetPrimitive(ref->typeName);
	if (arg.Size() == 1 && !refValue)
		return EmitSyscallArgValue(compiler, text, locals, arg[0]);
	ehs::Array<Token> expr(arg.Size() ? &arg[0] : nullptr, arg.Size());
	return CompileExpressionToRax(compiler, text, lang, locals, expr);
}

void EmitLoadRspDispToRax(Section *sect, ehs::UInt_32 disp)
{
	if (EmitIsAArch64())
	{
		ehs::UInt_32 imm = (disp / 8) & 0xFFF;
		A64_EmitInsn(sect, 0xF9400000u | (imm << 10) | (31u << 5) | 0u);
		return;
	}
	if (disp < 0x80)
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitU8(sect, 0x44); EmitU8(sect, 0x24);
		EmitU8(sect, (ehs::UInt_8)disp);
		return;
	}
	EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitU8(sect, 0x84); EmitU8(sect, 0x24);
	EmitU32(sect, disp);
}

void EmitLoadRspDispToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 disp)
{
	if (EmitIsAArch64())
	{
		ehs::UInt_32 imm = (disp / 8) & 0xFFF;
		ehs::UInt_32 xd = 0;
		ehs::UInt_8 maxR = MaxRegArgs(sysv);
		if (argIndex < maxR)
			xd = argIndex; /* x0–x7 */
		/* ldr xd, [sp, #disp] */
		A64_EmitInsn(sect, 0xF9400000u | (imm << 10) | (31u << 5) | xd);
		return;
	}

	/* mov <argreg>, qword [rsp+disp] */
	auto emitModrm = [&](ehs::UInt_8 rex, ehs::UInt_8 modrm8, ehs::UInt_8 modrm32)
	{
		if (disp < 0x80)
		{
			EmitU8(sect, rex); EmitU8(sect, 0x8B); EmitU8(sect, modrm8); EmitU8(sect, 0x24);
			EmitU8(sect, (ehs::UInt_8)disp);
		}
		else
		{
			EmitU8(sect, rex); EmitU8(sect, 0x8B); EmitU8(sect, modrm32); EmitU8(sect, 0x24);
			EmitU32(sect, disp);
		}
	};

	if (sysv)
	{
		if (argIndex == 0) emitModrm(0x48, 0x7C, 0xBC);      /* rdi */
		else if (argIndex == 1) emitModrm(0x48, 0x74, 0xB4); /* rsi */
		else if (argIndex == 2) emitModrm(0x48, 0x54, 0x94); /* rdx */
		else if (argIndex == 3) emitModrm(0x48, 0x4C, 0x8C); /* rcx */
		else if (argIndex == 4) emitModrm(0x4C, 0x44, 0x84); /* r8 */
		else if (argIndex == 5) emitModrm(0x4C, 0x4C, 0x8C); /* r9 */
		return;
	}

	if (argIndex == 0) emitModrm(0x48, 0x4C, 0x8C);      /* rcx */
	else if (argIndex == 1) emitModrm(0x48, 0x54, 0x94); /* rdx */
	else if (argIndex == 2) emitModrm(0x4C, 0x44, 0x84); /* r8 */
	else if (argIndex == 3) emitModrm(0x4C, 0x4C, 0x8C); /* r9 */
}

ehs::UInt_8 MaxRetRegs()
{
	return EmitIsAArch64() ? 8 : 9;
}

ehs::UInt_8 RetRegId(ehs::UInt_8 index)
{
	if (EmitIsAArch64())
		return index < 8 ? index : 0;
	static const ehs::UInt_8 regs[] = {0, 2, 1, 6, 7, 8, 9, 10, 11};
	return index < 9 ? regs[index] : 0;
}

void EmitMovGp(Section *sect, ehs::UInt_8 dst, ehs::UInt_8 src)
{
	if (dst == src)
		return;
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(sect, dst, src);
		return;
	}
	ehs::UInt_8 rex = 0x48;
	if (src >= 8)
		rex |= 0x04;
	if (dst >= 8)
		rex |= 0x01;
	EmitU8(sect, rex);
	EmitU8(sect, 0x89);
	EmitU8(sect, (ehs::UInt_8)(0xC0 | ((src & 7) << 3) | (dst & 7)));
}

void EmitLeaRaxLocal(Section *sect, ehs::UInt_32 offset)
{
	if (EmitIsAArch64())
		A64_EmitLeaLocal(sect, 0, offset);
	else
	{
		EmitU8(sect, 0x48);
		EmitU8(sect, 0x8D);
		EmitRbpDisp(sect, 0, offset);
	}
}

void EmitStoreRaxViaPtr(Section *sect, ehs::UInt_32 disp)
{
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(sect, 1, 0);
		A64_EmitLoadLocalZx(sect, g_fnHiddenRetOff, 8);
		if (disp)
		{
			/* x0 += disp; value kept in x1 */
			A64_EmitInsn(sect, 0x91000000u | ((disp & 0xFFF) << 10));
		}
		A64_EmitInsn(sect, 0xF9000001); /* str x1, [x0] */
		return;
	}
	EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0xC1); /* mov rcx, rax */
	EmitLoadLocalRax64(sect, g_fnHiddenRetOff);
	if (!disp)
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0x08);
	}
	else if (disp < 0x80)
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0x48); EmitU8(sect, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x89); EmitU8(sect, 0x88); EmitU32(sect, disp);
	}
}

void EmitLoadViaRaxDisp(Section *sect, ehs::UInt_32 disp)
{
	if (EmitIsAArch64())
	{
		if (disp)
			A64_EmitInsn(sect, 0x91000000u | ((disp & 0xFFF) << 10));
		A64_EmitInsn(sect, 0xF9400000); /* ldr x0, [x0] */
		return;
	}
	if (!disp)
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitU8(sect, 0x00);
	}
	else if (disp < 0x80)
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitU8(sect, 0x40); EmitU8(sect, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitU8(sect, 0x80); EmitU32(sect, disp);
	}
}

bool FnCustomMulti(Symbol *fn)
{
	if (!fn)
		return false;
	FnRetInfo *info = FindFnRet(fn->GetName());
	if (!info)
		info = FindFnRetMatch(fn->GetName());
	return info && !info->platformAbi && info->rets.Size() > 1;
}

ehs::UInt_64 FnRetCount(Symbol *fn)
{
	if (!fn)
		return 1;
	FnRetInfo *info = FindFnRet(fn->GetName());
	if (!info)
		info = FindFnRetMatch(fn->GetName());
	if (!info || !info->rets.Size())
		return 1;
	return info->rets.Size();
}

ehs::UInt_32 AllocFrameSlots(ehs::UInt_64 slots)
{
	if (!g_fnStackSizePtr || !slots)
		return 0;
	ehs::UInt_32 &ss = *g_fnStackSizePtr;
	ss += (ehs::UInt_32)(slots * 8);
	while (ss % 8)
		++ss;
	return ss;
}

void EmitVirtualDispatchCall(Compiler *compiler, Section *text, bool sysv, bool classRet, ehs::SInt_32 vslot)
{
	ehs::UInt_32 disp = (ehs::UInt_32)vslot * 8;
	if (EmitIsAArch64())
	{
		ehs::UInt_8 thisReg = classRet ? 1 : 0;
		A64_EmitInsn(text, 0xF9400000u | ((ehs::UInt_32)thisReg << 5) | 16); // ldr x16, [this]
		ehs::UInt_32 imm12 = (ehs::UInt_32)vslot;
		A64_EmitInsn(text, 0xF9400000u | (imm12 << 10) | (16 << 5) | 16); // ldr x16, [x16, #slot]
		A64_EmitInsn(text, 0xD63F0200u); // blr x16
		(void)compiler;
		(void)sysv;
		return;
	}
	if (classRet)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, sysv ? 0xF0 : 0xD0); // mov rax, rsi/rdx
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, sysv ? 0xF8 : 0xC8); // mov rax, rdi/rcx
	}
	EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00); // mov rax, [rax]
	if (disp < 0x80)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x40); EmitU8(text, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x80); EmitU32(text, disp);
	}
	EmitU8(text, 0xFF); EmitU8(text, 0xD0); // call rax
}

bool ClassHasCopyCtor(Compiler *compiler, const ehs::Str_8 &className);
static bool ArgNeedsCopy(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals, Symbol *fn,
	const SymbolParam &param, const ehs::Vector<Token> &arg);
static bool EmitArgCopyToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &typeName, const ehs::Vector<Token> &arg);

/* Frame offset of the buffer for the results that did not fit in registers in the last call. 0 when they all did. */
static ehs::UInt_32 g_lastCallRetBuf = 0;

bool EmitFunctionCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	Symbol *fn, const ehs::Vector<ehs::Vector<Token>> &argsIn, ehs::SInt_32 vslot, bool hasReceiver)
{
	if (!fn)
		return false;
	if (fn->IsPure() && vslot < 0)
	{
		LangErr("Cannot call undefined Virt method '" + CallableShortName(fn->GetName()) + "'.");
		return false;
	}
	if (!CheckSymbolAccess(compiler, fn))
		return false;
	/* Arg codegen (string literals) calls AddSymbol, and ehs::Array::Push
	 * reallocates on every insert — Symbol* into globalSymbols dangles after that. */
	ehs::Str_8 fnName = fn->GetName();
	const bool customMulti = FnCustomMulti(fn);
	const ehs::UInt_64 retCount = customMulti ? FnRetCount(fn) : 1;
	(void)customMulti;
	const ehs::UInt_8 maxRet = MaxRetRegs();
	const ehs::UInt_64 overflow = (customMulti && retCount > maxRet) ? (retCount - maxRet) : 0;
	const bool classRet = FnReturnsClass(compiler, fn);
	const bool classRef = FnReturnsClassRef(compiler, fn);
	const bool takesThis = FunctionTakesThis(compiler, fn);
	ehs::Vector<ehs::Vector<Token>> callArgs = argsIn;
	if (takesThis)
	{
		if (!hasReceiver)
		{
			ehs::Str_8 owner = ClassOwnerOf(compiler, fnName);
			if (!owner.Size() || !g_stmtThisType.Size() || !ClassDerivesFrom(compiler, g_stmtThisType, owner))
			{
				LangErr("'" + fnName + "' needs an object.");
				return false;
			}
			ehs::Vector<Token> thisArg;
			thisArg.Push(Token(TokenT::IDENTIFIER, ehs::Str_8("this")));
			ehs::Vector<ehs::Vector<Token>> withThis;
			withThis.Push((ehs::Vector<Token> &&)thisArg);
			for (ehs::UInt_64 i = 0; i < callArgs.Size(); ++i)
				withThis.Push((ehs::Vector<Token> &&)callArgs[i]);
			callArgs = withThis;
		}
	}
	if (!CheckConstReceiverCall(compiler, locals, fn, callArgs))
		return false;
	{
		Symbol *sig = FindCallableByName(compiler, fnName);
		if (sig)
		{
			ehs::UInt_64 userBase = takesThis ? 1 : 0;
			while (callArgs.Size() < userBase + sig->GetParams().Size())
			{
				ehs::UInt_64 pi = callArgs.Size() - userBase;
				if (pi >= sig->GetParams().Size() || !sig->GetParams()[pi].hasDefault)
					break;
				ehs::Vector<Token> def;
				for (ehs::UInt_64 di = 0; di < sig->GetParams()[pi].defaultArg.Size(); ++di)
					def.Push(sig->GetParams()[pi].defaultArg[di]);
				callArgs.Push((ehs::Vector<Token> &&)def);
			}
		}
	}
	ehs::Str_8 classRetType = classRet ? fn->GetValueType() : ehs::Str_8();
	ehs::UInt_32 classRetSize = 8;
	if (classRet)
	{
		Symbol *cls = FindClassByName(compiler, classRetType);
		if (cls && cls->GetSize())
			classRetSize = (ehs::UInt_32)cls->GetSize();
	}
	ehs::UInt_32 retBufOff = 0;
	if (overflow)
	{
		retBufOff = AllocFrameSlots(overflow);
		if (!retBufOff)
			return false;
	}
	fn = nullptr;

	ehs::Vector<ehs::Vector<Token>> args = callArgs;
	ehs::Str_8 classDestName;
	ehs::UInt_32 classDestOff = 0;
	if (classRet)
	{
		if (!g_fnStackSizePtr)
			return false;
		ehs::UInt_32 &ss = *g_fnStackSizePtr;
		ss += classRetSize;
		while (classRetSize > 1 && ss % 8)
			++ss;
		classDestOff = ss;
		classDestName = ehs::Str_8("$cret") + ehs::Str_8::FromNum(g_classTempSeq++);
		LocalVar dest;
		dest.name = classDestName;
		dest.typeName = classRetType;
		dest.offset = classDestOff;
		dest.size = classRetSize;
		locals.Push((LocalVar &&)dest);
		if (!BeginClassTemp(compiler, text, locals, classDestName))
			return false;
		EmitZeroLocal(text, classDestOff, classRetSize);
	}

	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	ehs::UInt_8 maxRegArgs = MaxRegArgs(sysv);
	const ehs::UInt_64 n = args.Size() + (overflow ? 1 : 0) + (classRet ? 1 : 0);

	/* Evaluate every argument to a spill slot first so expression args cannot
	   clobber previously loaded argument registers. */
	ehs::UInt_32 spillBytes = (ehs::UInt_32)n * 8;
	if (spillBytes & 0xF)
		spillBytes += 8;
	if (!sysv)
	{
		/* Win64 needs 0x20 shadow; keep spill above it. */
		ehs::UInt_32 extra = 0;
		if (n > maxRegArgs)
			extra = (ehs::UInt_32)(n - maxRegArgs) * 8;
		ehs::UInt_32 winFrame = 0x20 + extra;
		if (winFrame & 0xF)
			winFrame += 8;
		if (spillBytes < winFrame)
			spillBytes = winFrame;
	}

	if (spillBytes)
		EmitSubRspImm32(text, spillBytes);

	ehs::UInt_64 slot = 0;
	if (classRet)
	{
		EmitLeaRaxLocal(text, classDestOff);
		EmitStoreRaxToRspDisp(text, 0);
		slot = 1;
	}
	for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
	{
		Symbol *sig = FindCallableByName(compiler, fnName);
		bool thisArg = false;
		bool paramPointer = false;
		bool paramPointeeConst = false;
		bool paramMove = false;
		bool paramRef = false;
		bool paramConstRef = false;
		bool haveParam = false;
		bool copyArg = false;
		ehs::Str_8 paramType;
		if (sig)
		{
			ehs::UInt_64 userIndex = i;
			if (takesThis && userIndex == 0)
				thisArg = true;
			else
			{
				ehs::UInt_64 pi = takesThis ? userIndex - 1 : userIndex;
				if (pi < sig->GetParams().Size())
				{
					haveParam = true;
					paramPointer = sig->GetParams()[pi].pointer;
					paramPointeeConst = sig->GetParams()[pi].pointeeConst;
					paramMove = sig->GetParams()[pi].move;
					paramRef = sig->GetParams()[pi].reference;
					paramConstRef = ParamIsConstRef(sig->GetParams()[pi]);
					paramType = sig->GetParams()[pi].typeName;
					copyArg = ArgNeedsCopy(compiler, lang, locals, sig, sig->GetParams()[pi], args[i]);
				}
			}
		}
		(void)paramMove;
		if (copyArg)
		{
			if (!EmitArgCopyToRax(compiler, text, lang, locals, paramType, args[i]))
				return false;
			EmitStoreRaxToRspDisp(text, (ehs::UInt_32)((slot + i) * 8));
			continue;
		}

		bool moved = args[i].Size() >= 2 && args[i][0].GetValue() == "Mv" &&
			args[i][1].GetType() == TokenT::IDENTIFIER;
		bool converted = false;
		bool classIdent = false;
		if (haveParam && !thisArg && args[i].Size())
		{
			/* A member object is passed by address, whatever form the parameter takes. */
			ehs::Array<Token> path(&args[i][0], args[i].Size());
			ehs::Str_8 memberClass;
			Symbol *want = FindClassByName(compiler, paramType);
			if (want && ClassMemberPath(compiler, locals, path, memberClass) &&
				ClassIsOrDerivesFrom(compiler, FindClassByName(compiler, memberClass), want))
			{
				if (((paramRef && !paramConstRef) || (paramPointer && !paramPointeeConst)) &&
					StorageIsConst(compiler, locals, path, false))
					return RejectConstArg(path);
				ehs::Str_8 bound;
				if (!BindClassMemberPath(compiler, text, lang, locals, path, bound, memberClass) ||
					!EmitObjectAddrToRax(compiler, text, locals, bound))
					return false;
				EmitStoreRaxToRspDisp(text, (ehs::UInt_32)((slot + i) * 8));
				continue;
			}
		}
		if (paramRef && !thisArg)
		{
			ehs::UInt_64 argAt = 0;
			if (args[i].Size() >= 2 && args[i][0].GetValue() == "Mv")
				argAt = 1;
			ehs::Array<Token> argExpr(args[i].Size() > argAt ? &args[i][argAt] : nullptr,
				args[i].Size() - argAt);
			/* A temporary is given away by nature, so 'Mv T &' takes it without a name. */
			if (paramConstRef || (paramMove && ExprBuildsObject(compiler, lang, locals, argExpr)))
			{
				ehs::Vector<Token> bare;
				for (ehs::UInt_64 t = 0; t < argExpr.Size(); ++t)
					bare.Push(argExpr[t]);
				if (!EmitConstRefArgToRax(compiler, text, lang, locals, paramType, bare))
					return false;
			}
			else if (StorageIsConst(compiler, locals, argExpr, !paramPointer))
				return RejectConstArg(argExpr);
			else if (!EmitLValueAddrToRax(compiler, text, lang, locals, argExpr))
			{
				LangErr("Reference argument must be an lvalue.");
				return false;
			}
			EmitStoreRaxToRspDisp(text, (ehs::UInt_32)((slot + i) * 8));
			continue;
		}
		if (args[i].Size() == 1 && args[i][0].GetType() == TokenT::IDENTIFIER)
		{
			if (args[i][0].GetValue() == "this")
				classIdent = true;
			else
			{
				LocalVar *al = FindLocal(locals, args[i][0].GetValue());
				if (al && (LocalIsClassObject(compiler, al) || LocalIsClassPointer(compiler, al)))
					classIdent = true;
				else if (!al)
					classIdent = true;
			}
		}
		if (moved)
		{
			if (!EmitObjectAddrToRax(compiler, text, locals, args[i][1].GetValue()))
				return false;
		}
		else if ((thisArg || (haveParam && FindClassByName(compiler, paramType))) && classIdent)
		{
			/* Global class objects are not locals until bound. Pass the object
			   address, including on the first use in this function. */
			if (!EmitObjectAddrToRax(compiler, text, locals, args[i][0].GetValue()) &&
				!EmitArgExprToRax(compiler, text, lang, locals, args[i]))
				return false;
		}
		else if (haveParam && !thisArg && !paramPointer && FindClassByName(compiler, paramType))
		{
			ehs::Array<Token> argExpr(args[i].Size() ? &args[i][0] : nullptr, args[i].Size());
			ehs::Str_8 yielded;
			Symbol *paramClass = FindClassByName(compiler, paramType);
			Symbol *argClass = nullptr;
			if (ExprYieldsClass(compiler, locals, argExpr, yielded))
				argClass = FindClassByName(compiler, yielded);
			if (argClass && paramClass && (argClass->GetName() == paramClass->GetName() ||
				ClassIsOrDerivesFrom(compiler, argClass, paramClass)))
			{
				if (args[i].Size() == 1 && args[i][0].GetType() == TokenT::IDENTIFIER)
				{
					if (!EmitObjectAddrToRax(compiler, text, locals, args[i][0].GetValue()))
						return false;
				}
				else if (!EmitArgExprToRax(compiler, text, lang, locals, args[i]))
					return false;
			}
			else
			{
				ehs::Vector<ehs::Vector<Token>> ctorArgs;
				ctorArgs.Push(args[i]);
				if (SelectConvertingCtor(compiler, lang, locals, paramType, args[i]))
				{
					if (!CompileClassCtorToRax(compiler, text, lang, locals, paramType, ctorArgs))
						return false;
					converted = true;
				}
				else
				{
					if (!TryConvertExprTo(compiler, text, lang, locals, argExpr, paramType, paramPointer, false, converted,
						paramPointeeConst))
						return false;
					if (!converted && !EmitArgExprToRax(compiler, text, lang, locals, args[i]))
						return false;
				}
			}
		}
		else
		{
			ehs::Array<Token> argExpr(args[i].Size() ? &args[i][0] : nullptr, args[i].Size());
			if (haveParam && !thisArg &&
				!TryConvertExprTo(compiler, text, lang, locals, argExpr, paramType, paramPointer, false, converted,
					paramPointeeConst))
				return false;
			if (!converted && !EmitArgExprToRax(compiler, text, lang, locals, args[i]))
				return false;
		}

		if (haveParam && !paramPointer && !moved && !converted)
		{
			ehs::Array<Token> argExpr(args[i].Size() ? &args[i][0] : nullptr, args[i].Size());
			ConvertRaxFromExpr(compiler, text, lang, locals, argExpr, paramType);
		}
		EmitStoreRaxToRspDisp(text, (ehs::UInt_32)((slot + i) * 8));
	}
	if (overflow)
	{
		EmitLeaRaxLocal(text, retBufOff);
		EmitStoreRaxToRspDisp(text, (ehs::UInt_32)((slot + args.Size()) * 8));
	}

	for (ehs::UInt_8 i = 0; i < n && i < maxRegArgs; ++i)
		EmitLoadRspDispToArg(text, sysv, i, (ehs::UInt_32)(i * 8));

	if (!sysv)
	{
		for (ehs::UInt_8 i = maxRegArgs; i < n; ++i)
		{
			/* Copy into Win64 stack-arg slots past the 0x20 shadow home area. */
			ehs::UInt_32 src = (ehs::UInt_32)(i * 8);
			ehs::UInt_32 dst = 0x20 + (ehs::UInt_32)(i - maxRegArgs) * 8;
			if (src != dst)
			{
				EmitLoadRspDispToRax(text, src);
				EmitStoreRaxToRspDisp(text, dst);
			}
		}
	}
	else if (n > maxRegArgs)
	{
		/* Drop register-arg spill slots so stack args sit at [rsp+0] for SysV/AAPCS. */
		ehs::UInt_32 drop = (ehs::UInt_32)maxRegArgs * 8;
		EmitAddRspImm32(text, drop);
		spillBytes -= drop;
	}

	if (vslot >= 0)
		EmitVirtualDispatchCall(compiler, text, sysv, classRet, vslot);
	else if (g_indirectCallOff)
	{
		if (EmitIsAArch64())
		{
			A64_EmitInsn(text, 0xF81F0FE0u); /* str x0, [sp, #-16]! */
			A64_EmitLoadLocalZx(text, g_indirectCallOff, 8);
			A64_EmitMovXnXm(text, 16, 0);
			A64_EmitInsn(text, 0xF84107E0u); /* ldr x0, [sp], #16 */
			A64_EmitInsn(text, 0xD63F0200u); /* blr x16 */
		}
		else
		{
			EmitLoadLocalRax64(text, g_indirectCallOff);
			EmitU8(text, 0xFF);
			EmitU8(text, 0xD0); /* call rax */
		}
	}
	else
	{
		ehs::UInt_64 callAt = text->Size();
		EmitCallRel32(text, 0);
		compiler->AddReloc({EmitCallRelocOffset(callAt), (ehs::Str_8 &&)fnName, RelocType::CALL_REL32});
	}

	if (spillBytes)
		EmitAddRspImm32(text, spillBytes);
	if (classRet)
	{
		MarkClassTempLive(text, locals, classDestName);
		EmitLeaRaxLocal(text, classDestOff);
	}
	g_valueTemp = classDestName;
	g_lastCallClassRef = classRef;
	g_lastCallRetBuf = retBufOff;
	return true;
}

ehs::Str_8 StripOverloadSuffix(const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
		if (name[i] == '#')
			return ehs::Str_8(&name[0], i);
	return name;
}

ehs::Str_8 ClassOwnerOf(Compiler *compiler, const ehs::Str_8 &fullName)
{
	ehs::Str_8 bare = StripOverloadSuffix(fullName);
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < bare.Size(); ++i)
		if (bare[i] == '.')
			cut = i;
	if (!cut)
		return {};
	ehs::Str_8 owner(&bare[0], cut);
	Symbol *cls = FindClassByName(compiler, owner);
	return cls ? cls->GetName() : ehs::Str_8();
}

bool FunctionTakesThis(Compiler *compiler, Symbol *fn)
{
	if (!fn)
		return false;
	if (fn->IsStatic())
		return false;
	if (fn->GetType() == SymbolType::CONSTRUCTOR || fn->GetType() == SymbolType::DESTRUCTOR ||
		fn->GetType() == SymbolType::METHOD)
		return true;
	return ClassOwnerOf(compiler, fn->GetName()).Size() != 0;
}

bool FnReturnsClass(Compiler *compiler, Symbol *fn)
{
	/* A platform function, or one from an older library, never takes the address of a result object. */
	if (!fn || (fn->IsExternal() && fn->GetReturnKind() == ReturnKind::UNKNOWN))
		return false;
	FnRetInfo *info = FindFnRet(fn->GetName());
	if (!info)
		info = FindFnRetMatch(fn->GetName());
	if (info && info->rets.Size() && (info->rets[0].pointer || info->rets[0].reference))
		return false;
	ehs::Str_8 t = fn->GetValueType();
	return t.Size() && FindClassByName(compiler, t);
}

/* The result names an object that exists already. */
bool FnReturnsClassRef(Compiler *compiler, Symbol *fn)
{
	FnRetInfo *info = fn ? FindFnRet(fn->GetName()) : nullptr;
	if (fn && !info)
		info = FindFnRetMatch(fn->GetName());
	return info && info->rets.Size() == 1 && info->rets[0].reference && fn->GetValueType().Size() &&
		FindClassByName(compiler, fn->GetValueType());
}

bool FnYieldsClass(Compiler *compiler, Symbol *fn)
{
	return FnReturnsClass(compiler, fn) || FnReturnsClassRef(compiler, fn);
}

Symbol *FindCallableByName(Compiler *compiler, const ehs::Str_8 &name)
{
	Symbol *exact = compiler->GetSymbol(SymbolType::FUNCTION, name);
	if (!exact)
		exact = compiler->GetSymbol(SymbolType::METHOD, name);
	if (!exact)
		exact = compiler->GetSymbol(SymbolType::CONSTRUCTOR, name);
	if (!exact)
		exact = compiler->GetSymbol(SymbolType::DESTRUCTOR, name);
	if (exact)
		return exact;

	ehs::Str_8 shortName = name;
	{
		ehs::UInt_64 cut = 0;
		ehs::UInt_64 end = name.Size();
		for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
		{
			if (name[i] == '#')
			{
				end = i;
				break;
			}
		}
		for (ehs::UInt_64 i = 0; i < end; ++i)
			if (name[i] == '.' || name[i] == ':')
				cut = i + 1;
		if (cut)
			shortName = ehs::Str_8(&name[cut], end - cut);
		else if (end != name.Size())
			shortName = ehs::Str_8(&name[0], end);
	}
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	const SymbolType types[4] = {
		SymbolType::FUNCTION, SymbolType::METHOD, SymbolType::CONSTRUCTOR, SymbolType::DESTRUCTOR
	};
	for (ehs::UInt_64 t = 0; t < 4; ++t)
	{
		ehs::Array<ehs::UInt_32> ids;
		compiler->CollectByShortName(types[t], shortName, ids);
		for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
		{
			Symbol *sym = &(*symbols)[ids[i]];
			const ehs::Str_8 &full = sym->GetName();
			if (SymbolNameMatches(full, name) || SymbolNameMatches(StripOverloadSuffix(full), name))
				return sym;
		}
	}
	return nullptr;
}

ehs::Str_8 CallableShortName(const ehs::Str_8 &full)
{
	ehs::Str_8 bare = StripOverloadSuffix(full);
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < bare.Size(); ++i)
		if (bare[i] == '.' || bare[i] == ':')
			cut = i + 1;
	if (!cut)
		return bare;
	return ehs::Str_8(&bare[cut], bare.Size() - cut);
}

Symbol *FindClassMethodInType(Compiler *compiler, const ehs::Str_8 &owner, const ehs::Str_8 &method)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Array<ehs::UInt_32> methodIds;
	ehs::Array<ehs::UInt_32> fnIds;
	compiler->CollectByShortName(SymbolType::METHOD, method, methodIds);
	compiler->CollectByShortName(SymbolType::FUNCTION, method, fnIds);
	ehs::UInt_32 best = 0xFFFFFFFFu;
	Symbol *found = nullptr;
	for (ehs::UInt_64 i = 0; i < methodIds.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[methodIds[i]];
		if (ClassOwnerOf(compiler, sym->GetName()) != owner)
			continue;
		if (CallableShortName(sym->GetName()) == method && methodIds[i] < best)
		{
			best = methodIds[i];
			found = sym;
		}
	}
	for (ehs::UInt_64 i = 0; i < fnIds.Size(); ++i)
	{
		Symbol *sym = &(*symbols)[fnIds[i]];
		if (ClassOwnerOf(compiler, sym->GetName()) != owner)
			continue;
		if (CallableShortName(sym->GetName()) == method && fnIds[i] < best)
		{
			best = fnIds[i];
			found = sym;
		}
	}
	return found;
}

Symbol *FindClassMethod(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &method)
{
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	for (ehs::UInt_64 guard = 0; guard < 64; ++guard)
	{
		Symbol *found = FindClassMethodInType(compiler, owner, method);
		if (found)
			return found;
		ehs::Vector<ehs::Str_8> *extras = FindExtraParents(owner);
		if (extras)
		{
			for (ehs::UInt_64 i = 0; i < extras->Size(); ++i)
			{
				Symbol *foundExtra = FindClassMethod(compiler, (*extras)[i], method);
				if (foundExtra)
					return foundExtra;
			}
		}
		Symbol *current = FindClassByName(compiler, owner);
		if (!current || !current->GetParentName().Size())
			break;
		Symbol *parent = FindClassByName(compiler, current->GetParentName());
		if (!parent)
			break;
		owner = parent->GetName();
	}
	return nullptr;
}

bool OperatorParamIsMove(Symbol *sym)
{
	return sym && sym->GetParams().Size() && sym->GetParams()[0].move;
}

/* The move '=' of className itself. */
static Symbol *FindMoveAssign(Compiler *compiler, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	Symbol *op = cls ? FindClassOperatorInType(compiler, cls->GetName(), ehs::Str_8("="), true) : nullptr;
	Symbol *param = op ? FindClassByName(compiler, op->GetParams()[0].typeName) : nullptr;
	return param && param->GetName() == cls->GetName() ? op : nullptr;
}

/* The operator of className or of its bases that takes arg. fits is false when none does. The first operator of that
   name is returned then, so that the call reports what is wrong with the argument. */
static Symbol *ClassOperatorFor(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Str_8 &op, const ehs::Array<Token> &arg, bool *fits)
{
	if (fits)
		*fits = false;
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls || !arg.Size())
		return nullptr;
	const ehs::Str_8 owner = cls->GetName();
	ehs::Vector<ehs::UInt_32> found;
	const SymbolType types[2] = {SymbolType::METHOD, SymbolType::FUNCTION};
	for (ehs::UInt_64 t = 0; t < 2; ++t)
	{
		ehs::Array<ehs::UInt_32> ids;
		compiler->CollectByShortName(types[t], op, ids);
		for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
		{
			const ehs::Str_8 symOwner = ClassOwnerOf(compiler, (*compiler->GetSymbols())[ids[i]].GetName());
			if (symOwner.Size() && (symOwner == owner ||
				ClassIsOrDerivesFrom(compiler, cls, FindClassByName(compiler, symOwner))))
				found.Push(ids[i]);
		}
	}
	/* The first declaration wins a tie. */
	for (ehs::UInt_64 i = 1; i < found.Size(); ++i)
		for (ehs::UInt_64 k = i; k > 0 && found[k] < found[k - 1]; --k)
		{
			const ehs::UInt_32 swap = found[k];
			found[k] = found[k - 1];
			found[k - 1] = swap;
		}
	if (!found.Size())
		return nullptr;
	if (found.Size() == 1 && !fits)
	{
		Symbol *only = &(*compiler->GetSymbols())[found[0]];
		return only->GetParams().Size() && NumberForPointer(compiler, lang, locals, only->GetParams()[0], arg) ?
			nullptr : only;
	}

	if (!lang)
		lang = g_pathLang;
	const bool named = arg[0].GetValue() == "Mv";
	const bool given = named || ExprBuildsObject(compiler, lang, locals, arg);
	ehs::Vector<Token> value;
	for (ehs::UInt_64 i = named ? 1 : 0; i < arg.Size(); ++i)
		value.Push(arg[i]);
	Symbol *best = nullptr;
	ehs::SInt_32 bestScore = -1;
	for (ehs::UInt_64 i = 0; i < found.Size(); ++i)
	{
		Symbol *sym = &(*compiler->GetSymbols())[found[i]];
		if (!sym->GetParams().Size() || !ParamListAcceptsArgCount(sym->GetParams(), 1) ||
			(sym->GetParams()[0].move && !given) || MethodHiddenByDerived(compiler, owner, sym, op))
			continue;
		const ehs::SInt_32 score = ScoreCtorArg(compiler, lang, locals, sym->GetParams()[0], value);
		if (score < 0 || score < bestScore)
			continue;
		if (score == bestScore)
		{
			const ehs::Str_8 bestOwner = ClassOwnerOf(compiler, best->GetName());
			const ehs::Str_8 symOwner = ClassOwnerOf(compiler, sym->GetName());
			const bool closer = symOwner != bestOwner && ClassDerivesFrom(compiler, symOwner, bestOwner);
			const bool moves = symOwner == bestOwner && sym->GetParams()[0].move && !best->GetParams()[0].move;
			if (!closer && !moves)
				continue;
		}
		best = sym;
		bestScore = score;
	}
	if (best && fits)
		*fits = true;
	if (best)
		return best;
	Symbol *other = FindClassOperator(compiler, owner, op, false);
	if (other && other->GetParams().Size() && NumberForPointer(compiler, lang, locals, other->GetParams()[0], arg))
		return nullptr;
	return other;
}

Symbol *FindClassOperatorInType(Compiler *compiler, const ehs::Str_8 &owner, const ehs::Str_8 &op, bool wantMove)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Array<ehs::UInt_32> methodIds;
	ehs::Array<ehs::UInt_32> fnIds;
	compiler->CollectByShortName(SymbolType::METHOD, op, methodIds);
	compiler->CollectByShortName(SymbolType::FUNCTION, op, fnIds);
	Symbol *fallback = nullptr;
	ehs::UInt_32 bestFallback = 0xFFFFFFFFu;
	for (ehs::UInt_64 pass = 0; pass < 2; ++pass)
	{
		const ehs::Array<ehs::UInt_32> &ids = pass ? fnIds : methodIds;
		for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
		{
			Symbol *sym = &(*symbols)[ids[i]];
			if (ClassOwnerOf(compiler, sym->GetName()) != owner)
				continue;
			if (CallableShortName(sym->GetName()) != op)
				continue;
			if (OperatorParamIsMove(sym) == wantMove)
				return sym;
			if (!fallback || ids[i] < bestFallback)
			{
				fallback = sym;
				bestFallback = ids[i];
			}
		}
	}
	return wantMove ? nullptr : fallback;
}

Symbol *FindClassOperator(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &op, bool wantMove)
{
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	for (ehs::UInt_64 guard = 0; guard < 64; ++guard)
	{
		Symbol *found = FindClassOperatorInType(compiler, owner, op, wantMove);
		if (found)
			return found;
		ehs::Vector<ehs::Str_8> *extras = FindExtraParents(owner);
		if (extras)
		{
			for (ehs::UInt_64 i = 0; i < extras->Size(); ++i)
			{
				Symbol *foundExtra = FindClassOperator(compiler, (*extras)[i], op, wantMove);
				if (foundExtra)
					return foundExtra;
			}
		}
		Symbol *current = FindClassByName(compiler, owner);
		if (!current || !current->GetParentName().Size())
			break;
		Symbol *parent = FindClassByName(compiler, current->GetParentName());
		if (!parent)
			break;
		owner = parent->GetName();
	}
	return nullptr;
}

bool CtorIsMove(Symbol *sym)
{
	return sym && sym->GetParams().Size() && sym->GetParams()[0].move;
}

bool CtorIsCopy(Compiler *compiler, Symbol *sym)
{
	if (!sym || CtorIsMove(sym) || sym->GetParams().Size() != 1)
		return false;
	/* Type(Const Type &src). Type(Type *parent) and Type(Const Other &src) build a new object. */
	const SymbolParam &p = sym->GetParams()[0];
	return !p.pointer && CtorBelongsToClass(compiler, sym, p.typeName);
}

static bool UnwrapScoreParens(ehs::Array<Token> &expr)
{
	if (expr.Size() < 2 || expr[0].GetValue() != "(" || expr[expr.Size() - 1].GetValue() != ")")
		return false;
	ehs::SInt_32 depth = 0;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		if (expr[i].GetValue() == "(")
			++depth;
		else if (expr[i].GetValue() == ")")
		{
			--depth;
			if (depth == 0 && i + 1 != expr.Size())
				return false;
		}
	}
	if (depth != 0)
		return false;
	expr = ehs::Array<Token>(&expr[1], expr.Size() - 2);
	return true;
}

static bool ScoreNameIsPointer(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name,
	ehs::Str_8 *typeOut)
{
	LocalVar *al = FindLocal(locals, name);
	if (al && al->typeName.Size())
	{
		if (typeOut)
			*typeOut = al->typeName;
		if (FindClassByName(compiler, al->typeName))
			return false;
		return al->isPtr || TypeNameIsArray(al->typeName);
	}
	Symbol *global = FindGlobalVariable(compiler, name);
	if (global && global->GetValueType().Size())
	{
		if (typeOut)
			*typeOut = global->GetValueType();
		return GlobalIsPointer(global) || TypeNameIsArray(global->GetValueType());
	}
	return false;
}

static bool ExprLooksPointer(Compiler *compiler, ehs::Vector<LocalVar> &locals, ehs::Array<Token> expr,
	ehs::Str_8 *typeOut)
{
	while (UnwrapScoreParens(expr))
	{
	}
	if (!expr.Size())
		return false;
	if (expr.Size() == 1 && (expr[0].GetType() == TokenT::STRING || expr[0].GetValue() == "Null"))
	{
		if (typeOut && expr[0].GetType() == TokenT::STRING)
			*typeOut = ehs::Str_8("Char_8");
		return true;
	}
	PathType path;
	if (expr.Size() > 1 && expr[0].GetValue() == "&" && IsUnaryExpr(expr))
	{
		if (typeOut && PathTypeOf(compiler, nullptr, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1), path))
			*typeOut = path.typeName;
		else if (typeOut && expr.Size() == 2)
		{
			LocalVar *local = FindLocal(locals, expr[1].GetValue());
			Symbol *global = local ? nullptr : FindGlobalVariable(compiler, expr[1].GetValue());
			*typeOut = local ? local->typeName : global ? global->GetValueType() : ehs::Str_8();
		}
		return true;
	}
	{
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(g_pathLang, expr, target, inc, post))
			expr = target;
	}
	if (PathTypeOf(compiler, nullptr, locals, expr, path) && (path.general || path.kind != PathKind::VALUE))
	{
		if (path.kind == PathKind::VALUE)
			return false;
		if (typeOut)
			*typeOut = path.typeName;
		return true;
	}
	if (expr[0].GetType() == TokenT::IDENTIFIER)
	{
		bool memberOrIndex = expr.Size() >= 2 &&
			(expr[1].GetValue() == "." || expr[1].GetValue() == "->" ||
			 expr[1].GetValue() == "[" || expr[1].GetValue() == "(");
		if (!memberOrIndex && ScoreNameIsPointer(compiler, locals, expr[0].GetValue(), typeOut))
			return true;
	}

	ehs::Str_8 callName;
	ehs::UInt_64 open = 0;
	if (ParseCallName(compiler, expr, 0, callName, open))
	{
		ehs::UInt_64 close = 0;
		if (MatchCallParens(expr, open, close) && close + 1 == expr.Size())
		{
			Symbol *fn = CalledOverload(compiler, nullptr, locals, expr, open,
				FindFunctionByCallName(compiler, callName), callName, {});
			if (fn)
			{
				FnRetInfo *info = FindFnRet(fn->GetName());
				if (!info)
					info = FindFnRetMatch(fn->GetName());
				if (info && info->rets.Size() && info->rets[0].pointer)
				{
					if (typeOut)
						*typeOut = info->rets[0].typeName;
					return true;
				}
			}
		}
	}

	ehs::Array<Token> lhs;
	ehs::Array<Token> rhs;
	ehs::Str_8 op;
	if (SplitBinaryExpr(expr, lhs, rhs, op) && (op == "+" || op == "-"))
	{
		if (ExprLooksPointer(compiler, locals, lhs, typeOut))
			return true;
		return ExprLooksPointer(compiler, locals, rhs, typeOut);
	}
	return false;
}

static bool CallableInActiveScope(const ehs::Str_8 &full)
{
	ehs::Str_8 bare = StripOverloadSuffix(full);
	if (NameInScope(bare, g_activeFnScope))
		return true;
	ehs::Str_8 swapped = SwapScopeSep(bare);
	return swapped != bare && NameInScope(swapped, g_activeFnScope);
}

bool ExprYieldsClass(Compiler *compiler, ehs::Vector<LocalVar> &locals, ehs::Array<Token> expr,
	ehs::Str_8 &className)
{
	className = {};
	while (UnwrapScoreParens(expr))
	{
	}
	if (!expr.Size())
		return false;

	PathType path;
	if (GeneralPath(compiler, nullptr, locals, expr, path))
	{
		if (path.kind != PathKind::VALUE || !FindClassByName(compiler, path.typeName))
			return false;
		className = path.typeName;
		return true;
	}
	if (PathTypeOf(compiler, nullptr, locals, expr, path) && path.built)
	{
		className = path.typeName;
		return FindClassByName(compiler, className) != nullptr;
	}

	ehs::Str_8 objName;
	if (ClassConvSource(compiler, locals, expr, objName, className) && FindClassByName(compiler, className))
		return true;
	if (ClassMemberPath(compiler, locals, expr, className))
		return true;

	{
		ehs::Str_8 fieldType;
		if (ClassIndexFieldName(compiler, locals, expr, fieldType) && FindClassByName(compiler, fieldType))
		{
			className = fieldType;
			return true;
		}
	}

	if (expr.Size() >= 4 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "[" &&
		IndexEndsExpr(expr, 1))
	{
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		if (LocalIsClassArray(compiler, local))
		{
			if (TypeNameIsArray(local->typeName) && local->typeName != "[]")
				className = ehs::Str_8(&local->typeName[0], local->typeName.Size() - 2);
			else
				className = local->typeName;
			return true;
		}
		if (g_stmtThisType.Size())
		{
			Symbol *member = FindMember(compiler, g_stmtThisType, expr[0].GetValue());
			if (member && FindClassByName(compiler, member->GetValueType()))
			{
				className = member->GetValueType();
				return true;
			}
		}
	}

	if (expr.Size() >= 6 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == "[" &&
		IndexEndsExpr(expr, 3))
	{
		ehs::Str_8 owner = g_stmtThisType;
		if (expr[0].GetValue() != "this")
		{
			LocalVar *obj = FindLocal(locals, expr[0].GetValue());
			if (obj)
				owner = obj->typeName;
			else
			{
				Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
				if (global)
					owner = global->GetValueType();
			}
		}
		if (owner.Size())
		{
			Symbol *member = FindMember(compiler, owner, expr[2].GetValue());
			if (member && FindClassByName(compiler, member->GetValueType()))
			{
				className = member->GetValueType();
				return true;
			}
		}
	}

	ehs::Array<Token> cond, thenE, elseE;
	if (SplitTernaryExpr(expr, cond, thenE, elseE))
	{
		ehs::Str_8 other;
		return ExprYieldsClass(compiler, locals, thenE, className) &&
			ExprYieldsClass(compiler, locals, elseE, other) &&
			FindClassByName(compiler, className) == FindClassByName(compiler, other);
	}

	ehs::Array<Token> lhs;
	ehs::Array<Token> rhs;
	ehs::Str_8 op;
	if (SplitBinaryExpr(expr, lhs, rhs, op))
	{
		/* Evaluate the left side once. Twice per level is exponential in a long a || b || c chain. */
		ehs::Str_8 lhsClass;
		const bool lhsYields = ExprYieldsClass(compiler, locals, lhs, lhsClass);
		if (lhsYields)
		{
			bool fits = false;
			Symbol *method = ClassOperatorFor(compiler, g_pathLang, locals, lhsClass, op, rhs, &fits);
			if (method && !fits && FindFreeOperatorFor(compiler, locals, lhs, rhs, op, &lhsClass))
				method = nullptr;
			if (method && FnYieldsClass(compiler, method))
			{
				className = method->GetValueType();
				return className.Size() && FindClassByName(compiler, className);
			}
		}
		Symbol *freeOp = FindFreeOperatorFor(compiler, locals, lhs, rhs, op, lhsYields ? &lhsClass : nullptr,
			!lhsYields && lhs.Size() > 1);
		if (freeOp && FnYieldsClass(compiler, freeOp))
		{
			className = freeOp->GetValueType();
			return className.Size() && FindClassByName(compiler, className);
		}
	}

	/* object.Method(...) */
	ehs::UInt_64 methodClose = 0;
	if (expr.Size() >= 5 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == "(" &&
		MatchCallParens(expr, 3, methodClose) && methodClose + 1 == expr.Size())
	{
		ehs::Str_8 owner = g_stmtThisType;
		if (expr[0].GetValue() != "this")
		{
			LocalVar *obj = FindLocal(locals, expr[0].GetValue());
			Symbol *global = obj ? nullptr : FindGlobalVariable(compiler, expr[0].GetValue());
			owner = obj ? obj->typeName : (global ? global->GetValueType() : ehs::Str_8());
		}
		Symbol *method = owner.Size() && FindClassByName(compiler, owner) ?
			FindClassMethod(compiler, owner, expr[2].GetValue()) : nullptr;
		if (method && FnYieldsClass(compiler, method))
		{
			className = method->GetValueType();
			return true;
		}
	}

	ehs::Str_8 callName;
	ehs::UInt_64 open = 0;
	if (ParseCallName(compiler, expr, 0, callName, open))
	{
		ehs::UInt_64 close = 0;
		if (MatchCallParens(expr, open, close) && close + 1 == expr.Size())
		{
			Symbol *fn = FindFunctionByCallName(compiler, callName);
			if (fn && FnYieldsClass(compiler, fn))
			{
				className = fn->GetValueType();
				return className.Size() && FindClassByName(compiler, className);
			}
			Symbol *cls = fn ? nullptr : FindClassByName(compiler, callName);
			if (cls)
			{
				className = cls->GetName();
				return true;
			}
		}
	}

	/* o.inner.Method(...), items[i].Method(...), Make().Method(...) */
	if (expr[expr.Size() - 1].GetValue() == ")" && PathTypeOf(compiler, nullptr, locals, expr, path) &&
		path.kind == PathKind::VALUE && FindClassByName(compiler, path.typeName))
	{
		className = path.typeName;
		return true;
	}
	return false;
}

static bool g_ctorConvertScore = false;

ehs::SInt_32 ScoreCtorArg(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const SymbolParam &param, const ehs::Vector<Token> &argToks)
{
	if (!argToks.Size())
		return -1;
	if (param.pointer && !param.pointeeConst && ArgExprPointeeConst(compiler, locals, argToks))
		return -1;

	ehs::Array<Token> expr(&argToks[0], argToks.Size());
	{
		/* n++ has the type of n. */
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(lang, expr, target, inc, post))
			expr = target;
	}
	ehs::Str_8 argType;
	bool argPtr = false;
	bool argKnown = false;
	bool argClass = false;
	bool argString = false;
	bool argInt = false;

	ehs::Str_8 lvalueType;
	if (expr.Size() > 1 && LValueTypeName(compiler, locals, expr, lvalueType) &&
		FindClassByName(compiler, lvalueType))
	{
		argType = lvalueType;
		argClass = true;
		argKnown = true;
	}
	else if (ExprYieldsClass(compiler, locals, expr, argType))
	{
		argClass = true;
		argKnown = true;
		argPtr = false;
		if (expr.Size() == 1 && expr[0].GetType() == TokenT::IDENTIFIER)
		{
			LocalVar *al = FindLocal(locals, expr[0].GetValue());
			if (al)
				argPtr = al->isPtr || TypeNameIsArray(al->typeName);
		}
	}
	else if (expr.Size() == 1)
	{
		if (expr[0].GetType() == TokenT::NUMBER || expr[0].GetType() == TokenT::CHARACTER)
		{
			argType = expr[0].GetType() == TokenT::CHARACTER ? ehs::Str_8("Char_8") : ehs::Str_8("UInt_64");
			argKnown = true;
			argInt = true;
		}
		else if (expr[0].GetType() == TokenT::STRING)
		{
			argType = ehs::Str_8("Char_8");
			argPtr = true;
			argKnown = true;
			argString = true;
		}
		else if (expr[0].GetValue() == "Null")
		{
			argPtr = true;
			argKnown = true;
		}
		else if (expr[0].GetType() == TokenT::IDENTIFIER)
		{
			LocalVar *al = FindLocal(locals, expr[0].GetValue());
			if (al && al->typeName.Size())
			{
				argType = al->typeName;
				argPtr = al->isPtr || TypeNameIsArray(al->typeName);
				argClass = FindClassByName(compiler, al->typeName) != nullptr;
				argKnown = true;
				argInt = !argPtr && !argClass && lang && lang->GetPrimitive(argType);
			}
			else
			{
				Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
				if (global && global->GetValueType().Size())
				{
					argType = global->GetValueType();
					argPtr = GlobalIsPointer(global) || TypeNameIsArray(argType);
					argClass = FindClassByName(compiler, argType) != nullptr;
					argKnown = true;
					argInt = !argPtr && !argClass && lang && lang->GetPrimitive(argType);
				}
			}
		}
	}
	else
	{
		ExprVal v = InferExprVal(compiler, lang, locals, expr);
		argKnown = true;
		argInt = v.floatW == 0;
		argType = v.floatW ? ehs::Str_8("Float_64") : (v.uns ? ehs::Str_8("UInt_64") : ehs::Str_8("SInt_64"));
		if (v.enumType)
			argType = v.enumType->GetName();
		if (expr[0].GetType() == TokenT::IDENTIFIER && expr.Size() >= 2 &&
			(expr[1].GetValue() == "." || expr[1].GetValue() == "->" || expr[1].GetValue() == "["))
		{
			LocalVar *al = FindLocal(locals, expr[0].GetValue());
			if (al && al->isPtr && expr[1].GetValue() == "[")
			{
				argType = IndexedTypeName(al->typeName);
				argPtr = false;
				argInt = lang && lang->GetPrimitive(argType);
			}
		}
		ehs::Str_8 ptrType;
		if (ExprLooksPointer(compiler, locals, expr, &ptrType))
		{
			argPtr = true;
			argKnown = true;
			argInt = false;
			if (ptrType.Size())
				argType = ptrType;
			argClass = FindClassByName(compiler, argType) != nullptr;
		}
	}

	Symbol *paramClass = FindClassByName(compiler, param.typeName);
	if (paramClass)
	{
		if (param.pointer && argPtr && !argType.Size())
			return 3;
		if (argKnown && argClass)
		{
			Symbol *argCls = FindClassByName(compiler, argType);
			if (argCls && (argCls->GetName() == paramClass->GetName() ||
				ClassIsOrDerivesFrom(compiler, argCls, paramClass)))
			{
				if (param.pointer && !argPtr)
					return 2;
				if (!param.pointer && argPtr)
					return 2;
				return 3;
			}
			return -1;
		}
		if ((!param.pointer && !param.reference && !param.move) || ParamIsConstRef(param))
		{
			if (g_ctorConvertScore)
				return argKnown ? -1 : 0;
			if (SelectConvertingCtor(compiler, lang, locals, paramClass->GetName(), argToks))
				return 2;
		}
		if (argKnown)
			return -1;
		return 0;
	}

	if (param.pointer)
	{
		if (!argKnown)
			return 0;
		if (argClass)
		{
			Symbol *pcls = FindClassByName(compiler, param.typeName);
			Symbol *acls = FindClassByName(compiler, argType);
			if (pcls && acls && (acls->GetName() == pcls->GetName() ||
				ClassIsOrDerivesFrom(compiler, acls, pcls)))
				return argPtr ? 3 : 2;
		}
		if (argPtr)
		{
			if (!argType.Size() || argType == param.typeName || (argString && param.typeName == "Char_8"))
				return 3;
			if (TypeNameIsArray(argType))
			{
				ehs::Str_8 elem = argType == "[]" ? ehs::Str_8("Char_8") :
					ehs::Str_8(&argType[0], argType.Size() - 2);
				if (elem == param.typeName)
					return 3;
			}
			if (argType == "*" && param.typeName == "Char_8")
				return 3;
			if (argClass)
				return -1;
			return 1;
		}
		if (argClass && FindClassConversion(compiler, argType, param.typeName, true, param.pointeeConst))
			return 1;
		return -1;
	}

	if (!argKnown)
		return 0;
	if (argPtr || argClass)
		return -1;
	/* An enum fits its own type best, then the integer that stores it. */
	const Primitive *argEnum = EnumOf(lang, argType);
	if (argEnum)
	{
		if (argType == param.typeName)
			return 4;
		const ehs::Str_8 sign = argEnum->GetSignedness() == Signedness::SIGNED ? "SInt_" : "UInt_";
		if (param.typeName == sign + ehs::Str_8::FromNum((ehs::UInt_32)argEnum->GetByteDepth() * 8))
			return 3;
	}
	if (argType == param.typeName)
		return 3;
	if (argInt && lang && lang->GetPrimitive(param.typeName) && !TypeIsFloat(param.typeName))
		return 2;
	if (TypeIsFloat(param.typeName) && argType.Size() && TypeIsFloat(argType))
		return 2;
	return 1;
}

ehs::Str_8 SelectConstructorName(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<ehs::Vector<Token>> &args)
{
	bool wantMove = args.Size() == 1 && args[0].Size() &&
		args[0][0].GetValue() == "Mv";
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	Symbol *countMatch = nullptr;
	Symbol *bestMatch = nullptr;
	ehs::SInt_32 bestScore = -1;
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::CONSTRUCTOR)
			continue;
		if (!CtorBelongsToClass(compiler, sym, className))
			continue;
		if (wantMove)
		{
			if (CtorIsMove(sym))
				return sym->GetName();
			continue;
		}
		if (CtorIsMove(sym))
			continue;
		if (!ParamListAcceptsArgCount(sym->GetParams(), args.Size()))
		{
			if (!countMatch)
				countMatch = sym;
			continue;
		}
		ehs::SInt_32 score = 0;
		bool mismatch = false;
		/* A copy constructor must not convert its argument: that would build the class from itself. */
		const bool outerConvert = g_ctorConvertScore;
		if (CtorIsCopy(compiler, sym) &&
			FindClassByName(compiler, sym->GetParams()[0].typeName)->GetName() == owner)
			g_ctorConvertScore = true;
		for (ehs::UInt_64 ai = 0; ai < args.Size(); ++ai)
		{
			ehs::SInt_32 argScore = ScoreCtorArg(compiler, lang, locals, sym->GetParams()[ai], args[ai]);
			if (argScore < 0)
			{
				mismatch = true;
				break;
			}
			score += argScore;
		}
		g_ctorConvertScore = outerConvert;
		if (mismatch)
			continue;
		if (!countMatch)
			countMatch = sym;
		if (score > bestScore)
		{
			bestScore = score;
			bestMatch = sym;
		}
	}
	if (bestMatch)
		return bestMatch->GetName();
	if (!wantMove && !args.Size() && countMatch && !countMatch->GetParams().Size())
		return countMatch->GetName();
	return {};
}

bool ParamIsConstRef(const SymbolParam &param)
{
	return param.reference && param.pointeeConst && !param.pointer && !param.move;
}

/* True when one constructor builds className from arg without a second conversion. */
bool SelectConvertingCtor(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<Token> &arg)
{
	ehs::Vector<ehs::Vector<Token>> ctorArgs;
	ctorArgs.Push(arg);
	const bool outerConvert = g_ctorConvertScore;
	g_ctorConvertScore = true;
	ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, className, ctorArgs);
	Symbol *ctor = ctorName.Size() ? FindCallableByName(compiler, ctorName) : nullptr;
	bool converts = ctor && ctor->GetParams().Size() >= 1 &&
		ScoreCtorArg(compiler, lang, locals, ctor->GetParams()[0], arg) >= 2;
	g_ctorConvertScore = outerConvert;
	return converts;
}

bool SameParamList(const ehs::Array<SymbolParam> &a, const ehs::Array<SymbolParam> &b)
{
	if (a.Size() != b.Size())
		return false;
	for (ehs::UInt_64 i = 0; i < a.Size(); ++i)
	{
		if (a[i].typeName != b[i].typeName || a[i].pointer != b[i].pointer || a[i].move != b[i].move ||
			a[i].reference != b[i].reference)
			return false;
		/* Const on a reference is not part of the signature. */
		if (a[i].pointer && a[i].pointeeConst != b[i].pointeeConst)
			return false;
	}
	return true;
}

ehs::Str_8 MangleParamList(const ehs::Array<SymbolParam> &params)
{
	if (!params.Size())
		return ehs::Str_8("V");
	ehs::Str_8 out;
	for (ehs::UInt_64 i = 0; i < params.Size(); ++i)
	{
		if (i)
			out += "$";
		if (params[i].move)
			out += "M";
		if (params[i].pointer && params[i].pointeeConst)
			out += "C";
		out += MangleScope(params[i].typeName);
		if (params[i].pointer)
			out += "$P";
		if (params[i].reference)
			out += "$R";
	}
	return out;
}

ehs::Str_8 ChooseFunctionOverloadName(Compiler *compiler, const ehs::Str_8 &base,
	const ehs::Array<SymbolParam> &params)
{
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	bool family = false;
	if (symbols)
	{
		for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
		{
			const Symbol &sym = (*symbols)[i];
			if (sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::METHOD)
				continue;
			if (StripOverloadSuffix(sym.GetName()) != base)
				continue;
			if (sym.IsExternal())
				continue;
			family = true;
			if (SameParamList(sym.GetParams(), params))
				return {};
		}
	}
	if (!family && compiler && !HasLocalSymbol(compiler, SymbolType::FUNCTION, base) &&
		!HasLocalSymbol(compiler, SymbolType::METHOD, base))
		return base;
	return base + "#" + MangleParamList(params);
}

bool ResolveVirtMethod(Compiler *compiler, const ehs::Str_8 &fullName, const ehs::Str_8 &method,
	const ehs::Array<SymbolParam> &params, bool declaredVirt, bool &outVirt)
{
	outVirt = declaredVirt;
	ehs::Str_8 owner = ClassOwnerOf(compiler, fullName);
	Symbol *cls = FindClassByName(compiler, owner);
	if (!cls)
		return true;
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	ehs::Vector<ehs::Str_8> roots;
	if (cls->GetParentName().Size())
		roots.Push(ehs::Str_8(cls->GetParentName()));
	ehs::Vector<ehs::Str_8> *extras = FindExtraParents(cls->GetName());
	if (extras)
	{
		for (ehs::UInt_64 e = 0; e < extras->Size(); ++e)
			roots.Push(ehs::Str_8((*extras)[e]));
	}
	for (ehs::UInt_64 r = 0; r < roots.Size(); ++r)
	{
		Symbol *parent = FindClassByName(compiler, roots[r]);
		for (ehs::UInt_64 guard = 0; parent && symbols && guard < 64; ++guard)
		{
			for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
			{
				Symbol *inherited = &(*symbols)[i];
				if (inherited->GetType() != SymbolType::FUNCTION && inherited->GetType() != SymbolType::METHOD)
					continue;
				if (ClassOwnerOf(compiler, inherited->GetName()) != parent->GetName())
					continue;
				if (CallableShortName(inherited->GetName()) != method)
					continue;
				if (!SameParamList(inherited->GetParams(), params))
					continue;
				if (inherited->IsVirt())
				{
					outVirt = true;
					return true;
				}
				if (declaredVirt)
				{
					LangErr("Method '" + method + "' cannot be Virt because the inherited method is not Virt.");
					return false;
				}
				return true;
			}
			ehs::Vector<ehs::Str_8> *parentExtras = FindExtraParents(parent->GetName());
			if (parentExtras)
			{
				for (ehs::UInt_64 pe = 0; pe < parentExtras->Size(); ++pe)
				{
					Symbol *extraRoot = FindClassByName(compiler, (*parentExtras)[pe]);
					if (!extraRoot)
						continue;
					bool already = false;
					for (ehs::UInt_64 rr = 0; rr < roots.Size(); ++rr)
						if (roots[rr] == extraRoot->GetName() || roots[rr] == (*parentExtras)[pe])
							already = true;
					if (!already)
						roots.Push(ehs::Str_8(extraRoot->GetName()));
				}
			}
			if (!parent->GetParentName().Size())
				break;
			parent = FindClassByName(compiler, parent->GetParentName());
		}
	}
	return true;
}

bool FunctionCallNameMatches(Compiler *compiler, Symbol *sym, const ehs::Str_8 &callName)
{
	if (!sym)
		return false;
	const ehs::Str_8 &full = sym->GetName();
	ehs::Str_8 bare = StripOverloadSuffix(full);
	ehs::Str_8 swappedCall = SwapScopeSep(callName);
	ehs::Str_8 swappedBare = SwapScopeSep(bare);
	if (bare == callName || bare == swappedCall || swappedBare == callName || swappedBare == swappedCall)
		return true;
	if (NameHasScopeSep(callName))
	{
		/* Dog::Eat also names an Eat inherited from a parent of Dog. */
		if (!compiler || !callName.Size())
			return false;
		ehs::UInt_64 cut = 0;
		for (ehs::UInt_64 i = 0; i < callName.Size(); ++i)
		{
			if (callName[i] == '.')
				cut = i;
			else if (callName[i] == ':' && i + 1 < callName.Size() && callName[i + 1] == ':')
			{
				cut = i;
				++i;
			}
		}
		if (!cut)
			return false;
		ehs::Str_8 recv(&callName[0], cut);
		ehs::UInt_64 shortAt = cut + 1;
		if (callName[cut] == ':' && cut + 1 < callName.Size() && callName[cut + 1] == ':')
			shortAt = cut + 2;
		ehs::Str_8 shortName(&callName[shortAt], callName.Size() - shortAt);
		if (CallableShortName(full) != shortName)
			return false;
		Symbol *recvCls = FindClassByName(compiler, recv);
		ehs::Str_8 owner = ClassOwnerOf(compiler, full);
		if (!recvCls || !owner.Size())
			return false;
		return ClassDerivesFrom(compiler, recvCls->GetName(), owner);
	}
	if (CallableShortName(full) != callName && !SymbolNameMatches(bare, callName))
		return false;
	return FunctionVisibleUnscoped(compiler, full);
}

/* A literal, a variable, a field or an element that holds a number, or arithmetic on these. */
static bool ExprIsNumber(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (!expr.Size())
		return false;
	if (expr.Size() == 1 && (expr[0].GetType() == TokenT::NUMBER || expr[0].GetType() == TokenT::CHARACTER))
		return true;
	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	if (expr.Size() >= 3 && SplitBinaryExpr(expr, lhs, rhs, op))
		return ExprIsNumber(compiler, lang, locals, lhs) && ExprIsNumber(compiler, lang, locals, rhs);
	PathType type;
	return PathTypeOf(compiler, lang, locals, expr, type) && type.kind == PathKind::VALUE && lang &&
		lang->GetPrimitive(type.typeName);
}

/* A number is not an address. A cast such as (Char_8 *)value turns it into one. */
static bool NumberForPointer(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const SymbolParam &param, const ehs::Array<Token> &arg)
{
	return param.pointer && ExprIsNumber(compiler, lang ? lang : g_pathLang, locals, arg);
}

Symbol *ResolveFunctionOverload(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name, const ehs::Vector<ehs::Vector<Token>> &args)
{
	g_overloadConstError = false;
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	if (!symbols)
		return FindFunctionByCallName(compiler, name);

	Symbol *best = nullptr;
	ehs::SInt_32 bestScore = -1;
	Symbol *arityMatch = nullptr;
	ehs::UInt_64 candidates = 0;
	bool sawMethod = false;
	bool sawFree = false;
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::FUNCTION && sym->GetType() != SymbolType::METHOD)
			continue;
		if (!FunctionCallNameMatches(compiler, sym, name))
			continue;
		ehs::Str_8 methodOwner = ClassOwnerOf(compiler, sym->GetName());
		if (methodOwner.Size())
		{
			ehs::Str_8 recvClass;
			if (NameHasScopeSep(name))
			{
				ehs::UInt_64 cut = 0;
				for (ehs::UInt_64 ci = 0; ci < name.Size(); ++ci)
				{
					if (name[ci] == '.')
						cut = ci;
					else if (name[ci] == ':' && ci + 1 < name.Size() && name[ci + 1] == ':')
					{
						cut = ci;
						++ci;
					}
				}
				if (cut)
					recvClass = ehs::Str_8(&name[0], cut);
			}
			else if (g_stmtThisType.Size())
				recvClass = g_stmtThisType;
			if (recvClass.Size() &&
				MethodHiddenByDerived(compiler, recvClass, sym, CallableShortName(sym->GetName())))
				continue;
		}
		++candidates;
		if (methodOwner.Size())
			sawMethod = true;
		else
			sawFree = true;
		if (!ParamListAcceptsArgCount(sym->GetParams(), args.Size()))
			continue;
		if (!arityMatch)
			arityMatch = sym;
		ehs::SInt_32 score = 0;
		bool mismatch = false;
		for (ehs::UInt_64 ai = 0; ai < args.Size(); ++ai)
		{
			ehs::SInt_32 argScore = ScoreCtorArg(compiler, lang, locals, sym->GetParams()[ai], args[ai]);
			if (argScore < 0)
			{
				mismatch = true;
				break;
			}
			score += argScore;
		}
		if (mismatch)
			continue;
		bool better = score > bestScore;
		if (!better && score == bestScore && best)
		{
			ehs::Str_8 candOwner = ClassOwnerOf(compiler, sym->GetName());
			ehs::Str_8 bestOwner = ClassOwnerOf(compiler, best->GetName());
			if (candOwner.Size() && bestOwner.Size() && candOwner != bestOwner &&
				ClassDerivesFrom(compiler, candOwner, bestOwner))
				better = true;
		}
		if (better)
		{
			bestScore = score;
			best = sym;
		}
	}
	if (best)
		return best;
	if (arityMatch && candidates <= 1)
	{
		bool dropsConst = false;
		for (ehs::UInt_64 ai = 0; ai < args.Size() && ai < arityMatch->GetParams().Size(); ++ai)
		{
			const SymbolParam &param = arityMatch->GetParams()[ai];
			if (param.pointer && !param.pointeeConst && ArgExprPointeeConst(compiler, locals, args[ai]))
			{
				dropsConst = true;
				break;
			}
		}
		if (!dropsConst)
			return arityMatch;
		if (g_overloadQuiet)
			return nullptr;
		g_overloadConstError = true;
		LangErr("Cannot pass Const pointer to mutable '" + CallableShortName(arityMatch->GetName()) + "'.");
		return nullptr;
	}
	if (candidates)
	{
		if (!g_overloadConstError && !g_overloadQuiet)
			LangErr("No matching overload for '" + name + "'.");
		return nullptr;
	}
	if (sawMethod && !sawFree)
		return nullptr;
	return FindFunctionByCallName(compiler, name);
}

bool MethodHiddenByDerived(Compiler *compiler, const ehs::Str_8 &recvClass, Symbol *sym, const ehs::Str_8 &method)
{
	/* A derived method overloads an inherited method only when the parameter lists match. */
	if (!sym)
		return false;
	ehs::Str_8 owner = ClassOwnerOf(compiler, sym->GetName());
	Symbol *current = FindClassByName(compiler, recvClass);
	for (ehs::UInt_64 guard = 0; current && guard < 64; ++guard)
	{
		if (current->GetName() == owner)
			return false;
		const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
		for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
		{
			Symbol *other = &(*symbols)[i];
			if (other->GetType() != SymbolType::FUNCTION && other->GetType() != SymbolType::METHOD)
				continue;
			if (ClassOwnerOf(compiler, other->GetName()) != current->GetName())
				continue;
			if (CallableShortName(other->GetName()) != method)
				continue;
			if (SameParamList(other->GetParams(), sym->GetParams()))
				return true;
		}
		if (!current->GetParentName().Size())
			break;
		current = FindClassByName(compiler, current->GetParentName());
	}
	return false;
}

Symbol *FindClassMethodOverload(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Str_8 &method, const ehs::Vector<ehs::Vector<Token>> &args)
{
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 recv = cls ? cls->GetName() : className;
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	if (!symbols)
		return FindClassMethod(compiler, className, method);

	Symbol *best = nullptr;
	ehs::SInt_32 bestScore = -1;
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::FUNCTION && sym->GetType() != SymbolType::METHOD)
			continue;
		if (CallableShortName(sym->GetName()) != method)
			continue;
		ehs::Str_8 owner = ClassOwnerOf(compiler, sym->GetName());
		if (!owner.Size() || !ClassDerivesFrom(compiler, recv, owner))
			continue;
		if (MethodHiddenByDerived(compiler, recv, sym, method))
			continue;
		if (!ParamListAcceptsArgCount(sym->GetParams(), args.Size()))
			continue;
		ehs::SInt_32 score = 0;
		bool mismatch = false;
		for (ehs::UInt_64 ai = 0; ai < args.Size(); ++ai)
		{
			ehs::SInt_32 argScore = ScoreCtorArg(compiler, lang, locals, sym->GetParams()[ai], args[ai]);
			if (argScore < 0)
			{
				mismatch = true;
				break;
			}
			score += argScore;
		}
		if (mismatch)
			continue;
		bool better = score > bestScore;
		if (!better && score == bestScore && best)
		{
			ehs::Str_8 bestOwner = ClassOwnerOf(compiler, best->GetName());
			if (owner != bestOwner && ClassDerivesFrom(compiler, owner, bestOwner))
				better = true;
		}
		if (better)
		{
			bestScore = score;
			best = sym;
		}
	}
	if (best)
		return best;
	return nullptr;
}

bool ClassHasConstructor(Compiler *compiler, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::CONSTRUCTOR || IsImplicitCopy(sym->GetName()))
			continue;
		if (CtorBelongsToClass(compiler, sym, className))
			return true;
	}
	return false;
}

bool CallNamesClass(Compiler *compiler, const ehs::Str_8 &callName, Symbol *cls)
{
	if (!cls)
		return false;
	Symbol *called = FindClassByName(compiler, callName);
	if (called && called->GetId() == cls->GetId())
		return true;
	ehs::Str_8 shortName = MemberShortName(cls->GetName());
	if (cls->GetName().Contains("::"))
	{
		ehs::UInt_64 cut = 0;
		for (ehs::UInt_64 i = 0; i + 1 < cls->GetName().Size(); ++i)
			if (cls->GetName()[i] == ':' && cls->GetName()[i + 1] == ':')
				cut = i + 2;
		shortName = ehs::Str_8(&cls->GetName()[cut], cls->GetName().Size() - cut);
	}
	if (callName == cls->GetName() + "::" + shortName)
		return true;
	if (callName == shortName + "::" + shortName)
		return true;
	return false;
}

bool FindParentCtorCall(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 bodyStart,
	ehs::UInt_64 bodyEnd, Symbol *parent, ehs::UInt_64 &lineOut, ehs::Vector<ehs::Vector<Token>> &argsOut,
	bool &failed)
{
	lineOut = 0;
	failed = false;
	while (argsOut.Size())
		argsOut.Pop();
	if (!parent)
		return false;
	ehs::UInt_64 depth = 0;
	bool found = false;
	if (bodyStart < bodyEnd && lines[bodyStart].Size() == 1 &&
		lines[bodyStart][0].GetType() == TokenT::ENCAPSULATOR && lines[bodyStart][0].GetValue() == "{")
		++bodyStart;
	for (ehs::UInt_64 i = bodyStart; i < bodyEnd; ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		if (!line.Size())
			continue;
		if (line.Size() == 1 && line[0].GetType() == TokenT::ENCAPSULATOR)
		{
			if (line[0].GetValue() == "{")
				++depth;
			else if (line[0].GetValue() == "}" && depth)
				--depth;
			continue;
		}
		if (depth)
			continue;
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0;
		if (!ParseCallName(compiler, line, 0, callName, open))
			continue;
		if (!MatchCallParens(line, open, close) || close + 1 != line.Size())
			continue;
		if (!CallNamesClass(compiler, callName, parent))
			continue;
		if (found)
		{
			LangErr("Constructor calls '" + parent->GetName() + "' more than once.");
			failed = true;
			return false;
		}
		found = true;
		lineOut = i;
		CollectCallArgs(line, open, close, argsOut);
	}
	return found;
}

bool EmitConstructBaseClass(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<ehs::Vector<Token>> &args)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls || !cls->GetParentName().Size())
		return true;
	Symbol *parent = FindClassByName(compiler, cls->GetParentName());
	if (!parent)
		return true;

	ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, parent->GetName(), args);
	if (!ctorName.Size())
	{
		if (args.Size() || ClassHasConstructor(compiler, parent->GetName()))
		{
			if (!args.Size())
				LangErr("Constructor of '" + cls->GetName() + "' must call '" + parent->GetName() + "(...)'.");
			else
				LangErr("No matching constructor for " + parent->GetName() + ".");
			return false;
		}
		return EmitConstructBaseClass(compiler, text, lang, locals, parent->GetName(), args);
	}

	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, ehs::Str_8("this")));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
		callArgs.Push(args[i]);
	Symbol *ctor = FindCallableByName(compiler, ctorName);
	return EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs);
}

/* Void =(Const Type &src) or Void =(Type *src) of Type itself. An object can be passed to either. */
static bool OperatorCopiesClass(Compiler *compiler, Symbol *op, const ehs::Str_8 &owner)
{
	if (!op || op->GetParams().Size() != 1 || op->GetParams()[0].move ||
		ClassOwnerOf(compiler, op->GetName()) != owner)
		return false;
	Symbol *param = FindClassByName(compiler, op->GetParams()[0].typeName);
	return param && param->GetName() == owner;
}

/* The copy '=' of className itself. An inherited one copies the base only. */
static Symbol *FindCopyAssign(Compiler *compiler, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return nullptr;
	const ehs::Str_8 owner = cls->GetName();
	const SymbolType types[2] = {SymbolType::METHOD, SymbolType::FUNCTION};
	for (ehs::UInt_64 t = 0; t < 2; ++t)
	{
		ehs::Array<ehs::UInt_32> ids;
		compiler->CollectByShortName(types[t], "=", ids);
		for (ehs::UInt_64 i = 0; i < ids.Size(); ++i)
		{
			Symbol *sym = &(*compiler->GetSymbols())[ids[i]];
			if (OperatorCopiesClass(compiler, sym, owner))
				return sym;
		}
	}
	return nullptr;
}

bool ClassHasUserMove(Compiler *compiler, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() == SymbolType::CONSTRUCTOR && CtorIsMove(sym) &&
			CtorBelongsToClass(compiler, sym, className))
			return true;
		if ((sym->GetType() == SymbolType::METHOD || sym->GetType() == SymbolType::FUNCTION) &&
			CallableShortName(sym->GetName()) == "=" &&
			OperatorParamIsMove(sym) && ClassOwnerOf(compiler, sym->GetName()).Size() &&
			FindClassByName(compiler, className) &&
			ClassOwnerOf(compiler, sym->GetName()) == FindClassByName(compiler, className)->GetName())
			return true;
	}
	return false;
}

bool ClassHasUserCopy(Compiler *compiler, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() == SymbolType::CONSTRUCTOR && CtorIsCopy(compiler, sym) &&
			CtorClassName(StripOverloadSuffix(sym->GetName())) == owner)
			return true;
		if ((sym->GetType() == SymbolType::METHOD || sym->GetType() == SymbolType::FUNCTION) &&
			CallableShortName(sym->GetName()) == "=" && OperatorCopiesClass(compiler, sym, owner))
			return true;
	}
	return false;
}

bool ClassConvSource(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &objName, ehs::Str_8 &className)
{
	objName = {};
	className = {};
	if (expr.Size() == 2 && expr[0].GetValue() == "*" && expr[1].GetType() == TokenT::IDENTIFIER)
	{
		objName = expr[1].GetValue();
		LocalVar *ptr = FindLocal(locals, objName);
		if (!LocalIsClassPointer(compiler, ptr))
			return false;
		className = ptr->typeName;
		return true;
	}
	if (expr.Size() != 1 || expr[0].GetType() != TokenT::IDENTIFIER)
		return false;
	objName = expr[0].GetValue();
	if (objName == "this")
	{
		if (!g_stmtThisType.Size() || !FindClassByName(compiler, g_stmtThisType))
			return false;
		className = g_stmtThisType;
		return true;
	}
	LocalVar *local = FindLocal(locals, objName);
	if (!local)
	{
		Symbol *global = FindGlobalVariable(compiler, objName);
		if (!global && g_stmtThisType.Size())
			global = FindStaticMember(compiler, g_stmtThisType, objName);
		if (GlobalIsClassObject(compiler, global))
		{
			className = global->GetValueType();
			return true;
		}
	}
	if (!LocalIsClassObject(compiler, local))
		return false;
	className = local->typeName;
	return true;
}

Symbol *FindClassConversion(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &destType,
	bool destPtr, bool destPointeeConst)
{
	Symbol *current = FindClassByName(compiler, className);
	for (ehs::UInt_64 guard = 0; guard < 64 && current; ++guard)
	{
		ehs::Str_8 owner = current->GetName();
		if (destPtr && destPointeeConst)
		{
			ehs::Str_8 constName = owner + "." + ConversionShortName(destType, true, true);
			Symbol *constConv = compiler->GetSymbol(SymbolType::FUNCTION, constName);
			if (constConv)
				return constConv;
		}
		ehs::Str_8 name = owner + "." + ConversionShortName(destType, destPtr, false);
		Symbol *conv = compiler->GetSymbol(SymbolType::FUNCTION, name);
		if (conv)
			return conv;
		if (!current->GetParentName().Size())
			break;
		current = FindClassByName(compiler, current->GetParentName());
	}
	return nullptr;
}

bool LocalIsClassObject(Compiler *compiler, LocalVar *local)
{
	return local && (!local->isPtr || local->isGlobalObj || local->isClassVal) && local->typeName.Size() &&
		FindClassByName(compiler, local->typeName);
}

bool LocalIsClassArrayPtr(Compiler *compiler, LocalVar *local)
{
	return LocalIsClassPointer(compiler, local) && !local->isGlobalObj && !local->isClassVal;
}

bool GlobalIsClassObject(Compiler *compiler, Symbol *global)
{
	if (!compiler || !global || global->GetType() != SymbolType::VARIABLE || GlobalIsPointer(global))
		return false;
	ehs::Str_8 typeName = global->GetValueType();
	if (!typeName.Size() || TypeNameIsArray(typeName))
		return false;
	Symbol *cls = FindClassByName(compiler, typeName);
	if (!cls)
		return false;
	ehs::UInt_64 classSize = cls->GetSize() ? cls->GetSize() : 8;
	if (global->GetSize() && global->GetSize() != classSize)
		return false;
	return true;
}

static bool GlobalIsClassArray(Compiler *compiler, Symbol *global)
{
	return global && global->GetType() == SymbolType::VARIABLE && TypeNameIsArray(global->GetValueType()) &&
		FindClassByName(compiler, IndexedTypeName(global->GetValueType()));
}

bool BindGlobalClassReceiver(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name)
{
	if (FindLocal(locals, name))
		return true;
	Symbol *global = FindGlobalVariable(compiler, name);
	if (!global && g_stmtThisType.Size())
		global = FindStaticMember(compiler, g_stmtThisType, name);
	if (!GlobalIsClassObject(compiler, global))
		return false;
	if (!text || !EmitLoadGlobalAddrToRax(compiler, text, global))
		return false;
	ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill)
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	LocalVar bound;
	bound.name = name;
	bound.typeName = global->GetValueType();
	bound.offset = spill;
	bound.size = 8;
	bound.isPtr = true;
	bound.isGlobalObj = true;
	bound.isConst = global->IsConst();
	locals.Push((LocalVar &&)bound);
	return true;
}

bool LocalIsClassPointer(Compiler *compiler, LocalVar *local)
{
	return local && local->isPtr && local->typeName.Size() && FindClassByName(compiler, local->typeName);
}

bool EmitObjectAddrToRax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	LocalVar *local = FindLocal(locals, name);
	if (!local)
	{
		if (!BindGlobalClassReceiver(compiler, text, locals, name))
			return false;
		local = FindLocal(locals, name);
		if (!local)
			return false;
	}
	if (local->isStatic && local->isPtr)
		return EmitLoadGlobalToRax(compiler, text, FindGlobalVariable(compiler, local->staticName));
	if (name == "this" || LocalIsClassPointer(compiler, local) || local->isPtr)
	{
		EmitLoadLocalRax64(text, local->offset);
		return true;
	}
	if (LocalIsClassObject(compiler, local))
	{
		EmitLeaRaxLocal(text, local->offset);
		return true;
	}
	return false;
}

bool TryConvertExprTo(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const ehs::Str_8 &destType, bool destPtr, bool allowExplicit, bool &converted,
	bool destPointeeConst)
{
	converted = false;
	if (!destType.Size() || destType == "Void")
		return true;

	ehs::Str_8 objName;
	ehs::Str_8 className;
	PathType path;
	if (GeneralPath(compiler, lang, locals, expr, path))
	{
		if (path.kind != PathKind::VALUE || !FindClassByName(compiler, path.typeName))
			return true;
		if (!BindClassPrefixExpr(compiler, text, lang, locals, expr, objName, className))
			return false;
	}
	else if (!ClassConvSource(compiler, locals, expr, objName, className) &&
		!BindClassMemberPath(compiler, text, lang, locals, expr, objName, className) &&
		!BindClassIndexExpr(compiler, text, lang, locals, expr, objName, className))
		return true;

	if (destPtr)
	{
		Symbol *dstClass = FindClassByName(compiler, destType);
		Symbol *srcClass = FindClassByName(compiler, className);
		if (dstClass && srcClass && ClassIsOrDerivesFrom(compiler, srcClass, dstClass))
			return true;
	}

	Symbol *conv = FindClassConversion(compiler, className, destType, destPtr, destPointeeConst);
	if (conv)
	{
		if (!CheckSymbolAccess(compiler, conv))
			return false;
		if (!FindLocal(locals, objName) && objName != "this")
			BindGlobalClassReceiver(compiler, text, locals, objName);
		ehs::Str_8 convName = conv->GetName();
		ehs::Vector<ehs::Vector<Token>> callArgs;
		ehs::Vector<Token> thisArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, objName));
		callArgs.Push((ehs::Vector<Token> &&)thisArg);
		Symbol *fn = FindCallableByName(compiler, convName);
		if (!fn || !EmitVirtualInstanceCall(compiler, text, lang, locals, objName, className, fn, callArgs))
			return false;
		converted = true;
		return true;
	}

	if (allowExplicit || (lang && lang->GetPrimitive(destType)) || !FindClassByName(compiler, destType))
	{
		LangErr("Cannot convert '" + className + "' to '" + destType +
			(destPtr ? ehs::Str_8(" *") : ehs::Str_8()) + "'.");
		return false;
	}
	return true;
}

void EmitAddRaxImm(Section *text, ehs::UInt_32 disp)
{
	if (!disp)
		return;
	if (EmitIsAArch64())
	{
		if (disp <= 4095)
			A64_EmitInsn(text, 0x91000000u | (disp << 10));
		else
		{
			A64_EmitMovXImm64(text, 17, disp);
			A64_EmitInsn(text, 0x8B110000u); /* add x0, x0, x17 */
		}
		return;
	}
	if (disp < 0x80)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xC0); EmitU8(text, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x05); EmitU32(text, disp);
	}
}

void EmitSubRaxImm(Section *text, ehs::UInt_32 disp)
{
	if (!disp)
		return;
	if (EmitIsAArch64())
	{
		if (disp <= 4095)
			A64_EmitInsn(text, 0xD1000000u | (disp << 10)); /* sub x0, x0, #disp */
		else
		{
			A64_EmitMovXImm64(text, 17, disp);
			A64_EmitInsn(text, 0xCB110000u); /* sub x0, x0, x17 */
		}
		return;
	}
	if (disp < 0x80)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xE8); EmitU8(text, (ehs::UInt_8)disp);
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x2D); EmitU32(text, disp);
	}
}

void EmitLoadRaxDisp(Section *text, ehs::UInt_8 size)
{
	if (EmitIsAArch64())
	{
		A64_EmitLoadDerefX0(text, size ? size : 8);
		return;
	}
	if (size == 1) { EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00); }
	else if (size == 2) { EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00); }
	else if (size == 4) { EmitU8(text, 0x8B); EmitU8(text, 0x00); }
	else { EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00); }
}

void EmitStoreRcxAtRax(Section *text, ehs::UInt_8 size)
{
	if (EmitIsAArch64())
	{
		A64_EmitStoreViaX0(text, size);
		return;
	}
	if (size == 1) { EmitU8(text, 0x88); EmitU8(text, 0x08); }
	else if (size == 2) { EmitU8(text, 0x66); EmitU8(text, 0x89); EmitU8(text, 0x08); }
	else if (size == 4) { EmitU8(text, 0x89); EmitU8(text, 0x08); }
	else { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x08); }
}

bool EmitMemberAddrToRax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Str_8 &thisType, Symbol **memberOut)
{
	ehs::Str_8 typeName;
	if (objName == "this")
		typeName = thisType;
	else
	{
		LocalVar *obj = FindLocal(locals, objName);
		if (!obj)
			return false;
		typeName = obj->typeName;
	}
	Symbol *member = FindMember(compiler, typeName, memberName);
	if (!member)
		return false;
	if (!CheckSymbolAccess(compiler, member))
		return false;
	if (memberOut)
		*memberOut = member;
	if (!EmitObjectAddrToRax(compiler, text, locals, objName))
		return false;
	EmitAddRaxImm(text, (ehs::UInt_32)member->GetAddress());
	return true;
}

/* Runs body once for each element of the array whose address is in the local at baseOff. body gets a local
   that holds the element address. */
template <typename Body>
static bool EmitForEachElement(Section *text, ehs::UInt_32 baseOff, ehs::UInt_64 count, ehs::UInt_32 elemSize,
	bool lastFirst, Body body)
{
	const ehs::UInt_32 leftOff = AllocFrameSlots(1);
	const ehs::UInt_32 elemOff = AllocFrameSlots(1);
	if (!leftOff || !elemOff)
		return false;
	EmitStoreLocalImm(text, leftOff, 8, count);
	EmitLoadLocalRax64(text, baseOff);
	if (lastFirst)
		EmitAddRaxImm(text, (ehs::UInt_32)(count - 1) * elemSize);
	EmitStoreLocalFromRax(text, elemOff, 8);

	const ehs::UInt_64 loopTop = text->Size();
	if (!body(elemOff))
		return false;
	EmitLoadLocalRax64(text, elemOff);
	if (lastFirst)
		EmitSubRaxImm(text, elemSize);
	else
		EmitAddRaxImm(text, elemSize);
	EmitStoreLocalFromRax(text, elemOff, 8);
	EmitLoadLocalRax64(text, leftOff);
	EmitSubRaxImm(text, 1);
	EmitStoreLocalFromRax(text, leftOff, 8);
	EmitRaxTruthyTest(text, ExprVal());
	const ehs::UInt_64 doneAt = text->Size();
	EmitJzRel32(text, 0);
	const ehs::UInt_64 backAt = text->Size();
	EmitJmpRel32(text, 0);
	PatchJmpRel(text, backAt, loopTop);
	PatchCondBrRel(text, doneAt, text->Size());
	return true;
}

/* Constructs an object without arguments at the address in the local at addrOff. */
static bool EmitConstructAt(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Str_8 &ctorName, ehs::UInt_32 size, ehs::UInt_32 addrOff)
{
	ehs::Str_8 tmpName = ehs::Str_8("$emb") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar tmp;
	tmp.name = tmpName;
	tmp.typeName = className;
	tmp.offset = addrOff;
	tmp.size = 8;
	tmp.isPtr = true;
	locals.Push((LocalVar &&)tmp);
	EmitZeroObject(text, addrOff, size);
	EmitLoadLocalRax64(text, addrOff);
	EmitStoreClassVptr(compiler, text, className);
	if (!ctorName.Size())
		return EmitConstructEmbeddedMembers(compiler, text, lang, locals, tmpName, className);
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, tmpName));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	return EmitFunctionCall(compiler, text, lang, locals, FindCallableByName(compiler, ctorName), callArgs);
}

/* Constructs the global object that name refers to. */
static bool EmitConstructGlobalObject(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Str_8 &className,
	const ehs::Vector<ehs::Vector<Token>> &args)
{
	const ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, className, args);
	if (!ctorName.Size() && (args.Size() || ClassHasConstructor(compiler, className)))
	{
		LangErr("No matching constructor for " + className + ".");
		return false;
	}
	if (!BindGlobalClassReceiver(compiler, text, locals, name))
	{
		LangErr("Could not bind global " + name + ".");
		return false;
	}
	if (!ctorName.Size())
		return EmitFinishClassConstruction(compiler, text, lang, locals, name, className, false);
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, name));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
		callArgs.Push(args[i]);
	Symbol *ctor = FindCallableByName(compiler, ctorName);
	if (ctor && EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
		return true;
	LangErr("Failed to construct global " + name + ".");
	return false;
}

/* Constructs every element of a global array of objects. */
static bool EmitConstructGlobalArray(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, Symbol *global)
{
	const ehs::Str_8 name = global->GetName();
	const ehs::Str_8 className = FindClassByName(compiler, IndexedTypeName(global->GetValueType()))->GetName();
	const ehs::UInt_32 elemSize = TypeAllocSize(compiler, lang, className);
	const ehs::UInt_64 count = global->GetSize() / elemSize;
	if (!CheckConcreteClass(compiler, className))
		return false;
	ehs::Vector<ehs::Vector<Token>> noArgs;
	const ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, className, noArgs);
	if (!ctorName.Size() && ClassHasConstructor(compiler, className))
	{
		LangErr("Array '" + name + "' needs a constructor of " + className + " without parameters.");
		return false;
	}
	const ehs::UInt_32 baseOff = AllocFrameSlots(1);
	if (!baseOff || !EmitLoadGlobalAddrToRax(compiler, text, global))
		return false;
	EmitStoreLocalFromRax(text, baseOff, 8);
	return EmitForEachElement(text, baseOff, count, elemSize, false, [&](ehs::UInt_32 addrOff)
		{ return EmitConstructAt(compiler, text, lang, locals, className, ctorName, elemSize, addrOff); });
}

bool EmitConstructEmbeddedMembers(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &objName, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return true;
	ehs::Str_8 owner = cls->GetName();
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Vector<ehs::UInt_64> memberIdx;
	for (ehs::UInt_64 m = 0; m < symbols->Size(); ++m)
	{
		Symbol *member = &(*symbols)[m];
		if (member->GetType() != SymbolType::MEMBER)
			continue;
		if (!IsOwnMemberOf(member->GetName(), owner))
			continue;
		if (MemberIsPointer(compiler, lang, member) ||
			(member->IsArray() && member->GetReturnKind() == ReturnKind::POINTER) ||
			!FindClassByName(compiler, member->GetValueType()))
			continue;
		memberIdx.Push(m);
	}

	for (ehs::UInt_64 n = 0; n < memberIdx.Size(); ++n)
	{
		symbols = compiler->GetSymbols();
		Symbol *member = &(*symbols)[memberIdx[n]];
		ehs::Str_8 memberType = member->GetValueType();
		Symbol *memberClass = FindClassByName(compiler, memberType);
		if (!memberClass)
			continue;
		ehs::Vector<ehs::Vector<Token>> noArgs;
		ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, memberClass->GetName(), noArgs);
		const ehs::UInt_64 count = member->IsArray() ? member->GetSize() / TypeAllocSize(compiler, lang, memberType) : 0;
		if (!ctorName.Size() && !count && ClassHasConstructor(compiler, memberClass->GetName()))
			continue;
		if (!EmitMemberAddrToRax(compiler, text, locals, objName, MemberShortName(member->GetName()),
			owner, nullptr))
			return false;
		ehs::UInt_32 spill = AllocFrameSlots(1);
		if (!spill)
			return false;
		EmitStoreLocalFromRax(text, spill, 8);
		const ehs::Str_8 elemClass = memberClass->GetName();
		const ehs::UInt_32 memberSize = (ehs::UInt_32)(memberClass->GetSize() ? memberClass->GetSize() : 8);
		auto construct = [&](ehs::UInt_32 addrOff)
		{
			return EmitConstructAt(compiler, text, lang, locals, elemClass, ctorName, memberSize, addrOff);
		};
		if (count ? !EmitForEachElement(text, spill, count, memberSize, false, construct) : !construct(spill))
			return false;
	}
	return true;
}

bool EmitFinishClassConstruction(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &objName, const ehs::Str_8 &className, bool ctorCalled)
{
	if (ctorCalled)
		return true;
	return EmitConstructEmbeddedMembers(compiler, text, lang, locals, objName, className);
}

void ValidateExtraParents(Compiler *compiler)
{
	for (ehs::UInt_64 i = 0; i < g_extraParents.Size(); ++i)
	{
		for (ehs::UInt_64 p = 0; p < g_extraParents[i].parents.Size(); ++p)
		{
			Symbol *parent = FindClassByName(compiler, g_extraParents[i].parents[p]);
			if (!parent)
			{
				LangErr("Unknown parent '" + g_extraParents[i].parents[p] + "'.");
				g_declParseFailed = true;
				continue;
			}
			if (!TypeIsInterface(parent->GetName()))
			{
				LangErr("Class '" + g_extraParents[i].className +
					"' can inherit one class; extra parents must be interfaces.");
				g_declParseFailed = true;
			}
		}
	}
}

bool EmitMemberLoadToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Str_8 &thisType)
{
	(void)lang;
	ehs::Str_8 typeName = thisType;
	if (objName != "this")
	{
		LocalVar *obj = FindLocal(locals, objName);
		if (obj)
			typeName = obj->typeName;
	}
	if (!FindMember(compiler, typeName, memberName))
	{
		Symbol *stat = FindStaticMember(compiler, typeName, memberName);
		if (stat)
		{
			if (!CheckSymbolAccess(compiler, stat))
				return false;
			return EmitLoadGlobalToRax(compiler, text, stat);
		}
	}
	Symbol *member = nullptr;
	if (!EmitMemberAddrToRax(compiler, text, locals, objName, memberName, thisType, &member))
		return false;
	/* An expression of class type is the address of the object. */
	if (MemberIsClassValue(compiler, member))
		return true;
	ehs::UInt_8 size = (ehs::UInt_8)(member->GetSize() ? member->GetSize() : 8);
	if (!EmitIsAArch64())
		EmitLoadRaxDisp(text, size);
	else if (size == 1)
		A64_EmitInsn(text, 0x39400000); /* ldrb w0, [x0] */
	else if (size == 2)
		A64_EmitInsn(text, 0x79400000);
	else if (size == 4)
		A64_EmitInsn(text, 0xB9400000);
	else
		A64_EmitInsn(text, 0xF9400000);
	return true;
}

bool EmitMemberStoreFromRax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Str_8 &thisType)
{
	ehs::Str_8 typeName = thisType;
	if (objName != "this")
	{
		LocalVar *obj = FindLocal(locals, objName);
		if (obj)
			typeName = obj->typeName;
	}
	if (!FindMember(compiler, typeName, memberName))
	{
		Symbol *stat = FindStaticMember(compiler, typeName, memberName);
		if (stat)
		{
			if (!CheckSymbolAccess(compiler, stat))
				return false;
			if (stat->IsConst() && !g_inConstructor)
				return RejectConstWrite(stat->GetName());
			return EmitStoreRaxToGlobal(compiler, text, stat);
		}
	}
	if (!g_inConstructor && ClassReceiverIsConst(compiler, locals, objName))
		return RejectConstWrite(objName);
	Symbol *member = FindMember(compiler, typeName, memberName);
	if (member && member->IsConst() && !g_inConstructor)
		return RejectConstWrite(member->GetName());

	member = nullptr;
	/* Address computation clobbers rax; caller must have saved the value. */
	ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill)
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	if (!EmitMemberAddrToRax(compiler, text, locals, objName, memberName, thisType, &member))
		return false;
	if (EmitIsAArch64())
		A64_EmitMovXnXm(text, 1, 0);
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, rax addr */
	}
	EmitLoadLocalRax64(text, spill);
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0); /* value in x1, addr still? broken */
	}
	/* x64: reload addr into rax after value is in rcx? Store uses rcx value and rax addr.
	   Current: rcx=addr, rax=value. Swap. */
	if (!EmitIsAArch64())
	{
		EmitU8(text, 0x48); EmitU8(text, 0x91); /* xchg rax, rcx */
		ehs::UInt_8 size = (ehs::UInt_8)(member && member->GetSize() ? member->GetSize() : 1);
		EmitStoreRcxAtRax(text, size);
	}
	else
	{
		/* x0 = value, need addr. Recompute. */
		if (!EmitMemberAddrToRax(compiler, text, locals, objName, memberName, thisType, &member))
			return false;
		A64_EmitLoadLocalZx(text, spill, 8);
		A64_EmitMovXnXm(text, 1, 0);
		if (!EmitMemberAddrToRax(compiler, text, locals, objName, memberName, thisType, &member))
			return false;
		ehs::UInt_8 size = (ehs::UInt_8)(member && member->GetSize() ? member->GetSize() : 1);
		A64_EmitStoreViaX0(text, size);
	}
	return true;
}

ehs::UInt_32 MemberElemSize(Compiler *compiler, const Language *lang, Symbol *member)
{
	ehs::UInt_8 prim = 0;
	if (member && member->IsArray() && member->GetReturnKind() == ReturnKind::POINTER)
		return 8;
	if (member && lang && lang->GetPrimitive(member->GetValueType()))
		prim = PrimitiveSize(lang, member->GetValueType());
	if (prim)
		return prim;
	if (member && compiler)
	{
		Symbol *cls = FindClassByName(compiler, member->GetValueType());
		if (cls)
			return (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	}
	return 1;
}

Symbol *FindPointerMember(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &objName,
	const ehs::Str_8 &memberName, const ehs::Str_8 &thisType)
{
	ehs::Str_8 typeName = thisType;
	if (objName != "this")
	{
		LocalVar *obj = FindLocal(locals, objName);
		if (!obj)
			return nullptr;
		typeName = obj->typeName;
	}
	Symbol *member = FindMember(compiler, typeName, memberName);
	if (!member || member->IsArray() || member->GetSize() != 8)
		return nullptr;
	return member;
}

bool EmitMemberIndexAddrToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Array<Token> &indexExpr,
	const ehs::Str_8 &thisType, ehs::UInt_32 &elemOut)
{
	Symbol *member = FindPointerMember(compiler, locals, objName, memberName, thisType);
	if (!member)
		return false;
	if (!CheckSymbolAccess(compiler, member))
		return false;
	elemOut = MemberElemSize(compiler, lang, member);
	if (!EmitIndexToRax(compiler, text, lang, locals, indexExpr))
		return false;

	ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill)
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	if (!EmitMemberLoadToRax(compiler, text, lang, locals, objName, memberName, thisType))
		return false;

	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 2, 0);
		A64_EmitLoadLocalZx(text, spill, 8);
		A64_EmitMovXnXm(text, 1, 0);
		if (elemOut > 1)
		{
			A64_EmitMovXImm64(text, 3, elemOut);
			A64_EmitInsn(text, 0x9B037C21u); /* mul x1, x1, x3 */
		}
		A64_EmitMovXnXm(text, 0, 2);
		A64_EmitInsn(text, 0x8B010000u); /* add x0, x0, x1 */
		return true;
	}

	EmitLoadLocalRax64(text, spill);
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, rax */
	if (elemOut > 1)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC9); EmitU32(text, elemOut); /* imul rcx, rcx, imm32 */
	}
	if (!EmitMemberLoadToRax(compiler, text, lang, locals, objName, memberName, thisType))
		return false;
	EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC8); /* add rax, rcx */
	return true;
}

bool EmitMemberIndexLoadToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &objName, const ehs::Str_8 &memberName, const ehs::Array<Token> &indexExpr,
	const ehs::Str_8 &thisType)
{
	ehs::UInt_32 elem = 1;
	if (!EmitMemberIndexAddrToRax(compiler, text, lang, locals, objName, memberName, indexExpr, thisType, elem))
		return false;
	Symbol *member = FindPointerMember(compiler, locals, objName, memberName, thisType);
	if (member && FindClassByName(compiler, member->GetValueType()))
		return true;
	if (EmitIsAArch64())
	{
		A64_EmitLoadDerefX0(text, elem ? elem : 8);
		return true;
	}
	EmitLoadRaxDisp(text, elem ? elem : 8);
	return true;
}

bool ClassIndexAccessShape(const ehs::Array<Token> &expr, ehs::UInt_64 &closeAt)
{
	closeAt = 0;
	if (expr.Size() < 4 || expr[0].GetType() != TokenT::IDENTIFIER)
		return false;
	ehs::UInt_64 openAt = 0;
	if (expr[1].GetValue() == "[")
		openAt = 1;
	else if (expr.Size() >= 6 &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == "[")
		openAt = 3;
	else
		return false;
	return FindCloseBracket(expr, openAt, closeAt);
}

bool ClassIndexFieldName(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &fieldType)
{
	fieldType = {};
	ehs::UInt_64 close = 0;
	if (!ClassIndexAccessShape(expr, close) || close + 3 != expr.Size())
		return false;
	if (expr[close + 1].GetValue() != "." && expr[close + 1].GetValue() != "->")
		return false;
	if (expr[close + 2].GetType() != TokenT::IDENTIFIER)
		return false;

	ehs::Str_8 className;
	ehs::Array<Token> indexExpr(&expr[0], close + 1);
	if (!ExprYieldsClass(compiler, locals, indexExpr, className))
		return false;
	Symbol *member = FindMember(compiler, className, expr[close + 2].GetValue());
	if (!member)
		return false;
	fieldType = member->GetValueType();
	return fieldType.Size() != 0;
}

bool BindClassIndexExpr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &objName, ehs::Str_8 &className)
{
	objName = {};
	className = {};
	if (expr.Size() < 4 || expr[expr.Size() - 1].GetValue() != "]")
		return false;

	ehs::Str_8 recv;
	ehs::Str_8 member;
	ehs::UInt_64 indexAt = 0;
	if (expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "[")
	{
		recv = expr[0].GetValue();
		indexAt = 2;
		LocalVar *local = FindLocal(locals, recv);
		if (LocalIsClassArray(compiler, local))
		{
			if (TypeNameIsArray(local->typeName) && local->typeName != "[]")
				className = ehs::Str_8(&local->typeName[0], local->typeName.Size() - 2);
			else
				className = local->typeName;
		}
		else if (g_stmtThisType.Size())
		{
			Symbol *mem = FindMember(compiler, g_stmtThisType, recv);
			if (mem && FindClassByName(compiler, mem->GetValueType()))
			{
				member = recv;
				recv = ehs::Str_8("this");
				className = mem->GetValueType();
			}
		}
	}
	else if (expr.Size() >= 6 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == "[")
	{
		recv = expr[0].GetValue();
		member = expr[2].GetValue();
		indexAt = 4;
		ehs::Str_8 owner = g_stmtThisType;
		if (recv != "this")
		{
			LocalVar *obj = FindLocal(locals, recv);
			if (!obj)
				return false;
			owner = obj->typeName;
		}
		Symbol *mem = FindMember(compiler, owner, member);
		if (!mem || !FindClassByName(compiler, mem->GetValueType()))
			return false;
		className = mem->GetValueType();
	}
	if (!className.Size() || !indexAt || !IndexEndsExpr(expr, indexAt - 1))
		return false;

	ehs::Array<Token> indexExpr(&expr[indexAt], expr.Size() - indexAt - 1);
	if (member.Size())
	{
		ehs::UInt_32 elem = 1;
		if (!EmitMemberIndexAddrToRax(compiler, text, lang, locals, recv, member, indexExpr,
			g_stmtThisType, elem))
			return false;
	}
	else if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, recv, indexExpr))
		return false;

	ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill)
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	objName = ehs::Str_8("$cidx") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar tmp;
	tmp.name = objName;
	tmp.typeName = className;
	tmp.offset = spill;
	tmp.size = 8;
	tmp.isPtr = true;
	locals.Push((LocalVar &&)tmp);
	return true;
}

bool MemberIsClassPointer(Compiler *compiler, Symbol *member)
{
	if (!member || member->IsArray())
		return false;
	Symbol *cls = FindClassByName(compiler, member->GetValueType());
	if (!cls)
		return false;
	if (member->GetReturnKind() != ReturnKind::UNKNOWN)
		return member->GetReturnKind() == ReturnKind::POINTER;
	/* A library older than format 7. */
	ehs::UInt_64 classSize = cls->GetSize() ? cls->GetSize() : 8;
	return member->GetSize() == 8 && classSize != 8;
}

bool SpillClassReceiver(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, ehs::Str_8 &objName)
{
	ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill)
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	objName = ehs::Str_8("$cchn") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar tmp;
	tmp.name = objName;
	tmp.typeName = className;
	tmp.offset = spill;
	tmp.size = 8;
	tmp.isPtr = true;
	locals.Push((LocalVar &&)tmp);
	return true;
}

bool BindClassPrefixExpr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &objName, ehs::Str_8 &className)
{
	objName = {};
	className = {};
	if (!expr.Size())
		return false;

	if (expr.Size() == 1 && expr[0].GetType() == TokenT::IDENTIFIER)
	{
		objName = expr[0].GetValue();
		if (objName == "this")
		{
			className = g_stmtThisType;
			return className.Size() != 0;
		}
		LocalVar *local = FindLocal(locals, objName);
		if (!local)
			BindGlobalClassReceiver(compiler, text, locals, objName);
		local = FindLocal(locals, objName);
		if (local && FindClassByName(compiler, local->typeName))
		{
			className = local->typeName;
			return true;
		}
		return false;
	}

	PathType path;
	const bool general = GeneralPath(compiler, lang, locals, expr, path);
	/* o.Method(...), or a function that returns a pointer. */
	const bool call = !general && expr[expr.Size() - 1].GetValue() == ")" &&
		PathTypeOf(compiler, lang, locals, expr, path) && FindClassByName(compiler, path.typeName) &&
		(path.kind == PathKind::POINTER || expr[1].GetValue() == "." || expr[1].GetValue() == "->");
	if (general || call)
	{
		if (path.kind == PathKind::ARRAY || !FindClassByName(compiler, path.typeName))
			return false;
		className = path.typeName;
		if (!EmitPathBase(compiler, text, lang, locals, expr) ||
			!SpillClassReceiver(compiler, text, locals, className, objName))
			return false;
		locals[locals.Size() - 1].pointeeConst = path.kind == PathKind::POINTER ? path.pointeeConst : path.isConst;
		return true;
	}

	if (expr.Size() >= 4 && expr[expr.Size() - 1].GetValue() == "]" &&
		BindClassIndexExpr(compiler, text, lang, locals, expr, objName, className))
		return true;

	ehs::Str_8 callName;
	ehs::UInt_64 nameEnd = 0;
	if (ParseCallName(compiler, expr, 0, callName, nameEnd) && nameEnd < expr.Size() &&
		expr[nameEnd].GetValue() == "(")
	{
		ehs::UInt_64 close = 0;
		if (MatchCallParens(expr, nameEnd, close) && close + 1 == expr.Size())
		{
			if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
				return false;
			if (FindClassByName(compiler, callName))
				className = callName;
			else
			{
				Symbol *fn = FindFunctionByCallName(compiler, callName);
				if (!fn || !FnYieldsClass(compiler, fn))
					return false;
				className = fn->GetValueType();
			}
			return SpillClassReceiver(compiler, text, locals, className, objName);
		}
	}

	ehs::SInt_64 sep = -1;
	ehs::SInt_32 depth = 0;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if (v == ")" || v == "]")
			--depth;
		else if (depth == 0 && (v == "." || v == "->"))
			sep = (ehs::SInt_64)i;
	}
	if (sep <= 0 || (ehs::UInt_64)sep + 1 >= expr.Size() || expr[(ehs::UInt_64)sep + 1].GetType() != TokenT::IDENTIFIER)
		return false;
	if ((ehs::UInt_64)sep + 2 != expr.Size())
		return false;

	ehs::Array<Token> prefix(&expr[0], (ehs::UInt_64)sep);
	ehs::Str_8 parentObj;
	ehs::Str_8 parentClass;
	if (!BindClassPrefixExpr(compiler, text, lang, locals, prefix, parentObj, parentClass))
		return false;
	Symbol *member = FindMember(compiler, parentClass, expr[(ehs::UInt_64)sep + 1].GetValue());
	if (!member || !FindClassByName(compiler, member->GetValueType()))
		return false;
	className = member->GetValueType();
	if (MemberIsClassPointer(compiler, member))
	{
		if (!EmitMemberLoadToRax(compiler, text, lang, locals, parentObj, expr[(ehs::UInt_64)sep + 1].GetValue(),
			g_stmtThisType))
			return false;
	}
	else
	{
		if (!EmitMemberAddrToRax(compiler, text, locals, parentObj, expr[(ehs::UInt_64)sep + 1].GetValue(),
			g_stmtThisType, nullptr))
			return false;
	}
	return SpillClassReceiver(compiler, text, locals, className, objName);
}

bool TryCompileMemberChainToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, bool *recognized)
{
	if (recognized)
		*recognized = false;
	if (expr.Size() < 3)
		return false;
	ehs::SInt_64 sep = -1;
	ehs::SInt_32 depth = 0;
	ehs::UInt_64 hops = 0;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if (v == ")" || v == "]")
			--depth;
		else if (depth == 0 && (v == "." || v == "->"))
		{
			sep = (ehs::SInt_64)i;
			++hops;
		}
	}
	if (sep <= 0 || (ehs::UInt_64)sep + 1 >= expr.Size() || (ehs::UInt_64)sep + 2 != expr.Size())
		return false;
	if (expr[(ehs::UInt_64)sep + 1].GetType() != TokenT::IDENTIFIER)
		return false;
	if (hops == 1 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() != "[")
		return false;

	ehs::Array<Token> prefix(&expr[0], (ehs::UInt_64)sep);
	ehs::Str_8 objName;
	ehs::Str_8 className;
	if (!BindClassPrefixExpr(compiler, text, lang, locals, prefix, objName, className))
		return false;
	if (recognized)
		*recognized = true;
	return EmitMemberLoadToRax(compiler, text, lang, locals, objName, expr[(ehs::UInt_64)sep + 1].GetValue(),
		g_stmtThisType);
}

bool TryCompileIndexOverloadToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (expr.Size() < 4 || expr[0].GetType() != TokenT::IDENTIFIER || !IndexEndsExpr(expr, 1))
		return false;
	LocalVar *local = FindLocal(locals, expr[0].GetValue());
	if (!local)
		BindGlobalClassReceiver(compiler, text, locals, expr[0].GetValue());
	local = FindLocal(locals, expr[0].GetValue());
	if (!local || !FindClassByName(compiler, local->typeName) || LocalIsClassArray(compiler, local))
		return false;
	ehs::Array<Token> indexExpr(&expr[2], expr.Size() - 3);
	Symbol *method = ClassOperatorFor(compiler, lang, locals, local->typeName, ehs::Str_8("[]"), indexExpr);
	if (!method)
		return false;
	ehs::Vector<ehs::Vector<Token>> args;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, expr[0].GetValue()));
	args.Push((ehs::Vector<Token> &&)thisArg);
	ehs::Vector<Token> idx;
	for (ehs::UInt_64 i = 0; i < indexExpr.Size(); ++i)
		idx.Push(indexExpr[i]);
	args.Push((ehs::Vector<Token> &&)idx);
	return EmitVirtualInstanceCall(compiler, text, lang, locals, expr[0].GetValue(), local->typeName, method, args);
}

bool EmitLValueAddrToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	PathType path;
	if (GeneralPath(compiler, lang, locals, expr, path))
		return EmitPathSlot(compiler, text, lang, locals, expr);
	if (expr.Size() == 1 && expr[0].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		if (local)
		{
			if (local->isRef || local->isPtr)
			{
				EmitLoadLocalRax64(text, local->offset);
				return true;
			}
			if (EmitIsAArch64())
				A64_EmitLeaLocal(text, 0, local->offset);
			else
			{
				EmitU8(text, 0x48);
				EmitU8(text, 0x8D);
				EmitRbpDisp(text, 0, local->offset);
			}
			return true;
		}
		Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
		if (global)
			return EmitLoadGlobalAddrToRax(compiler, text, global);
		return false;
	}
	if (expr.Size() == 3 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER)
		return EmitMemberAddrToRax(compiler, text, locals, expr[0].GetValue(), expr[2].GetValue(), g_stmtThisType,
			nullptr);
	if (expr.Size() >= 4 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "[" &&
		IndexEndsExpr(expr, 1))
	{
		ehs::Array<Token> indexExpr(&expr[2], expr.Size() - 3);
		return EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), indexExpr);
	}
	if (expr.Size() >= 6 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "." || expr[1].GetValue() == "->") &&
		expr[2].GetType() == TokenT::IDENTIFIER && expr[3].GetValue() == "[")
	{
		ehs::UInt_64 closeAt = 0;
		if (!FindCloseBracket(expr, 3, closeAt) || closeAt + 1 != expr.Size() || closeAt <= 4)
			return false;
		ehs::Array<Token> indexExpr(&expr[4], closeAt - 4);
		ehs::UInt_32 elem = 1;
		return EmitMemberIndexAddrToRax(compiler, text, lang, locals, expr[0].GetValue(),
			expr[2].GetValue(), indexExpr, g_stmtThisType, elem);
	}
	if (expr.Size() == 2 && expr[0].GetValue() == "*" && PathTypeOf(compiler, lang, locals, expr, path))
		return EmitPathSlot(compiler, text, lang, locals, expr);
	/* o.inner.value */
	if (expr.Size() > 3 && expr[expr.Size() - 1].GetType() == TokenT::IDENTIFIER &&
		PathTypeOf(compiler, lang, locals, expr, path))
		return EmitPathSlot(compiler, text, lang, locals, expr);
	return false;
}

static ehs::Str_8 IndexedTypeName(const ehs::Str_8 &typeName)
{
	if (typeName == "[]" || typeName == "*")
		return ehs::Str_8("UInt_8");
	if (TypeNameIsArray(typeName))
		return ehs::Str_8(&typeName[0], typeName.Size() - 2);
	return typeName;
}

/* Type of an expression that EmitLValueAddrToRax can address. An operator [] result is not one. */
bool LValueTypeName(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &typeName)
{
	typeName = {};
	PathType path;
	if (GeneralPath(compiler, nullptr, locals, expr, path) || (expr.Size() > 3 &&
		expr[expr.Size() - 1].GetType() == TokenT::IDENTIFIER && PathTypeOf(compiler, nullptr, locals, expr, path)))
	{
		if (path.kind != PathKind::VALUE)
			return false;
		typeName = path.typeName;
		return true;
	}
	if (!expr.Size() || expr[0].GetType() != TokenT::IDENTIFIER)
		return false;

	LocalVar *local = FindLocal(locals, expr[0].GetValue());
	Symbol *global = local ? nullptr : FindGlobalVariable(compiler, expr[0].GetValue());
	if (expr.Size() == 1)
	{
		if (local && !local->isStatic)
			typeName = local->typeName;
		else if (global)
			typeName = global->GetValueType();
		return typeName.Size() != 0;
	}

	if (expr[1].GetValue() == "[")
	{
		if (expr.Size() < 4 || !IndexEndsExpr(expr, 1))
			return false;
		if (local && !local->isStatic && (local->isPtr || TypeNameIsArray(local->typeName)) &&
			!LocalIsClassObject(compiler, local) && !local->isRef)
			typeName = IndexedTypeName(local->typeName);
		return typeName.Size() != 0;
	}

	if (expr.Size() < 3 || (expr[1].GetValue() != "." && expr[1].GetValue() != "->") ||
		expr[2].GetType() != TokenT::IDENTIFIER)
		return false;
	ehs::Str_8 owner = expr[0].GetValue() == "this" ? g_stmtThisType : (local ? local->typeName : ehs::Str_8());
	Symbol *member = owner.Size() ? FindMember(compiler, owner, expr[2].GetValue()) : nullptr;
	if (!member || expr.Size() != 3 ||
		(FindClassByName(compiler, member->GetValueType()) && !MemberIsClassValue(compiler, member)))
		return false;
	typeName = member->GetValueType();
	return typeName.Size() != 0;
}

/* Address of the argument, or of a temporary that lives until the end of the enclosing scope. */
bool EmitConstRefArgToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &paramType, const ehs::Vector<Token> &arg)
{
	if (!arg.Size())
		return false;
	ehs::Array<Token> expr(&arg[0], arg.Size());
	ehs::Str_8 argType;
	const bool lvalue = LValueTypeName(compiler, locals, expr, argType);

	Symbol *paramClass = FindClassByName(compiler, paramType);
	if (paramClass)
	{
		Symbol *argClass = lvalue ? FindClassByName(compiler, argType) : nullptr;
		if (argClass && ClassIsOrDerivesFrom(compiler, argClass, paramClass))
			return EmitLValueAddrToRax(compiler, text, lang, locals, expr);
		if (!argClass && ExprYieldsClass(compiler, locals, expr, argType))
			argClass = FindClassByName(compiler, argType);
		if (argClass && ClassIsOrDerivesFrom(compiler, argClass, paramClass))
		{
			bool named = false;
			bool moved = false;
			ehs::Str_8 name;
			return MaterializeClassPtr(compiler, text, lang, locals, expr, named, name, moved);
		}
		if (SelectConvertingCtor(compiler, lang, locals, paramType, arg))
		{
			ehs::Vector<ehs::Vector<Token>> ctorArgs;
			ctorArgs.Push(arg);
			return CompileClassCtorToRax(compiler, text, lang, locals, paramType, ctorArgs);
		}
		bool converted = false;
		if (argClass && !TryConvertExprTo(compiler, text, lang, locals, expr, paramType, false, false, converted))
			return false;
		if (!converted)
			LangErr("Cannot convert the argument to 'Const " + paramType + " &'.");
		return converted;
	}

	if (lvalue && argType == paramType)
		return EmitLValueAddrToRax(compiler, text, lang, locals, expr);

	bool converted = false;
	if (!TryConvertExprTo(compiler, text, lang, locals, expr, paramType, false, false, converted))
		return false;
	if (!converted)
	{
		if (!EmitArgExprToRax(compiler, text, lang, locals, arg))
			return false;
		ConvertRaxFromExpr(compiler, text, lang, locals, expr, paramType);
	}
	ehs::UInt_32 slot = AllocFrameSlots(1);
	if (!slot)
		return false;
	EmitStoreLocalFromRax(text, slot, 8);
	EmitLeaRaxLocal(text, slot);
	return true;
}

/* An object stored inside another object, not a pointer to one and not an array. */
bool MemberIsClassValue(Compiler *compiler, Symbol *member)
{
	if (!member || member->GetType() != SymbolType::MEMBER || member->IsArray() || !FindClassByName(compiler, member->GetValueType()) ||
		MemberIsClassPointer(compiler, member))
		return false;
	return true;
}

static bool MemberIsPointer(Compiler *compiler, const Language *lang, Symbol *member)
{
	if (member->IsArray())
		return false;
	if (member->GetReturnKind() != ReturnKind::UNKNOWN)
		return member->GetReturnKind() == ReturnKind::POINTER;
	/* A library older than format 7. */
	if (FindClassByName(compiler, member->GetValueType()))
		return MemberIsClassPointer(compiler, member);
	return member->GetSize() == 8 && lang && PrimitiveSize(lang, member->GetValueType()) != 8;
}

static ehs::Array<Token> ThisMemberPath(const Token &name)
{
	ehs::Array<Token> path;
	path.Push(Token(TokenT::IDENTIFIER, ehs::Str_8("this")));
	path.Push(Token(TokenT::COMPOUND_OPERATOR, ehs::Str_8("->")));
	path.Push(name);
	return path;
}

/* Index of the bracket that the last token closes. */
static bool OpenOfLastBracket(const ehs::Array<Token> &expr, ehs::UInt_64 &open)
{
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = expr.Size(); i > 0; --i)
	{
		const ehs::Str_8 &v = expr[i - 1].GetValue();
		if (v == ")" || v == "]")
			++depth;
		else if ((v == "(" || v == "[") && --depth == 0)
		{
			open = i - 1;
			return true;
		}
	}
	return false;
}

static ehs::Array<Token> FirstTokens(const ehs::Array<Token> &expr, ehs::UInt_64 count)
{
	return ehs::Array<Token>(&expr[0], count);
}

ehs::UInt_32 PathElemBytes(Compiler *compiler, const Language *lang, const PathType &type)
{
	return TypeAllocSize(compiler, lang, type.typeName);
}

/* Types a path without emitting code: name, this, *ptr, path.member, path[index], Call(), path.Call(). */
static bool GlobalPathType(Compiler *compiler, const Language *lang, Symbol *global, PathType &out)
{
	out.isConst = global->IsConst();
	if (GlobalIsPointer(global))
	{
		out.kind = PathKind::POINTER;
		out.typeName = global->GetValueType();
		out.pointeeConst = global->IsPointeeConst();
		out.general = true;
		out.viaPath = true;
		return true;
	}
	if (TypeNameIsArray(global->GetValueType()))
	{
		out.kind = PathKind::ARRAY;
		out.typeName = IndexedTypeName(global->GetValueType());
		out.general = GlobalIsClassArray(compiler, global);
		const ehs::UInt_32 elem = PathElemBytes(compiler, lang, out);
		out.count = global->GetSize() / (elem ? elem : 1);
		return true;
	}
	out.typeName = global->GetValueType();
	return GlobalIsClassObject(compiler, global);
}

/* The variable that Scope::name or Class.name names. An enum constant has no storage and is not one. */
static Symbol *ScopedGlobal(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr)
{
	ehs::Str_8 name;
	ehs::UInt_64 after = 0;
	if (expr.Size() == 3 && expr[1].GetValue() == "." && TokenIsName(expr[0]) && TokenIsName(expr[2]) &&
		!FindLocal(locals, expr[0].GetValue()) && FindClassByName(compiler, expr[0].GetValue()))
	{
		Symbol *stat = FindStaticMember(compiler, expr[0].GetValue(), expr[2].GetValue());
		return stat && stat->GetAddress() != 18446744073709551615ull ? stat : nullptr;
	}
	if (expr.Size() < 3 || expr[expr.Size() - 2].GetValue() != "::" ||
		!ParseColonQualifiedName(expr, 0, name, after, false) || after != expr.Size())
		return nullptr;
	Symbol *global = FindGlobalVariable(compiler, name);
	return global && global->GetAddress() != 18446744073709551615ull ? global : nullptr;
}

static ehs::Str_8 OverloadGroup(Compiler *compiler, const Symbol &fn)
{
	return ClassOwnerOf(compiler, fn.GetName()).Size() ? CallableShortName(fn.GetName()) :
		StripOverloadSuffix(fn.GetName());
}

static void CollectMixedOverloads(Compiler *compiler)
{
	while (g_mixedOverloads.Size())
		g_mixedOverloads.Pop();
	const ehs::Array<Symbol> &symbols = *compiler->GetSymbols();
	std::unordered_map<std::string, const Symbol *> first;
	for (ehs::UInt_64 i = 0; i < symbols.Size(); ++i)
	{
		if (symbols[i].GetType() != SymbolType::FUNCTION && symbols[i].GetType() != SymbolType::METHOD)
			continue;
		const ehs::Str_8 group = OverloadGroup(compiler, symbols[i]);
		if (!group.Size())
			continue;
		const auto at = first.emplace(std::string(&group[0], group.Size()), &symbols[i]);
		const Symbol *other = at.first->second;
		if (at.second || !other || (other->GetValueType() == symbols[i].GetValueType() &&
			other->GetReturnKind() == symbols[i].GetReturnKind()))
			continue;
		at.first->second = nullptr;
		g_mixedOverloads.Push(CallableShortName(symbols[i].GetName()));
	}
}

/* The overload that the call whose '(' is at open selects. fn is the first function of that name. */
static Symbol *CalledOverload(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::UInt_64 open, Symbol *fn, const ehs::Str_8 &callName, const ehs::Str_8 &className)
{
	if (!fn || !g_mixedOverloads.Size())
		return fn;
	const ehs::Str_8 shortName = CallableShortName(fn->GetName());
	bool mixed = false;
	for (ehs::UInt_64 i = 0; i < g_mixedOverloads.Size() && !mixed; ++i)
		mixed = g_mixedOverloads[i] == shortName;
	if (!mixed)
		return fn;
	ehs::Vector<ehs::Vector<Token>> args;
	CollectCallArgs(expr, open, expr.Size() - 1, args);
	const bool quiet = g_overloadQuiet;
	const bool constError = g_overloadConstError;
	g_overloadQuiet = true;
	Symbol *match = className.Size() ? FindClassMethodOverload(compiler, lang ? lang : g_pathLang, locals, className, callName, args) :
		ResolveFunctionOverload(compiler, lang ? lang : g_pathLang, locals, callName, args);
	g_overloadQuiet = quiet;
	g_overloadConstError = constError;
	return match ? match : fn;
}

static bool PointerCastType(const Language *lang, const ehs::Array<Token> &expr, PathType &out)
{
	if (expr.Size() < 4 || expr[0].GetValue() != "(")
		return false;
	ehs::SInt_32 depth = 0;
	ehs::SInt_64 close = -1;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		if (expr[i].GetValue() == "(")
			++depth;
		else if (expr[i].GetValue() == ")")
		{
			--depth;
			if (!depth)
			{
				close = (ehs::SInt_64)i;
				break;
			}
		}
	}
	ehs::Str_8 castType;
	bool ptrCast = false, valueCast = false;
	if (close < 1 || (ehs::UInt_64)close + 1 >= expr.Size() ||
		!ParseCStyleCast(lang, expr, close, castType, ptrCast, valueCast) || !ptrCast || !IsUnaryExpr(expr))
		return false;
	out = PathType();
	out.kind = PathKind::POINTER;
	out.typeName = castType;
	out.general = true;
	out.viaPath = true;
	return true;
}

/* What p points to in p, p + n, p - n and (p + n). */
static bool PointerExprType(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, PathType &out)
{
	if (PathTypeOf(compiler, lang, locals, expr, out))
		return out.kind != PathKind::VALUE;
	if (PointerCastType(lang ? lang : g_pathLang, expr, out))
		return true;
	{
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(lang ? lang : g_pathLang, expr, target, inc, post))
			return StepTypeOf(compiler, lang, locals, target, out) && out.kind == PathKind::POINTER;
	}
	ehs::UInt_64 open = 0;
	if (expr.Size() > 2 && expr[0].GetValue() == "(" && expr[expr.Size() - 1].GetValue() == ")" &&
		OpenOfLastBracket(expr, open) && !open)
		return PointerExprType(compiler, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 2), out);
	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	return SplitBinaryExpr(expr, lhs, rhs, op) && (op == "+" || op == "-") &&
		PointerExprType(compiler, lang, locals, lhs, out);
}

bool PathTypeOf(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, PathType &out)
{
	out = PathType();
	if (!expr.Size())
		return false;
	if (!lang)
		lang = g_pathLang;

	const Token &last = expr[expr.Size() - 1];
	if (PointerCastType(lang, expr, out))
		return true;

	if (expr.Size() == 1)
	{
		if (last.GetType() != TokenT::IDENTIFIER)
			return false;
		const ehs::Str_8 &name = last.GetValue();
		if (name == "this")
		{
			out.typeName = g_stmtThisType;
			out.kind = PathKind::POINTER;
			out.isConst = true;
			out.pointeeConst = g_thisConst && !g_inConstructor;
			return out.typeName.Size() != 0;
		}
		LocalVar *local = FindLocal(locals, name);
		if (local)
		{
			if ((local->isStatic && !local->isPtr) || local->isFnPtr)
				return false;
			out.isConst = local->isConst;
			out.general = out.viaPath = local->isStatic;
			if (TypeNameIsArray(local->typeName) || local->typeName == "*")
			{
				out.kind = local->typeName == "*" ? PathKind::POINTER : PathKind::ARRAY;
				out.typeName = IndexedTypeName(local->typeName);
			}
			else
			{
				out.typeName = local->typeName;
				if (local->isPtr && !local->isRef && !local->isClassVal && !local->isGlobalObj)
				{
					out.kind = PathKind::POINTER;
					out.pointeeConst = local->pointeeConst;
				}
			}
			return out.typeName.Size() != 0;
		}
		Symbol *global = FindGlobalVariable(compiler, name);
		if (!global && g_stmtThisType.Size())
			global = FindStaticMember(compiler, g_stmtThisType, name);
		if (global)
			return GlobalPathType(compiler, lang, global, out);
		if (!g_stmtThisType.Size() || !FindLocal(locals, ehs::Str_8("this")))
			return false;
		return PathTypeOf(compiler, lang, locals, ThisMemberPath(last), out);
	}

	if (expr.Size() > 4 && expr[0].GetValue() == "*" && expr[1].GetValue() == "(" && last.GetValue() == ")")
	{
		ehs::UInt_64 inner = 0;
		PathType ptr;
		if (!OpenOfLastBracket(expr, inner) || inner != 1 ||
			!PointerExprType(compiler, lang, locals, ehs::Array<Token>(&expr[2], expr.Size() - 3), ptr))
			return false;
		out.typeName = ptr.typeName;
		out.isConst = ptr.kind == PathKind::POINTER ? ptr.pointeeConst : ptr.isConst;
		out.general = true;
		return true;
	}

	if (Symbol *global = ScopedGlobal(compiler, locals, expr))
	{
		GlobalPathType(compiler, lang, global, out);
		out.general = true;
		out.viaPath = true;
		return out.typeName.Size() != 0;
	}

	if (expr.Size() == 2 && expr[0].GetValue() == "*")
	{
		PathType ptr;
		if (last.GetType() != TokenT::IDENTIFIER ||
			!PathTypeOf(compiler, lang, locals, ehs::Array<Token>(&last, 1), ptr) || ptr.kind != PathKind::POINTER)
			return false;
		out.typeName = ptr.typeName;
		out.isConst = ptr.pointeeConst;
		out.general = ptr.general;
		return true;
	}
	/* *o.p, *Scope::p, *Call() and *(Type *)expr */
	if (expr.Size() > 2 && expr[0].GetValue() == "*" && IsUnaryExpr(expr))
	{
		PathType ptr;
		if (!PointerExprType(compiler, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1), ptr))
			return false;
		out.typeName = ptr.typeName;
		out.isConst = ptr.kind == PathKind::POINTER ? ptr.pointeeConst : ptr.isConst;
		out.general = true;
		return true;
	}

	PathType prefix;
	if (last.GetType() == TokenT::IDENTIFIER)
	{
		const ehs::Str_8 &sep = expr[expr.Size() - 2].GetValue();
		if (expr.Size() < 3 || (sep != "." && sep != "->") || (expr.Size() == 4 && expr[0].GetValue() == "*") ||
			!PathTypeOf(compiler, lang, locals, FirstTokens(expr, expr.Size() - 2), prefix) ||
			prefix.kind == PathKind::ARRAY)
			return false;
		Symbol *member = FindClassByName(compiler, prefix.typeName) ?
			FindMember(compiler, prefix.typeName, last.GetValue()) : nullptr;
		if (!member || !member->GetValueType().Size())
			return false;
		out.typeName = member->GetValueType();
		out.general = prefix.general || prefix.viaPath;
		out.isConst = (prefix.kind == PathKind::POINTER ? prefix.pointeeConst : prefix.isConst) ||
			(member->IsConst() && !g_inConstructor);
		if (member->IsArray())
		{
			out.kind = PathKind::ARRAY;
			if (member->GetReturnKind() == ReturnKind::POINTER)
				out.typeName += "*";
			const ehs::UInt_32 elem = TypeNameEndsPointer(out.typeName) ? 8 : PathElemBytes(compiler, lang, out);
			out.count = member->GetSize() / (elem ? elem : 1);
			out.general = true;
		}
		else if (MemberIsPointer(compiler, lang, member))
		{
			out.kind = PathKind::POINTER;
			out.pointeeConst = member->IsPointeeConst();
		}
		return true;
	}

	ehs::UInt_64 open = 0;
	if (last.GetType() == TokenT::ENCAPSULATOR || last.GetValue() == "]" || last.GetValue() == ")")
	{
		if (!OpenOfLastBracket(expr, open))
			return false;
	}
	else
		return false;

	if (last.GetValue() == "]")
	{
		if (!open || open + 2 >= expr.Size() || (open == 2 && expr[0].GetValue() == "*") ||
			!PathTypeOf(compiler, lang, locals, FirstTokens(expr, open), prefix))
			return false;
		if (prefix.kind == PathKind::VALUE)
		{
			/* operator[] that returns the address of its element */
			Symbol *op = FindClassByName(compiler, prefix.typeName) ?
				ClassOperatorFor(compiler, lang, locals, prefix.typeName, ehs::Str_8("[]"),
					ehs::Array<Token>(&expr[open + 1], expr.Size() - open - 2)) : nullptr;
			FnRetInfo *info = op ? FindFnRet(op->GetName()) : nullptr;
			if (op && FnReturnsClass(compiler, op))
			{
				out.typeName = op->GetValueType();
				out.viaPath = out.built = true;
				return true;
			}
			Symbol *conv = !op && FindClassByName(compiler, prefix.typeName) ?
				FindClassPointerConversion(compiler, prefix.typeName) : nullptr;
			if (conv)
			{
				out.typeName = conv->GetValueType();
				out.isConst = conv->IsPointeeConst();
				out.general = out.viaPath = out.converted = true;
				return true;
			}
			if (!info || info->rets.Size() != 1 || (!info->rets[0].reference && !info->rets[0].pointer))
				return false;
			out.typeName = info->rets[0].typeName;
			out.isConst = op->IsPointeeConst();
			out.general = out.viaPath = out.refCall = true;
			return true;
		}
		out.typeName = prefix.typeName;
		out.isConst = prefix.kind == PathKind::POINTER ? prefix.pointeeConst : prefix.isConst;
		const bool simple = open == 1 || (open == 3 && expr[0].GetType() == TokenT::IDENTIFIER);
		out.general = prefix.general || prefix.viaPath || !simple;
		if (prefix.kind == PathKind::ARRAY && TypeNameEndsPointer(prefix.typeName))
		{
			out.kind = PathKind::POINTER;
			out.typeName = ehs::Str_8(&prefix.typeName[0], prefix.typeName.Size() - 1);
			out.pointeeConst = prefix.isConst;
			out.general = true;
		}
		return true;
	}
	if (last.GetValue() != ")")
		return false;

	if (!open)
	{
		if (expr.Size() < 3)
			return false;
		const ehs::Array<Token> inner(&expr[1], expr.Size() - 2);
		if (PathTypeOf(compiler, lang, locals, inner, out))
			return true;
		/* (p + n)->field and (p + n)[i] */
		PathType ptr;
		if (!PointerExprType(compiler, lang, locals, inner, ptr))
		{
			/* (a + b).field, where the operator gives an object */
			out = PathType();
			out.viaPath = out.built = ExprYieldsClass(compiler, locals, inner, out.typeName);
			return out.built;
		}
		out = PathType();
		out.kind = PathKind::POINTER;
		out.typeName = ptr.typeName;
		out.pointeeConst = ptr.kind == PathKind::POINTER ? ptr.pointeeConst : ptr.isConst;
		out.viaPath = true;
		return true;
	}

	/* A call that returns an object or a pointer. */
	Symbol *fn = nullptr;
	bool plainCall = false;
	if (open >= 3 && expr[open - 1].GetType() == TokenT::IDENTIFIER &&
		(expr[open - 2].GetValue() == "." || expr[open - 2].GetValue() == "->"))
	{
		if (!(open == 4 && expr[0].GetValue() == "*") &&
			PathTypeOf(compiler, lang, locals, FirstTokens(expr, open - 2), prefix) &&
			prefix.kind != PathKind::ARRAY && FindClassByName(compiler, prefix.typeName))
			fn = CalledOverload(compiler, lang, locals, expr, open,
				FindClassMethod(compiler, prefix.typeName, expr[open - 1].GetValue()), expr[open - 1].GetValue(),
				prefix.typeName);
	}
	else
	{
		ehs::Str_8 callName;
		ehs::UInt_64 at = 0;
		if (!ParseCallName(compiler, expr, 0, callName, at) || at != open)
			return false;
		fn = CalledOverload(compiler, lang, locals, expr, open, FindFunctionByCallName(compiler, callName), callName, {});
		plainCall = true;
		Symbol *cls = fn ? nullptr : FindClassByName(compiler, callName);
		if (cls)
		{
			out.typeName = cls->GetName();
			out.viaPath = out.built = true;
			return true;
		}
	}
	if (!fn)
		return false;
	out.typeName = fn->GetValueType();
	FnRetInfo *info = FindFnRet(fn->GetName());
	if (!info)
		info = FindFnRetMatch(fn->GetName());
	if (info && info->rets.Size() == 1 && info->rets[0].pointer && out.typeName.Size() && out.typeName != "Void")
	{
		out.kind = PathKind::POINTER;
		out.pointeeConst = fn->IsPointeeConst();
		out.viaPath = plainCall;
		return true;
	}
	if (info && info->rets.Size() == 1 && info->rets[0].reference && out.typeName.Size())
	{
		out.isConst = fn->IsPointeeConst();
		out.general = true;
		out.viaPath = true;
		out.refCall = true;
		return true;
	}
	out.viaPath = out.built = FnReturnsClass(compiler, fn);
	return out.built;
}

/* A path that only EmitPathSlot and EmitPathBase can compile. */
bool GeneralPath(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, PathType &out)
{
	return PathTypeOf(compiler, lang, locals, expr, out) && out.general;
}

ehs::Str_8 PathText(const ehs::Array<Token> &path)
{
	ehs::Str_8 result;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
	{
		const TokenT type = path[i].GetType();
		if (type != TokenT::STRING && type != TokenT::CHARACTER)
		{
			result += path[i].GetValue();
			continue;
		}
		const ehs::Str_8 quote(type == TokenT::STRING ? "\"" : "'");
		const ehs::Str_8 &literal = path[i].GetLiteral();
		result += quote;
		for (ehs::UInt_64 k = 0; k < literal.Size(); ++k)
		{
			const ehs::Char_8 ch = literal[k];
			if (ch == '\n')
				result += "\\n";
			else if (ch == '\t')
				result += "\\t";
			else if (ch == '\r')
				result += "\\r";
			else if (ch == '\0')
				result += "\\0";
			else
				result.Push(ch);
		}
		result += quote;
	}
	return result;
}

/* Calls a function that returns a reference. The address stays in rax. */
static bool EmitRefCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	ehs::UInt_64 open = 0;
	if (!OpenOfLastBracket(expr, open))
		return false;
	if (!open)
		return EmitRefCall(compiler, text, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 2));
	bool recognized = false;
	if (TryCompileMethodCall(compiler, text, lang, locals, expr, &recognized))
		return true;
	ehs::Str_8 callName;
	ehs::UInt_64 at = 0;
	if (recognized || !ParseCallName(compiler, expr, 0, callName, at) || at != open)
		return false;
	ehs::Vector<ehs::Vector<Token>> args;
	CollectCallArgs(expr, open, expr.Size() - 1, args);
	Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);
	return fn && EmitResolvedCall(compiler, text, lang, locals, callName, fn, args);
}

/* Address of the storage that expr names. */
bool EmitPathSlot(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	PathType type;
	if (!PathTypeOf(compiler, lang, locals, expr, type))
		return false;
	const Token &last = expr[expr.Size() - 1];

	if (expr.Size() == 1)
	{
		LocalVar *local = FindLocal(locals, last.GetValue());
		if (!local && FindGlobalVariable(compiler, last.GetValue()) == nullptr &&
			!(g_stmtThisType.Size() && FindStaticMember(compiler, g_stmtThisType, last.GetValue())))
			return EmitPathSlot(compiler, text, lang, locals, ThisMemberPath(last));
		if (type.kind == PathKind::VALUE && FindClassByName(compiler, type.typeName))
			return EmitObjectAddrToRax(compiler, text, locals, last.GetValue());
		if (local && local->isStatic)
			return EmitLoadGlobalAddrToRax(compiler, text, FindGlobalVariable(compiler, local->staticName));
		if (local && type.kind == PathKind::POINTER)
		{
			EmitLeaRaxLocal(text, local->offset);
			return true;
		}
		if (!local && type.general)
		{
			Symbol *global = FindGlobalVariable(compiler, last.GetValue());
			if (!global)
				global = FindStaticMember(compiler, g_stmtThisType, last.GetValue());
			return EmitLoadGlobalAddrToRax(compiler, text, global);
		}
		return EmitLValueAddrToRax(compiler, text, lang, locals, expr);
	}

	if (PointerCastType(lang, expr, type))
		return CompileExpressionToRax(compiler, text, lang, locals, expr);
	if (expr.Size() == 2 && expr[0].GetValue() == "*")
		return EmitPathBase(compiler, text, lang, locals, ehs::Array<Token>(&last, 1));
	if (expr[0].GetValue() == "*")
	{
		const ehs::Array<Token> pointer(&expr[1], expr.Size() - 1);
		ehs::Array<Token> target;
		bool inc = false, post = false;
		if (StepTarget(lang, pointer, target, inc, post))
			return CompileStepToRax(compiler, text, lang, locals, target, inc, post);
	}
	if (expr.Size() > 3 && expr[0].GetValue() == "*" && expr[1].GetValue() != "(")
		return EmitPathBase(compiler, text, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1));
	if (expr.Size() > 4 && expr[0].GetValue() == "*" && expr[1].GetValue() == "(" && last.GetValue() == ")")
		return CompileExpressionToRax(compiler, text, lang, locals, ehs::Array<Token>(&expr[2], expr.Size() - 3));
	if (expr.Size() > 2 && expr[0].GetValue() == "*")
		return EmitPathBase(compiler, text, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 1));
	if (Symbol *global = ScopedGlobal(compiler, locals, expr))
		return CheckSymbolAccess(compiler, global) && EmitLoadGlobalAddrToRax(compiler, text, global);
	if (type.refCall && last.GetValue() == ")")
		return EmitRefCall(compiler, text, lang, locals, expr);

	if (last.GetType() == TokenT::IDENTIFIER)
	{
		const ehs::Array<Token> prefixExpr = FirstTokens(expr, expr.Size() - 2);
		PathType prefix;
		if (!PathTypeOf(compiler, lang, locals, prefixExpr, prefix))
			return false;
		Symbol *member = FindMember(compiler, prefix.typeName, last.GetValue());
		if (!member || !CheckSymbolAccess(compiler, member))
			return false;
		const ehs::UInt_32 offset = (ehs::UInt_32)member->GetAddress();
		if (!EmitPathBase(compiler, text, lang, locals, prefixExpr))
			return false;
		EmitAddRaxImm(text, offset);
		return true;
	}

	ehs::UInt_64 open = 0;
	if (!OpenOfLastBracket(expr, open))
		return false;
	if (last.GetValue() == "]" && type.refCall)
	{
		ehs::Str_8 objName, className;
		if (!BindClassPrefixExpr(compiler, text, lang, locals, FirstTokens(expr, open), objName, className))
			return false;
		Symbol *op = ClassOperatorFor(compiler, lang, locals, className, ehs::Str_8("[]"),
			ehs::Array<Token>(&expr[open + 1], expr.Size() - open - 2));
		ehs::Vector<Token> thisArg, index;
		thisArg.Push(Token(TokenT::IDENTIFIER, objName));
		for (ehs::UInt_64 i = open + 1; i + 1 < expr.Size(); ++i)
			index.Push(expr[i]);
		ehs::Vector<ehs::Vector<Token>> args;
		args.Push((ehs::Vector<Token> &&)thisArg);
		args.Push((ehs::Vector<Token> &&)index);
		return EmitVirtualInstanceCall(compiler, text, lang, locals, objName, className, op, args);
	}
	if (last.GetValue() == "]")
	{
		if (type.converted)
		{
			ehs::Str_8 objName, className;
			if (!BindClassPrefixExpr(compiler, text, lang, locals, FirstTokens(expr, open), objName, className))
				return false;
			ehs::Vector<Token> thisArg;
			thisArg.Push(Token(TokenT::IDENTIFIER, objName));
			ehs::Vector<ehs::Vector<Token>> args;
			args.Push((ehs::Vector<Token> &&)thisArg);
			if (!EmitVirtualInstanceCall(compiler, text, lang, locals, objName, className,
				FindClassPointerConversion(compiler, className), args))
				return false;
		}
		else if (!EmitPathBase(compiler, text, lang, locals, FirstTokens(expr, open)))
			return false;
		const ehs::UInt_32 baseOff = AllocFrameSlots(1);
		const ehs::UInt_32 indexOff = AllocFrameSlots(1);
		if (!baseOff || !indexOff)
			return false;
		EmitStoreLocalFromRax(text, baseOff, 8);
		if (!EmitIndexToRax(compiler, text, lang, locals,
			ehs::Array<Token>(&expr[open + 1], expr.Size() - open - 2)))
			return false;
		PathType indexedPrefix;
		ehs::UInt_32 scale = PathElemBytes(compiler, lang, type);
		if (PathTypeOf(compiler, lang, locals, FirstTokens(expr, open), indexedPrefix) &&
			indexedPrefix.kind == PathKind::ARRAY && TypeNameEndsPointer(indexedPrefix.typeName))
			scale = 8;
		EmitScaleRax(text, scale);
		EmitStoreLocalFromRax(text, indexOff, 8);
		EmitAddLocalToRax(text, baseOff);
		return true;
	}
	if (!open)
		return EmitPathSlot(compiler, text, lang, locals, ehs::Array<Token>(&expr[1], expr.Size() - 2));
	/* Only a returned object has an address. */
	return type.kind == PathKind::VALUE && CompileExpressionToRax(compiler, text, lang, locals, expr);
}

/* Address of the object or first element: the value of a pointer, or the address of anything else. */
bool EmitPathBase(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	PathType type;
	if (!PathTypeOf(compiler, lang, locals, expr, type))
		return false;
	if (type.kind == PathKind::POINTER && expr.Size() == 1 && expr[0].GetValue() == "this")
		return EmitObjectAddrToRax(compiler, text, locals, ehs::Str_8("this"));
	if (type.built)
		return CompileExpressionToRax(compiler, text, lang, locals, expr);
	/* The value of a call is already the address. */
	ehs::UInt_64 open = 0;
	if (!type.refCall && expr[0].GetValue() != "*" && expr[expr.Size() - 1].GetValue() == ")" &&
		OpenOfLastBracket(expr, open) && open)
		return CompileExpressionToRax(compiler, text, lang, locals, expr);
	if (type.viaPath && type.kind == PathKind::POINTER && expr[0].GetValue() == "(" &&
		expr[expr.Size() - 1].GetValue() == ")")
		return CompileExpressionToRax(compiler, text, lang, locals, expr);
	if (type.kind == PathKind::POINTER && PointerCastType(lang, expr, type))
		return CompileExpressionToRax(compiler, text, lang, locals, expr);
	if (!EmitPathSlot(compiler, text, lang, locals, expr))
		return false;
	if (type.kind == PathKind::POINTER)
		EmitLoadRaxDisp(text, 8);
	return true;
}

bool EmitPathToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, const PathType &type)
{
	if (type.kind != PathKind::VALUE || FindClassByName(compiler, type.typeName))
		return EmitPathBase(compiler, text, lang, locals, expr);
	if (!EmitPathSlot(compiler, text, lang, locals, expr))
		return false;
	EmitLoadRaxDisp(text, (ehs::UInt_8)PathElemBytes(compiler, lang, type));
	return true;
}

static bool IsStepOperator(const Token &tok)
{
	return (tok.GetType() == TokenT::UNARY_OPERATOR || tok.GetType() == TokenT::COMPOUND_OPERATOR) &&
		(tok.GetValue() == "++" || tok.GetValue() == "--");
}

/* Splits ++target, --target, target++ and target--. In -n++, *p++ and (UInt_8)n++ the operator in front applies to
   the result, so those are not steps themselves. */
static bool StepTarget(const Language *lang, const ehs::Array<Token> &expr, ehs::Array<Token> &target, bool &inc,
	bool &post)
{
	if (expr.Size() < 2)
		return false;
	const Token &first = expr[0];
	const Token &last = expr[expr.Size() - 1];
	post = !IsStepOperator(first);
	if (post)
	{
		if (!IsStepOperator(last) || first.GetType() == TokenT::UNARY_OPERATOR ||
			first.GetType() == TokenT::COMPOUND_OPERATOR)
			return false;
		if (first.GetValue() == "(")
		{
			ehs::UInt_64 close = 0;
			ehs::Str_8 castType;
			bool ptrCast = false, valueCast = false;
			if (!MatchCallParens(expr, 0, close) ||
				ParseCStyleCast(lang, expr, (ehs::SInt_64)close, castType, ptrCast, valueCast))
				return false;
		}
	}
	if (!IsUnaryExpr(expr))
		return false;
	inc = (post ? last : first).GetValue() == "++";
	target = ehs::Array<Token>(&expr[post ? 0 : 1], expr.Size() - 1);
	while (UnwrapScoreParens(target))
	{
	}
	return target.Size() != 0;
}

/* The variable that a step on a single name changes, when it is not a local or a member of this. */
static Symbol *StepGlobal(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &target)
{
	if (target.Size() != 1 || target[0].GetType() != TokenT::IDENTIFIER || FindLocal(locals, target[0].GetValue()))
		return nullptr;
	Symbol *global = FindGlobalVariable(compiler, target[0].GetValue());
	if (!global && g_stmtThisType.Size())
		global = FindStaticMember(compiler, g_stmtThisType, target[0].GetValue());
	return global && global->GetAddress() != 18446744073709551615ull ? global : nullptr;
}

static bool StepTypeOf(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &target, PathType &out)
{
	if (PathTypeOf(compiler, lang, locals, target, out))
		return true;
	out = PathType();
	if (Symbol *global = StepGlobal(compiler, locals, target))
	{
		out.typeName = global->GetValueType();
		out.isConst = global->IsConst();
		return out.typeName.Size() != 0;
	}
	LocalVar *local = target.Size() == 1 ? FindLocal(locals, target[0].GetValue()) : nullptr;
	if (!local || local->isFnPtr)
		return false;
	out.typeName = local->typeName;
	out.isConst = local->isConst;
	return out.typeName.Size() != 0;
}

static bool EmitStepSlot(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &target)
{
	if (LocalVar *local = target.Size() == 1 ? FindLocal(locals, target[0].GetValue()) : nullptr)
	{
		if (local->isRef)
			EmitLoadLocalRax64(text, local->offset);
		else if (local->isStatic)
			return EmitLoadGlobalAddrToRax(compiler, text, FindGlobalVariable(compiler, local->staticName));
		else
			EmitLeaRaxLocal(text, local->offset);
		return true;
	}
	if (Symbol *global = StepGlobal(compiler, locals, target))
		return CheckSymbolAccess(compiler, global) && EmitLoadGlobalAddrToRax(compiler, text, global);
	return EmitPathSlot(compiler, text, lang, locals, target);
}

/* True for a pointer or a number that a statement may change. Reports anything else. */
static bool CheckStepTarget(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &target, const ehs::Str_8 &op, PathType &type)
{
	const bool typed = StepTypeOf(compiler, lang, locals, target, type);
	if (typed && type.kind == PathKind::VALUE && FindClassByName(compiler, type.typeName))
	{
		LangErr("'" + op + "' on the object '" + PathText(target) + "' has no value. Write it as its own statement.");
		return false;
	}
	if (!typed || type.kind == PathKind::ARRAY || (type.kind == PathKind::VALUE && !lang->GetPrimitive(type.typeName)))
	{
		LangErr("Cannot apply '" + op + "' to '" + PathText(target) + "'.");
		return false;
	}
	return !type.isConst || RejectConstWrite(PathText(target));
}

/* Steps the target once and leaves its new value, or its old one for a postfix operator, in rax. */
static bool CompileStepToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &target, bool inc, bool post)
{
	PathType type;
	if (!CheckStepTarget(compiler, lang, locals, target, inc ? ehs::Str_8("++") : ehs::Str_8("--"), type))
		return false;
	const bool pointer = type.kind == PathKind::POINTER;
	const ehs::UInt_32 elem = PathElemBytes(compiler, lang, type);
	const ehs::UInt_8 size = pointer ? 8 : (ehs::UInt_8)elem;
	const ehs::UInt_8 floatW = pointer ? 0 : TypeFloatWidth(type.typeName);

	if (!EmitStepSlot(compiler, text, lang, locals, target))
		return false;
	const ehs::UInt_32 slotOff = AllocFrameSlots(1);
	const ehs::UInt_32 oldOff = AllocFrameSlots(1);
	const ehs::UInt_32 newOff = AllocFrameSlots(1);
	if (!slotOff || !oldOff || !newOff)
		return false;
	EmitStoreLocalFromRax(text, slotOff, 8);
	EmitLoadRaxDisp(text, size);
	EmitStoreLocalFromRax(text, oldOff, 8);
	if (floatW)
	{
		if (!inc)
			EmitNegateRax(text, floatW);
		EmitFloatAddOne(text, floatW);
		if (!inc)
			EmitNegateRax(text, floatW);
	}
	else if (inc)
		EmitAddRaxImm(text, pointer && elem ? elem : 1);
	else
		EmitSubRaxImm(text, pointer && elem ? elem : 1);
	EmitStoreLocalFromRax(text, newOff, 8);
	EmitLoadLocalRax64(text, slotOff);
	EmitLoadLocalToStoreReg(text, newOff);
	EmitStoreRcxAtRax(text, size);
	if (post)
		EmitLoadLocalRax64(text, oldOff);
	else
	{
		/* The stored value has the width of the target. */
		EmitLoadLocalRax64(text, slotOff);
		EmitLoadRaxDisp(text, size);
	}
	return true;
}

/* items[n++] += x. The target is addressed once, so n steps once. */
static bool EmitStepCompoundAssign(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 &stackSize, const ehs::Array<Token> &lhs, const ehs::Array<Token> &rhs,
	const ehs::Str_8 &op, const ehs::Str_8 &thisType)
{
	PathType type;
	if (!CheckStepTarget(compiler, lang, locals, lhs, op, type) || !EmitPathSlot(compiler, text, lang, locals, lhs))
		return false;
	const ehs::UInt_32 slotOff = AllocFrameSlots(1);
	if (!slotOff)
		return false;
	EmitStoreLocalFromRax(text, slotOff, 8);

	if (type.kind == PathKind::POINTER)
	{
		if (op != "+=" && op != "-=")
		{
			LangErr("Cannot apply '" + op + "' to '" + PathText(lhs) + "'.");
			return false;
		}
		if (!EmitIndexToRax(compiler, text, lang, locals, rhs))
			return false;
		EmitScaleRax(text, PathElemBytes(compiler, lang, type));
		if (op == "-=")
			EmitNegateRax(text, 0);
		const ehs::UInt_32 valueOff = AllocFrameSlots(1);
		if (!valueOff)
			return false;
		EmitStoreLocalFromRax(text, valueOff, 8);
		EmitLoadLocalRax64(text, slotOff);
		EmitLoadRaxDisp(text, 8);
		EmitAddLocalToRax(text, valueOff);
		EmitStoreLocalFromRax(text, valueOff, 8);
		EmitLoadLocalRax64(text, slotOff);
		EmitLoadLocalToStoreReg(text, valueOff);
		EmitStoreRcxAtRax(text, 8);
		return true;
	}

	LocalVar bound;
	bound.name = ehs::Str_8("$cstep") + ehs::Str_8::FromNum(g_classTempSeq++);
	bound.typeName = type.typeName;
	bound.offset = slotOff;
	bound.size = 8;
	bound.isRef = true;
	ehs::Array<Token> rewritten;
	rewritten.Push(Token(TokenT::IDENTIFIER, bound.name));
	rewritten.Push(Token(TokenT::COMPOUND_OPERATOR, op));
	for (ehs::UInt_64 i = 0; i < rhs.Size(); ++i)
		rewritten.Push(rhs[i]);
	locals.Push((LocalVar &&)bound);
	return CompileStatement(compiler, text, lang, locals, stackSize, rewritten, thisType);
}

static bool NamesArray(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &path)
{
	PathType type;
	if (PathTypeOf(compiler, lang, locals, path, type))
		return type.kind == PathKind::ARRAY;
	/* An array that is a static local. */
	const LocalVar *local = path.Size() == 1 ? FindLocal(locals, path[0].GetValue()) : nullptr;
	return local && TypeNameIsArray(local->typeName);
}

/* A character pointer or an array of any type has no compound assignment. */
static bool CheckCompoundTarget(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &lhs, const ehs::Str_8 &op)
{
	if (NamesArray(compiler, lang, locals, lhs))
	{
		LangErr("Cannot apply '" + op + "' to the array '" + PathText(lhs) + "'. Apply it to an element.");
		return false;
	}
	PathType type;
	if (StepTypeOf(compiler, lang, locals, lhs, type) && type.kind == PathKind::POINTER &&
		(type.typeName == "Char_8" || type.typeName == "Char_16" || type.typeName == "Char_32"))
	{
		LangErr("Cannot apply '" + op + "' to the character pointer '" + PathText(lhs) + "'.");
		return false;
	}
	return true;
}

/* target op= value for a number or a pointer. */
static bool EmitValueCompoundAssign(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 &stackSize, const ehs::Array<Token> &lhs, const ehs::Array<Token> &rhs,
	const ehs::Str_8 &op, const ehs::Str_8 &thisType)
{
	for (ehs::UInt_64 i = 0; i < lhs.Size(); ++i)
		if (IsStepOperator(lhs[i]))
			return EmitStepCompoundAssign(compiler, text, lang, locals, stackSize, lhs, rhs, op, thisType);

	ehs::Str_8 baseOp = CompoundAssignBaseOp(op);
	ehs::Array<Token> rewritten;
	for (ehs::UInt_64 i = 0; i < lhs.Size(); ++i)
		rewritten.Push(lhs[i]);
	rewritten.Push(Token(TokenT::UNARY_OPERATOR, ehs::Str_8("=")));
	for (ehs::UInt_64 i = 0; i < lhs.Size(); ++i)
		rewritten.Push(lhs[i]);
	rewritten.Push(Token(baseOp.Size() > 1 ? TokenT::COMPOUND_OPERATOR : TokenT::UNARY_OPERATOR, baseOp));
	/* a -= b - c is a - (b - c). */
	const bool group = !IsUnaryExpr(rhs);
	if (group)
		rewritten.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("(")));
	for (ehs::UInt_64 i = 0; i < rhs.Size(); ++i)
		rewritten.Push(rhs[i]);
	if (group)
		rewritten.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8(")")));
	return CompileStatement(compiler, text, lang, locals, stackSize, rewritten, thisType);
}

/* path = expr for a field or element that is not an object. */
static bool EmitPathAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &path, const PathType &type, const ehs::Array<Token> &rhs)
{
	if (type.kind == PathKind::ARRAY)
	{
		LangErr("Cannot assign to array field '" + PathText(path) + "'. Assign its elements.");
		return false;
	}
	if (type.isConst)
		return RejectConstWrite(PathText(path));
	if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
		return false;
	if (type.kind == PathKind::VALUE)
		ConvertRaxFromExpr(compiler, text, lang, locals, rhs, type.typeName);
	const ehs::UInt_32 valueOff = AllocFrameSlots(1);
	if (!valueOff)
		return false;
	EmitStoreLocalFromRax(text, valueOff, 8);
	if (!EmitPathSlot(compiler, text, lang, locals, path))
		return false;
	EmitLoadLocalToStoreReg(text, valueOff);
	EmitStoreRcxAtRax(text, type.kind == PathKind::POINTER ? 8 : (ehs::UInt_8)PathElemBytes(compiler, lang, type));
	return true;
}

static ehs::SInt_64 LastMemberSep(const ehs::Array<Token> &expr)
{
	if (expr.Size() < 3 || expr[expr.Size() - 1].GetType() != TokenT::IDENTIFIER)
		return -1;
	const ehs::Str_8 &v = expr[expr.Size() - 2].GetValue();
	return v == "." || v == "->" ? (ehs::SInt_64)expr.Size() - 2 : -1;
}

/* Class of the object a member path starts from: this, obj, items[i], Make(), obj.inner. */
static ehs::Str_8 MemberPathOwner(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr)
{
	ehs::Str_8 className;
	if (expr.Size() == 1 && expr[0].GetType() == TokenT::IDENTIFIER)
	{
		if (expr[0].GetValue() == "this")
			return g_stmtThisType;
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		if (local)
			return local->typeName;
		Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
		if (global)
			return global->GetValueType();
		ClassMemberPath(compiler, locals, expr, className);
		return className;
	}
	const ehs::SInt_64 sep = LastMemberSep(expr);
	if (sep <= 0)
	{
		ExprYieldsClass(compiler, locals, expr, className);
		return className;
	}
	for (ehs::UInt_64 i = 0, depth = 0; i < (ehs::UInt_64)sep; ++i)
	{
		const ehs::Str_8 &v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if ((v == ")" || v == "]") && depth)
			--depth;
		else if (!depth && v != "." && v != "->" && expr[i].GetType() != TokenT::IDENTIFIER &&
			expr[i].GetType() != TokenT::TYPE && v != "::" && v != ":")
			return {};
	}
	const ehs::Str_8 owner = MemberPathOwner(compiler, locals, ehs::Array<Token>(&expr[0], (ehs::UInt_64)sep));
	Symbol *member = owner.Size() ? FindMember(compiler, owner, expr[(ehs::UInt_64)sep + 1].GetValue()) : nullptr;
	return member ? member->GetValueType() : ehs::Str_8();
}

/* True when expr names an object held in a member: this->name, name, box.inner.item. */
bool ClassMemberPath(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	ehs::Str_8 &className)
{
	if (!expr.Size() || expr[expr.Size() - 1].GetType() != TokenT::IDENTIFIER)
		return false;
	const ehs::Str_8 &name = expr[expr.Size() - 1].GetValue();
	ehs::Str_8 owner;
	if (expr.Size() == 1)
	{
		if (!g_stmtThisType.Size() || !FindLocal(locals, ehs::Str_8("this")) || FindLocal(locals, name) ||
			FindGlobalVariable(compiler, name))
			return false;
		owner = g_stmtThisType;
	}
	else
	{
		const ehs::SInt_64 sep = LastMemberSep(expr);
		if (sep <= 0 || (expr[0].GetType() != TokenT::IDENTIFIER && expr[0].GetType() != TokenT::TYPE &&
			expr[0].GetValue() != "("))
			return false;
		/* a + b.c is not a path. */
		ehs::SInt_64 depth = 0;
		bool wantName = true;
		for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
		{
			const ehs::Str_8 &v = expr[i].GetValue();
			if (v == "(" || v == "[")
			{
				if (!depth && v == "(" && i && expr[i - 1].GetValue() != "::" && wantName)
					return false;
				++depth;
				wantName = false;
			}
			else if (v == ")" || v == "]")
				--depth;
			else if (!depth)
			{
				if (v == "." || v == "->" || v == "::" || v == ":")
					wantName = true;
				else if (!wantName || (expr[i].GetType() != TokenT::IDENTIFIER && expr[i].GetType() != TokenT::TYPE))
					return false;
				else
					wantName = false;
			}
		}
		owner = MemberPathOwner(compiler, locals, ehs::Array<Token>(&expr[0], (ehs::UInt_64)sep));
	}
	Symbol *member = owner.Size() ? FindMember(compiler, owner, name) : nullptr;
	if (!MemberIsClassValue(compiler, member))
		return false;
	className = member->GetValueType();
	return true;
}

/* Binds the member object to a pointer local, so it can be used like a named object. */
bool BindClassMemberPath(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, ehs::Str_8 &objName, ehs::Str_8 &className)
{
	if (!ClassMemberPath(compiler, locals, expr, className))
		return false;
	ehs::Array<Token> path;
	if (expr.Size() == 1)
	{
		path.Push(Token(TokenT::IDENTIFIER, ehs::Str_8("this")));
		path.Push(Token(TokenT::COMPOUND_OPERATOR, ehs::Str_8("->")));
	}
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
		path.Push(expr[i]);
	return BindClassPrefixExpr(compiler, text, lang, locals, path, objName, className);
}

/* Reports a write to a Const object or a Const member. */
static bool ClassMemberWriteAllowed(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &path)
{
	if (g_inConstructor)
		return true;
	const ehs::Str_8 root = path.Size() == 1 ? ehs::Str_8("this") : path[0].GetValue();
	if (ClassReceiverIsConst(compiler, locals, root))
		return RejectConstWrite(root);
	ehs::Str_8 owner = path.Size() == 1 ? g_stmtThisType :
		MemberPathOwner(compiler, locals, ehs::Array<Token>(&path[0], path.Size() - 2));
	Symbol *member = FindMember(compiler, owner, path[path.Size() - 1].GetValue());
	if (member && member->IsConst())
		return RejectConstWrite(member->GetName());
	return true;
}

bool EmitClassElemAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &rhs)
{
	ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill)
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	ehs::Str_8 tmpName = ehs::Str_8("$cidx") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar tmp;
	tmp.name = tmpName;
	tmp.typeName = className;
	tmp.offset = spill;
	tmp.size = 8;
	tmp.isPtr = true;
	locals.Push((LocalVar &&)tmp);
	return EmitClassAssign(compiler, text, lang, locals, tmpName, rhs);
}

bool EmitConstructClassHeapArray(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 ptrOff, ehs::UInt_32 countOff, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return true;
	if (!CheckConcreteClass(compiler, cls->GetName()))
		return false;
	ehs::UInt_32 elemSize = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	ehs::UInt_32 iOff = AllocFrameSlots(1);
	ehs::UInt_32 elemOff = AllocFrameSlots(1);
	if (!iOff || !elemOff)
		return false;
	EmitStoreLocalImm(text, iOff, 8, 0);

	ehs::Str_8 tmpName = ehs::Str_8("$carr") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar tmp;
	tmp.name = tmpName;
	tmp.typeName = cls->GetName();
	tmp.offset = elemOff;
	tmp.size = 8;
	tmp.isPtr = true;
	locals.Push((LocalVar &&)tmp);

	ehs::Vector<ehs::Vector<Token>> noArgs;
	ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, cls->GetName(), noArgs);

	ehs::UInt_64 loopTop = text->Size();
	EmitLoadLocalRax64(text, iOff);
	if (EmitIsAArch64())
		A64_EmitCmpX0Local(text, countOff, 8);
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x3B); EmitRbpDisp(text, 0, countOff); /* cmp rax, [rbp-count] */
	}
	ehs::UInt_64 jgeAt = text->Size();
	EmitJgeRel32(text, 0);

	EmitLoadLocalRax64(text, iOff);
	EmitScaleRax(text, elemSize);
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0);
		A64_EmitLoadLocalZx(text, ptrOff, 8);
		A64_EmitInsn(text, 0x8B010000u); /* add x0, x0, x1 */
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, rax */
		EmitLoadLocalRax64(text, ptrOff);
		EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC8); /* add rax, rcx */
	}
	EmitStoreLocalFromRax(text, elemOff, 8);
	EmitStoreClassVptr(compiler, text, cls->GetName());
	if (ctorName.Size())
	{
		ehs::Vector<ehs::Vector<Token>> callArgs;
		ehs::Vector<Token> thisArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, tmpName));
		callArgs.Push((ehs::Vector<Token> &&)thisArg);
		Symbol *ctor = FindCallableByName(compiler, ctorName);
		if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
			return false;
	}
	else if (!EmitFinishClassConstruction(compiler, text, lang, locals, tmpName, cls->GetName(), false))
		return false;

	EmitLoadLocalRax64(text, iOff);
	EmitAddRaxImm(text, 1);
	EmitStoreLocalFromRax(text, iOff, 8);
	ehs::UInt_64 backAt = text->Size();
	EmitJmpRel32(text, 0);
	PatchJmpRel(text, backAt, loopTop);
	PatchCondBrRel(text, jgeAt, text->Size());
	return true;
}

void EmitPlantClassArrayCookie(Section *text, ehs::UInt_32 rawOff, ehs::UInt_32 countOff)
{
	EmitLoadLocalRax64(text, countOff);
	EmitStoreRaxViaPtr(text, rawOff, 8);
}

bool EmitDestroyClassHeapArray(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 ptrOff, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return true;

	EmitLoadLocalRax64(text, ptrOff);
	if (EmitIsAArch64())
		A64_EmitTestX0(text);
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x85); EmitU8(text, 0xC0); /* test rax, rax */
	}
	ehs::UInt_64 skipAt = text->Size();
	EmitJzRel32(text, 0);

	ehs::UInt_32 elemSize = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	ehs::UInt_32 cookieOff = AllocFrameSlots(1);
	ehs::UInt_32 countOff = AllocFrameSlots(1);
	ehs::UInt_32 iOff = AllocFrameSlots(1);
	ehs::UInt_32 elemOff = AllocFrameSlots(1);
	if (!cookieOff || !countOff || !iOff || !elemOff)
		return false;

	EmitLoadLocalRax64(text, ptrOff);
	EmitSubRaxImm(text, 8);
	EmitStoreLocalFromRax(text, cookieOff, 8);
	EmitLoadRaxDisp(text, 8);
	EmitStoreLocalFromRax(text, countOff, 8);

	(void)lang;
	Symbol *dtor = FindDestructor(compiler, cls->GetName());
	if (dtor)
	{
		ehs::Str_8 dtorName = dtor->GetName();
		ehs::Str_8 tmpName = ehs::Str_8("$darr") + ehs::Str_8::FromNum(g_classTempSeq++);
		LocalVar tmp;
		tmp.name = tmpName;
		tmp.typeName = cls->GetName();
		tmp.offset = elemOff;
		tmp.size = 8;
		tmp.isPtr = true;
		locals.Push((LocalVar &&)tmp);

		EmitLoadLocalRax64(text, countOff);
		EmitStoreLocalFromRax(text, iOff, 8);

		ehs::UInt_64 loopTop = text->Size();
		EmitLoadLocalRax64(text, iOff);
		if (EmitIsAArch64())
			A64_EmitTestX0(text);
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x85); EmitU8(text, 0xC0); /* test rax, rax */
		}
		ehs::UInt_64 doneAt = text->Size();
		EmitJzRel32(text, 0);

		/* i = i - 1, then destroy element i. */
		EmitLoadLocalRax64(text, iOff);
		if (EmitIsAArch64())
			A64_EmitInsn(text, 0xD1000400u); /* sub x0, x0, #1 */
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xE8); EmitU8(text, 1); /* sub rax, 1 */
		}
		EmitStoreLocalFromRax(text, iOff, 8);

		EmitLoadLocalRax64(text, iOff);
		EmitScaleRax(text, elemSize);
		if (EmitIsAArch64())
		{
			A64_EmitMovXnXm(text, 1, 0);
			A64_EmitLoadLocalZx(text, ptrOff, 8);
			A64_EmitInsn(text, 0x8B010000u); /* add x0, x0, x1 */
		}
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, rax */
			EmitLoadLocalRax64(text, ptrOff);
			EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC8); /* add rax, rcx */
		}
		EmitStoreLocalFromRax(text, elemOff, 8);
		if (!EmitVirtualDestructorPtr(compiler, text, elemOff))
			return false;

		ehs::UInt_64 backAt = text->Size();
		EmitJmpRel32(text, 0);
		PatchJmpRel(text, backAt, loopTop);
		PatchCondBrRel(text, doneAt, text->Size());
	}

	Symbol *fn = FindHeapOperator(compiler, ehs::Str_8("OperatorDeleteArray"));
	if (!fn)
	{
		LangErr("Heap OperatorDeleteArray not found.");
		return false;
	}
	EmitLoadArgLocal64(text, Target::UsesSysVAbi(compiler->GetTargetOS()), 0, cookieOff);
	if (!EmitCallSymbol(compiler, text, fn))
		return false;

	PatchCondBrRel(text, skipAt, text->Size());
	return true;
}

/* Larger objects are cleared and copied with a loop. */
static const ehs::UInt_32 INLINE_OBJECT_BYTES = 256;

void EmitCopyBytes(Section *text, ehs::UInt_32 dstSpill, ehs::UInt_32 srcSpill, ehs::UInt_32 size)
{
	ehs::UInt_32 off = 0;
	const ehs::UInt_32 dstOff = size > INLINE_OBJECT_BYTES ? AllocFrameSlots(1) : 0;
	const ehs::UInt_32 valueOff = dstOff ? AllocFrameSlots(1) : 0;
	if (valueOff)
	{
		EmitLoadLocalRax64(text, dstSpill);
		EmitStoreLocalFromRax(text, dstOff, 8);
		EmitForEachElement(text, srcSpill, size / 8, 8, false, [&](ehs::UInt_32 addrOff)
		{
			EmitLoadLocalRax64(text, addrOff);
			EmitLoadRaxDisp(text, 8);
			EmitStoreLocalFromRax(text, valueOff, 8);
			EmitLoadLocalRax64(text, dstOff);
			EmitLoadLocalToStoreReg(text, valueOff);
			EmitStoreRcxAtRax(text, 8);
			EmitLoadLocalRax64(text, dstOff);
			EmitAddRaxImm(text, 8);
			EmitStoreLocalFromRax(text, dstOff, 8);
			return true;
		});
		off = size / 8 * 8;
	}
	while (off < size)
	{
		const ehs::UInt_32 left = size - off;
		const ehs::UInt_8 chunk = left >= 8 ? 8 : (left >= 4 ? 4 : (left >= 2 ? 2 : 1));
		EmitLoadLocalRax64(text, srcSpill);
		EmitAddRaxImm(text, off);
		EmitLoadRaxDisp(text, chunk);
		if (EmitIsAArch64())
			A64_EmitMovXnXm(text, 1, 0);
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1);
		}
		EmitLoadLocalRax64(text, dstSpill);
		EmitAddRaxImm(text, off);
		EmitStoreRcxAtRax(text, chunk);
		off += chunk;
	}
}

void EmitZeroBytes(Section *text, ehs::UInt_32 addrSpill, ehs::UInt_32 start, ehs::UInt_32 size)
{
	const ehs::UInt_32 baseOff = size > start + INLINE_OBJECT_BYTES ? AllocFrameSlots(1) : 0;
	if (baseOff)
	{
		const ehs::UInt_32 words = (size - start) / 8;
		EmitLoadLocalRax64(text, addrSpill);
		EmitAddRaxImm(text, start);
		EmitStoreLocalFromRax(text, baseOff, 8);
		EmitForEachElement(text, baseOff, words, 8, false, [&](ehs::UInt_32 addrOff)
		{
			EmitStoreImmViaPtr(text, addrOff, 0, 8, 0);
			return true;
		});
		start += words * 8;
	}
	for (ehs::UInt_32 off = start; off < size; ++off)
	{
		EmitLoadLocalRax64(text, addrSpill);
		EmitAddRaxImm(text, off);
		if (!EmitIsAArch64())
		{
			EmitU8(text, 0xC6); EmitU8(text, 0x00); EmitU8(text, 0);
		}
		else
			A64_EmitInsn(text, 0x3900001F); /* strb wzr, [x0] */
	}
}

/* Clears the object whose address is in a local. */
void EmitZeroObject(Section *text, ehs::UInt_32 addrSpill, ehs::UInt_32 size)
{
	if (size > INLINE_OBJECT_BYTES)
	{
		EmitZeroBytes(text, addrSpill, 0, size);
		return;
	}
	for (ehs::UInt_32 b = 0; b < size; ++b)
		EmitStoreImmViaPtr(text, addrSpill, b, 1, 0);
}

/* Clears an object in the frame. */
void EmitZeroLocal(Section *text, ehs::UInt_32 offset, ehs::UInt_32 size)
{
	const ehs::UInt_32 addrOff = size > INLINE_OBJECT_BYTES ? AllocFrameSlots(1) : 0;
	if (addrOff)
	{
		EmitLeaRaxLocal(text, offset);
		EmitStoreLocalFromRax(text, addrOff, 8);
		EmitZeroBytes(text, addrOff, 0, size);
		return;
	}
	for (ehs::UInt_32 b = 0; b < size; ++b)
		EmitStoreLocalImm(text, offset - b, 1, 0);
}

bool SpillObjectAddr(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name, ehs::UInt_32 &spillOut)
{
	if (!EmitObjectAddrToRax(compiler, text, locals, name))
		return false;
	spillOut = AllocFrameSlots(1);
	if (!spillOut)
		return false;
	EmitStoreLocalFromRax(text, spillOut, 8);
	return true;
}

static bool EmitRestoreVptr(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &srcName);

bool EmitClassTransfer(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &srcName, bool move)
{
	LocalVar *dst = FindLocal(locals, dstName);
	if (!dst)
		return false;
	ehs::Str_8 className = dst->typeName;
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return false;
	ehs::UInt_32 size = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : dst->size);

	if (move)
	{
		ehs::Vector<ehs::Vector<Token>> args;
		ehs::Vector<Token> srcArg;
		srcArg.Push(Token(TokenT::KEYWORD, ehs::Str_8("Mv")));
		srcArg.Push(Token(TokenT::IDENTIFIER, srcName));
		ehs::Vector<Token> srcArgCall = srcArg;
		args.Push((ehs::Vector<Token> &&)srcArg);
		ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, className, args);
		if (ctorName.Size())
		{
			Symbol *ctor = FindCallableByName(compiler, ctorName);
			ehs::Vector<ehs::Vector<Token>> callArgs;
			ehs::Vector<Token> thisArg;
			thisArg.Push(Token(TokenT::IDENTIFIER, dstName));
			callArgs.Push((ehs::Vector<Token> &&)thisArg);
			callArgs.Push((ehs::Vector<Token> &&)srcArgCall);
			if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
				return false;
			return true;
		}
	}
	else
	{
		Symbol *copyCtor = FindCopyCtor(compiler, className);
		if (copyCtor)
		{
			ehs::Str_8 ctorName = copyCtor->GetName();
			ehs::Vector<ehs::Vector<Token>> callArgs;
			ehs::Vector<Token> thisArg;
			thisArg.Push(Token(TokenT::IDENTIFIER, dstName));
			ehs::Vector<Token> srcArg;
			srcArg.Push(Token(TokenT::IDENTIFIER, srcName));
			callArgs.Push((ehs::Vector<Token> &&)thisArg);
			callArgs.Push((ehs::Vector<Token> &&)srcArg);
			copyCtor = FindCallableByName(compiler, ctorName);
			return EmitFunctionCall(compiler, text, lang, locals, copyCtor, callArgs);
		}
		if (RejectBlockedCopy(compiler, lang, className))
			return false;
	}

	ehs::UInt_32 dstSpill = 0, srcSpill = 0;
	if (!SpillObjectAddr(compiler, text, locals, dstName, dstSpill))
		return false;
	if (!FindLocal(locals, srcName))
		return false;
	if (!SpillObjectAddr(compiler, text, locals, srcName, srcSpill))
		return false;
	EmitCopyBytes(text, dstSpill, srcSpill, size);
	if (!EmitRestoreVptr(compiler, text, locals, dstName, srcName))
		return false;
	if (move)
		EmitZeroBytes(text, srcSpill, 8, size);
	return true;
}

bool MaterializeClassPtr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &rhs, bool &namedOut, ehs::Str_8 &nameOut, bool &movedOut)
{
	namedOut = false;
	movedOut = false;
	if (rhs.Size() >= 2 && rhs[0].GetType() == TokenT::KEYWORD && rhs[0].GetValue() == "Mv" &&
		rhs[1].GetType() == TokenT::IDENTIFIER)
	{
		movedOut = true;
		namedOut = true;
		nameOut = rhs[1].GetValue();
		return EmitObjectAddrToRax(compiler, text, locals, nameOut);
	}
	if (rhs.Size() == 1 && rhs[0].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, rhs[0].GetValue());
		if (!local)
			BindGlobalClassReceiver(compiler, text, locals, rhs[0].GetValue());
		local = FindLocal(locals, rhs[0].GetValue());
		if (local && LocalIsClassObject(compiler, local))
		{
			namedOut = true;
			nameOut = rhs[0].GetValue();
			return EmitObjectAddrToRax(compiler, text, locals, nameOut);
		}
	}
	if (rhs.Size() == 2 && rhs[0].GetValue() == "*" && rhs[1].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *ptr = FindLocal(locals, rhs[1].GetValue());
		if (LocalIsClassPointer(compiler, ptr))
		{
			namedOut = true;
			nameOut = rhs[1].GetValue();
			return EmitObjectAddrToRax(compiler, text, locals, nameOut);
		}
	}
	ehs::Str_8 memberClass;
	PathType path;
	if (GeneralPath(compiler, lang, locals, rhs, path) && path.kind == PathKind::VALUE &&
		FindClassByName(compiler, path.typeName))
	{
		namedOut = true;
		return BindClassPrefixExpr(compiler, text, lang, locals, rhs, nameOut, memberClass) &&
			EmitObjectAddrToRax(compiler, text, locals, nameOut);
	}
	if (ClassMemberPath(compiler, locals, rhs, memberClass))
	{
		namedOut = true;
		return BindClassMemberPath(compiler, text, lang, locals, rhs, nameOut, memberClass) &&
			EmitObjectAddrToRax(compiler, text, locals, nameOut);
	}
	g_lastCallClassRef = false;
	g_valueTemp = {};
	if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
		return false;
	if (g_lastCallClassRef)
	{
		ehs::Str_8 className;
		if (!ExprYieldsClass(compiler, locals, rhs, className) ||
			!SpillClassReceiver(compiler, text, locals, className, nameOut))
			return false;
		namedOut = true;
		return EmitObjectAddrToRax(compiler, text, locals, nameOut);
	}
	if (g_valueTemp.Size())
	{
		nameOut = g_valueTemp;
		return true;
	}
	/* The address of an object that belongs to something else, such as one that an operator[] points to. */
	ehs::Str_8 className;
	if (!ExprYieldsClass(compiler, locals, rhs, className) ||
		!SpillClassReceiver(compiler, text, locals, className, nameOut))
		return false;
	namedOut = true;
	return EmitObjectAddrToRax(compiler, text, locals, nameOut);
}

/* A base that is filled from a derived object keeps its own vtable. */
static bool EmitRestoreVptr(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &srcName)
{
	LocalVar *dst = FindLocal(locals, dstName);
	LocalVar *src = FindLocal(locals, srcName);
	Symbol *dstClass = dst ? FindClassByName(compiler, dst->typeName) : nullptr;
	Symbol *srcClass = src ? FindClassByName(compiler, src->typeName) : nullptr;
	if (!dstClass || !srcClass || dstClass->GetName() == srcClass->GetName())
		return true;
	const ehs::Str_8 className = dstClass->GetName();
	if (!EmitObjectAddrToRax(compiler, text, locals, dstName))
		return false;
	EmitStoreClassVptr(compiler, text, className);
	return true;
}

static bool ClassHasMoveCtor(Compiler *compiler, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() == SymbolType::CONSTRUCTOR && CtorIsMove(sym) &&
			CtorBelongsToClass(compiler, sym, className))
			return true;
	}
	return false;
}

/* Fills dstName from an object that nothing else uses. A move constructor leaves the source an object of its own,
   which is still destroyed. Without one the object itself changes owner, so one construction has one destruction. */
static bool EmitHandOver(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &srcName)
{
	LocalVar *dst = FindLocal(locals, dstName);
	LocalVar *src = FindLocal(locals, srcName);
	Symbol *dstClass = dst ? FindClassByName(compiler, dst->typeName) : nullptr;
	Symbol *srcClass = src ? FindClassByName(compiler, src->typeName) : nullptr;
	if (!dstClass || !srcClass)
		return false;
	if (dstClass->GetName() != srcClass->GetName() || ClassHasMoveCtor(compiler, dstClass->GetName()))
		return EmitClassTransfer(compiler, text, lang, locals, dstName, srcName, true);
	if (!EmitClassTransfer(compiler, text, lang, locals, dstName, srcName, true))
		return false;
	src = FindLocal(locals, srcName);
	if (src->liveOff)
		EmitStoreLocalImm(text, src->liveOff, 8, 0);
	else
		src->handedOver = true;
	return true;
}

static bool EmitConvertClassRhs(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &rhs, bool &converted);
static bool IsBraceList(const ehs::Array<Token> &expr);
static bool BraceListToCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &list, ehs::Array<Token> &call);

/* Fills the zeroed object dstName from expr. A temporary is handed over, and an object that has an owner is copied.
   owns is false when dstName only shares the bytes of an object that another variable destroys. */
static bool EmitFillObject(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &className, const ehs::Array<Token> &expr, bool *owns = nullptr)
{
	if (owns)
		*owns = true;
	if (IsBraceList(expr))
	{
		ehs::Array<Token> call;
		return BraceListToCall(compiler, text, lang, locals, className, expr, call) &&
			EmitFillObject(compiler, text, lang, locals, dstName, className, call, owns);
	}
	bool converted = false;
	if (!EmitConvertClassRhs(compiler, text, lang, locals, className, expr, converted))
		return false;
	if (converted)
		return EmitHandOver(compiler, text, lang, locals, dstName, ehs::Str_8(g_valueTemp));

	bool named = false, moved = false;
	ehs::Str_8 srcName;
	if (!MaterializeClassPtr(compiler, text, lang, locals, expr, named, srcName, moved))
		return false;
	if (!named)
		return EmitHandOver(compiler, text, lang, locals, dstName, srcName);
	if (owns)
		*owns = moved || ClassHasCopyCtor(compiler, className);
	return EmitClassTransfer(compiler, text, lang, locals, dstName, srcName, moved);
}

/* An argument for a class parameter that is passed by value, and that names an object the caller keeps. */
static bool ArgNeedsCopy(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals, Symbol *fn,
	const SymbolParam &param, const ehs::Vector<Token> &arg)
{
	Symbol *want = param.pointer || param.reference || param.move ? nullptr : FindClassByName(compiler, param.typeName);
	if (!want || !arg.Size() || (fn->IsExternal() && fn->GetReturnKind() == ReturnKind::UNKNOWN))
		return false;
	/* Type(Type other) is the copy itself. */
	if (fn->GetType() == SymbolType::CONSTRUCTOR && CtorBelongsToClass(compiler, fn, want->GetName()))
		return false;
	const bool moved = arg[0].GetValue() == "Mv" && arg.Size() == 2;
	ehs::Array<Token> expr(&arg[moved ? 1 : 0], arg.Size() - (moved ? 1 : 0));
	ehs::Str_8 className;
	if (!ExprYieldsClass(compiler, locals, expr, className) ||
		!ClassIsOrDerivesFrom(compiler, FindClassByName(compiler, className), want))
		return false;
	PathType path;
	if (expr[expr.Size() - 1].GetValue() == ")")
		return PathTypeOf(compiler, lang, locals, expr, path) && path.refCall;
	ehs::Array<Token> lhs, rhs;
	ehs::Str_8 op;
	return expr[expr.Size() - 1].GetValue() == "]" || !SplitBinaryExpr(expr, lhs, rhs, op);
}

/* Copies arg into a temporary and leaves its address in rax. */
static bool EmitArgCopyToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &typeName, const ehs::Vector<Token> &arg)
{
	Symbol *cls = FindClassByName(compiler, typeName);
	if (!cls || !g_fnStackSizePtr)
		return false;
	const ehs::Str_8 className = cls->GetName();
	const ehs::UInt_32 size = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	ehs::UInt_32 &ss = *g_fnStackSizePtr;
	ss += size;
	while (ss % 8)
		++ss;
	const ehs::UInt_32 objOff = ss;
	const ehs::Str_8 tmpName = ehs::Str_8("$ctmp") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar obj;
	obj.name = tmpName;
	obj.typeName = className;
	obj.offset = objOff;
	obj.size = size;
	locals.Push((LocalVar &&)obj);
	if (!BeginClassTemp(compiler, text, locals, tmpName))
		return false;
	EmitZeroLocal(text, objOff, size);
	EmitLeaRaxLocal(text, objOff);
	EmitStoreClassVptr(compiler, text, className);
	/* A plain copy of the bytes shares what the original owns, so only the original is destroyed. */
	bool owns = false;
	if (!EmitFillObject(compiler, text, lang, locals, tmpName, className, ehs::Array<Token>(&arg[0], arg.Size()),
		&owns))
		return false;
	if (owns)
		MarkClassTempLive(text, locals, tmpName);
	EmitLeaRaxLocal(text, objOff);
	return true;
}

/* cond ? a : b for objects. Both sides fill one temporary. */
static bool EmitClassTernaryToRax(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &typeName, const ehs::Array<Token> &cond,
	const ehs::Array<Token> &thenE, const ehs::Array<Token> &elseE)
{
	Symbol *cls = FindClassByName(compiler, typeName);
	if (!cls || !g_fnStackSizePtr)
		return false;
	const ehs::Str_8 className = cls->GetName();
	const ehs::UInt_32 size = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	ehs::UInt_32 &ss = *g_fnStackSizePtr;
	ss += size;
	while (ss % 8)
		++ss;
	const ehs::UInt_32 objOff = ss;
	const ehs::Str_8 tmpName = ehs::Str_8("$ctmp") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar obj;
	obj.name = tmpName;
	obj.typeName = className;
	obj.offset = objOff;
	obj.size = size;
	locals.Push((LocalVar &&)obj);
	if (!BeginClassTemp(compiler, text, locals, tmpName))
		return false;
	EmitZeroLocal(text, objOff, size);
	EmitLeaRaxLocal(text, objOff);
	EmitStoreClassVptr(compiler, text, className);

	if (!CompileExpressionToRax(compiler, text, lang, locals, cond))
		return false;
	EmitRaxTruthyTest(text, InferExprVal(compiler, lang, locals, cond));
	const ehs::UInt_64 elseJump = text->Size();
	EmitJzRel32(text, 0);
	bool owns = false;
	if (!EmitFillObject(compiler, text, lang, locals, tmpName, className, thenE, &owns))
		return false;
	if (owns)
		MarkClassTempLive(text, locals, tmpName);
	const ehs::UInt_64 doneJump = text->Size();
	EmitJmpRel32(text, 0);
	PatchCondBrRel(text, elseJump, text->Size());
	if (!EmitFillObject(compiler, text, lang, locals, tmpName, className, elseE, &owns))
		return false;
	if (owns)
		MarkClassTempLive(text, locals, tmpName);
	PatchJmpRel(text, doneJump, text->Size());
	g_valueTemp = tmpName;
	EmitLeaRaxLocal(text, objOff);
	return true;
}

bool CompileClassCtorToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Vector<ehs::Vector<Token>> &args)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls || !g_fnStackSizePtr)
		return false;
	if (!CheckConcreteClass(compiler, cls->GetName()))
		return false;
	ehs::UInt_32 size = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	ehs::UInt_32 &ss = *g_fnStackSizePtr;
	ss += size;
	while (size > 1 && ss % 8)
		++ss;
	ehs::Str_8 tmpName = ehs::Str_8("$ctmp") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar obj;
	obj.name = tmpName;
	obj.typeName = cls->GetName();
	obj.offset = ss;
	obj.size = size;
	const ehs::UInt_32 objOff = ss;
	locals.Push((LocalVar &&)obj);
	if (!BeginClassTemp(compiler, text, locals, tmpName))
		return false;
	EmitZeroLocal(text, objOff, size);
	EmitLeaRaxLocal(text, objOff);
	EmitStoreClassVptr(compiler, text, cls->GetName());

	ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, cls->GetName(), args);
	if (!ctorName.Size() && (args.Size() || ClassHasConstructor(compiler, cls->GetName())))
	{
		LangErr("No matching constructor for " + cls->GetName() + ".");
		return false;
	}
	if (ctorName.Size())
	{
		ehs::Vector<ehs::Vector<Token>> callArgs;
		ehs::Vector<Token> thisArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, tmpName));
		callArgs.Push((ehs::Vector<Token> &&)thisArg);
		for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
			callArgs.Push(args[i]);
		Symbol *ctor = FindCallableByName(compiler, ctorName);
		if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
			return false;
	}
	else if (!EmitFinishClassConstruction(compiler, text, lang, locals, tmpName, cls->GetName(), false))
		return false;
	MarkClassTempLive(text, locals, tmpName);
	g_valueTemp = tmpName;
	return EmitObjectAddrToRax(compiler, text, locals, tmpName);
}

static bool BraceAt(const ehs::Array<Token> &line, ehs::UInt_64 at, const char *brace)
{
	return at < line.Size() && line[at].GetType() == TokenT::ENCAPSULATOR && line[at].GetValue() == brace;
}

/* The elements of { a, b, c }. A trailing comma is allowed. */
static bool SplitBraceList(const ehs::Array<Token> &list, ehs::Vector<ehs::Array<Token>> &items)
{
	ehs::UInt_64 begin = 1;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = 0; i < list.Size(); ++i)
	{
		const bool plain = list[i].GetType() == TokenT::ENCAPSULATOR;
		const ehs::Str_8 &v = list[i].GetValue();
		if (plain && (v == "(" || v == "[" || v == "{"))
		{
			++depth;
			continue;
		}
		const bool closes = plain && (v == ")" || v == "]" || v == "}") && --depth == 0;
		if (!closes && !(depth == 1 && list[i].GetType() == TokenT::SEPARATOR && v == ","))
			continue;
		if (i > begin)
			items.Push(ehs::Array<Token>(&list[begin], i - begin));
		else if (!closes)
			return false;
		if (closes)
			return i + 1 == list.Size();
		begin = i + 1;
	}
	return false;
}

static bool IsBraceList(const ehs::Array<Token> &expr)
{
	return BraceAt(expr, 0, "{");
}

/* Element type of the constructor that takes a pointer and a count, which is the one that a list calls. */
static ehs::Str_8 ListElementType(Compiler *compiler, const Language *lang, const ehs::Str_8 &className)
{
	const ehs::Array<Symbol> &symbols = *compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols.Size(); ++i)
	{
		Symbol *sym = const_cast<Symbol *>(&symbols[i]);
		if (sym->GetType() != SymbolType::CONSTRUCTOR || !CtorBelongsToClass(compiler, sym, className) ||
			!ParamListAcceptsArgCount(sym->GetParams(), 2))
			continue;
		const SymbolParam &data = sym->GetParams()[0];
		const SymbolParam &count = sym->GetParams()[1];
		if (data.pointer && !data.move && !count.pointer && lang->GetPrimitive(count.typeName) &&
			!TypeIsFloat(count.typeName) &&
			(lang->GetPrimitive(data.typeName) || FindClassByName(compiler, data.typeName)))
			return data.typeName;
	}
	return {};
}

/* Stores { a, b, c } in a hidden array and gives the arguments that build className from it: (&array[0], 3). */
static bool EmitBraceListArgs(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &list, ehs::Array<Token> &args)
{
	ehs::Vector<ehs::Array<Token>> items;
	if (!g_fnStackSizePtr || !SplitBraceList(list, items))
	{
		LangErr("Invalid initializer list for " + className + ".");
		return false;
	}
	args.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("(")));
	if (items.Size())
	{
		const ehs::Str_8 elem = ListElementType(compiler, lang, className);
		if (!elem.Size())
		{
			LangErr("'" + className + "' needs a constructor that takes a pointer and a count to be built from a list.");
			return false;
		}
		const Token array(TokenT::IDENTIFIER, ehs::Str_8("$list") + ehs::Str_8::FromNum(g_classTempSeq++));
		const Token count(TokenT::NUMBER, ehs::Str_8::FromNum(items.Size()));
		ehs::Array<Token> decl;
		decl.Push(Token(TokenT::TYPE, elem));
		decl.Push(array);
		decl.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("[")));
		decl.Push(count);
		decl.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("]")));
		if (!CompileStatement(compiler, text, lang, locals, *g_fnStackSizePtr, decl, g_stmtThisType))
			return false;
		for (ehs::UInt_64 i = 0; i < items.Size(); ++i)
		{
			ehs::Array<Token> store;
			store.Push(array);
			store.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("[")));
			store.Push(Token(TokenT::NUMBER, ehs::Str_8::FromNum(i)));
			store.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("]")));
			store.Push(Token(TokenT::UNARY_OPERATOR, ehs::Str_8("=")));
			for (ehs::UInt_64 t = 0; t < items[i].Size(); ++t)
				store.Push(items[i][t]);
			if (!CompileStatement(compiler, text, lang, locals, *g_fnStackSizePtr, store, g_stmtThisType))
				return false;
		}
		args.Push(Token(TokenT::UNARY_OPERATOR, ehs::Str_8("&")));
		args.Push(array);
		args.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("[")));
		args.Push(Token(TokenT::NUMBER, ehs::Str_8("0")));
		args.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8("]")));
		args.Push(Token(TokenT::SEPARATOR, ehs::Str_8(",")));
		args.Push(count);
	}
	args.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8(")")));
	return true;
}

/* Replaces a list with the constructor call that it stands for. */
static bool BraceListToCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &list, ehs::Array<Token> &call)
{
	call.Push(Token(TokenT::IDENTIFIER, className));
	return EmitBraceListArgs(compiler, text, lang, locals, className, list, call);
}

static bool g_convertingClassRhs = false;

/* Build a class temporary when rhs is a convertible value, such as Str_8 s = "text". */
static bool EmitConvertClassRhs(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &className, const ehs::Array<Token> &rhs, bool &converted)
{
	converted = false;
	if (g_convertingClassRhs)
		return true;
	if (rhs.Size() && rhs[0].GetType() == TokenT::KEYWORD && rhs[0].GetValue() == "Mv")
		return true;

	ehs::Str_8 yielded;
	if (ExprYieldsClass(compiler, locals, rhs, yielded))
	{
		Symbol *got = FindClassByName(compiler, yielded);
		Symbol *want = FindClassByName(compiler, className);
		if (got && want && ClassIsOrDerivesFrom(compiler, got, want))
			return true;
	}

	ehs::Vector<Token> arg;
	for (ehs::UInt_64 i = 0; i < rhs.Size(); ++i)
		arg.Push(rhs[i]);
	if (!SelectConvertingCtor(compiler, lang, locals, className, arg))
		return true;

	ehs::Vector<ehs::Vector<Token>> ctorArgs;
	ctorArgs.Push(arg);
	ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, className, ctorArgs);
	Symbol *ctor = ctorName.Size() ? FindCallableByName(compiler, ctorName) : nullptr;
	if (!ctor || CtorIsCopy(compiler, ctor) || CtorIsMove(ctor))
		return true;

	g_convertingClassRhs = true;
	const bool built = CompileClassCtorToRax(compiler, text, lang, locals, className, ctorArgs);
	g_convertingClassRhs = false;
	if (!built)
		return false;
	converted = true;
	return true;
}

bool EmitClassInit(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Str_8 &className, const ehs::Str_8 &objName, const ehs::Array<Token> &rhs)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return false;
	if (!CheckConcreteClass(compiler, cls->GetName()))
		return false;
	ehs::UInt_32 size = (ehs::UInt_32)(cls->GetSize() ? cls->GetSize() : 8);
	stackSize += size;
	while (size > 1 && stackSize % 8)
		++stackSize;
	LocalVar obj;
	obj.name = objName;
	obj.typeName = cls->GetName();
	obj.offset = stackSize;
	obj.size = size;
	locals.Push((LocalVar &&)obj);
	EmitZeroLocal(text, stackSize, size);
	EmitLeaRaxLocal(text, stackSize);
	EmitStoreClassVptr(compiler, text, cls->GetName());

	return EmitFillObject(compiler, text, lang, locals, objName, cls->GetName(), rhs);
}

/* A call, a conversion or an operator gives a new object. A name, a member, an element or a reference has an owner. */
static bool ExprBuildsObject(Compiler *compiler, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::Array<Token> expr)
{
	while (UnwrapScoreParens(expr))
	{
	}
	if (!expr.Size() || expr[0].GetValue() == "Mv")
		return false;
	PathType path;
	if (PathTypeOf(compiler, lang, locals, expr, path))
		return path.built;
	ehs::Str_8 className;
	if (ClassMemberPath(compiler, locals, expr, className))
		return false;
	return true;
}

/* Jumps when the locals at a and b hold the same address. The caller patches the jump. */
static ehs::UInt_64 EmitJumpIfSame(Section *text, ehs::UInt_32 a, ehs::UInt_32 b)
{
	EmitLoadLocalToStoreReg(text, a);
	EmitLoadLocalRax64(text, b);
	if (EmitIsAArch64())
		A64_EmitInsn(text, 0xEB01001F); // cmp x0, x1
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x39); EmitU8(text, 0xC8); // cmp rax, rcx
	}
	const ehs::UInt_64 at = text->Size();
	EmitJeRel32(text, 0);
	return at;
}

static bool ClassHasVptr(Compiler *compiler, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	return cls && compiler->GetSymbol(SymbolType::VARIABLE, VTableSymbolName(cls->GetName())) != nullptr;
}

/* Replaces the value of the object dstName. fill builds the new value in the emptied object. dstName can be the base
   of a larger object, so only its own part is destroyed, and it keeps its vtable. */
template <typename Fill>
static bool EmitReplaceObject(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, bool fillZeroed, Fill fill)
{
	LocalVar *dst = FindLocal(locals, dstName);
	Symbol *cls = dst ? FindClassByName(compiler, dst->typeName) : nullptr;
	if (!cls)
		return false;
	const ehs::Str_8 className = cls->GetName();
	const ehs::UInt_32 size = (ehs::UInt_32)cls->GetSize();
	const bool hasVptr = ClassHasVptr(compiler, className);
	ehs::UInt_32 addrOff = 0;
	if (!SpillObjectAddr(compiler, text, locals, dstName, addrOff))
		return false;
	const ehs::UInt_32 vptrOff = hasVptr ? AllocFrameSlots(1) : 0;
	if (vptrOff)
	{
		EmitLoadLocalRax64(text, addrOff);
		EmitLoadRaxDisp(text, 8);
		EmitStoreLocalFromRax(text, vptrOff, 8);
	}
	Symbol *dtor = FindDestructor(compiler, className);
	const ehs::Str_8 dtorName = dtor ? dtor->GetName() : ehs::Str_8();
	if (dtorName.Size() && !EmitCallDestructorPtr(compiler, text, dtorName, addrOff))
		return false;
	if (fillZeroed)
		EmitZeroObject(text, addrOff, size);
	if (!fill())
		return false;
	if (vptrOff)
	{
		EmitLoadLocalToStoreReg(text, vptrOff);
		EmitLoadLocalRax64(text, addrOff);
		EmitStoreRcxAtRax(text, 8);
	}
	return true;
}

/* dst = src for two objects of one class that both stay in use. */
static bool EmitClassCopyAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Str_8 &srcName)
{
	LocalVar *dst = FindLocal(locals, dstName);
	Symbol *cls = dst ? FindClassByName(compiler, dst->typeName) : nullptr;
	if (!cls)
		return false;
	const ehs::Str_8 className = cls->GetName();
	if (Symbol *op = FindCopyAssign(compiler, className))
	{
		if (!CheckSymbolAccess(compiler, op))
			return false;
		ehs::Vector<ehs::Vector<Token>> args;
		ehs::Vector<Token> thisArg, srcArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, dstName));
		srcArg.Push(Token(TokenT::IDENTIFIER, srcName));
		args.Push((ehs::Vector<Token> &&)thisArg);
		args.Push((ehs::Vector<Token> &&)srcArg);
		return EmitVirtualInstanceCall(compiler, text, lang, locals, dstName, className, op, args);
	}
	if (RejectBlockedCopy(compiler, lang, className))
		return false;
	/* An object that is assigned to itself keeps its value. */
	ehs::UInt_32 dstOff = 0, srcOff = 0;
	if (!SpillObjectAddr(compiler, text, locals, dstName, dstOff) ||
		!SpillObjectAddr(compiler, text, locals, srcName, srcOff))
		return false;
	const ehs::UInt_64 sameAt = EmitJumpIfSame(text, dstOff, srcOff);
	if (!EmitReplaceObject(compiler, text, locals, dstName, ClassHasCopyCtor(compiler, className), [&]()
		{ return EmitClassTransfer(compiler, text, lang, locals, dstName, srcName, false); }))
		return false;
	PatchCondBrRel(text, sameAt, text->Size());
	return true;
}

/* The body of the copy constructor or copy '=' that the compiler writes. thisOff and srcOff hold the addresses. */
static bool EmitImplicitCopyBody(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &className, ehs::UInt_32 thisOff, ehs::UInt_32 srcOff, bool assign)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return false;
	const ehs::UInt_32 size = (ehs::UInt_32)cls->GetSize();
	const ehs::UInt_32 vptrSize = ClassHasVptr(compiler, className) ? 8 : 0;
	ehs::UInt_64 sameAt = 0;
	if (assign)
		sameAt = EmitJumpIfSame(text, thisOff, srcOff);

	auto spillAt = [&](ehs::UInt_32 objOff, ehs::UInt_32 offset)
	{
		const ehs::UInt_32 spill = AllocFrameSlots(1);
		EmitLoadLocalRax64(text, objOff);
		if (offset)
			EmitAddRaxImm(text, offset);
		EmitStoreLocalFromRax(text, spill, 8);
		return spill;
	};
	auto copyPlain = [&](ehs::UInt_32 from, ehs::UInt_32 to)
	{
		if (from >= to)
			return;
		const ehs::UInt_32 dst = spillAt(thisOff, from);
		const ehs::UInt_32 src = spillAt(srcOff, from);
		EmitCopyBytes(text, dst, src, to - from);
	};
	auto bind = [&](const ehs::Str_8 &typeName, ehs::UInt_32 offset)
	{
		LocalVar tmp;
		tmp.name = ehs::Str_8("$sub") + ehs::Str_8::FromNum(g_classTempSeq++);
		tmp.typeName = typeName;
		tmp.offset = offset;
		tmp.size = 8;
		tmp.isPtr = true;
		const ehs::Str_8 name = tmp.name;
		locals.Push((LocalVar &&)tmp);
		return name;
	};

	ehs::Vector<SubObject> subs;
	CollectSubObjects(compiler, lang, className, subs);
	ehs::UInt_32 cursor = vptrSize;
	for (ehs::UInt_64 i = 0; i < subs.Size(); ++i)
	{
		const SubObject &sub = subs[i];
		const bool own = ClassHasCopyCtor(compiler, sub.className) ||
			(assign && (FindCopyAssign(compiler, sub.className) || FindDestructor(compiler, sub.className)));
		if (!own)
			continue;
		copyPlain(cursor, sub.offset);
		cursor = sub.offset + sub.elemSize * (ehs::UInt_32)(sub.count ? sub.count : 1);
		const ehs::UInt_32 src = spillAt(srcOff, sub.offset);
		const ehs::Str_8 srcName = bind(sub.className, src);
		auto copyOne = [&](ehs::UInt_32 dst)
		{
			const ehs::Str_8 dstName = bind(sub.className, dst);
			if (assign)
				return EmitClassCopyAssign(compiler, text, lang, locals, dstName, srcName);
			EmitZeroObject(text, dst, sub.elemSize);
			return EmitClassTransfer(compiler, text, lang, locals, dstName, srcName, false);
		};
		const ehs::UInt_32 dst = spillAt(thisOff, sub.offset);
		if (!sub.count)
		{
			if (!copyOne(dst))
				return false;
			continue;
		}
		if (!EmitForEachElement(text, dst, sub.count, sub.elemSize, false, [&](ehs::UInt_32 elem)
			{
				if (!copyOne(elem))
					return false;
				EmitLoadLocalRax64(text, src);
				EmitAddRaxImm(text, sub.elemSize);
				EmitStoreLocalFromRax(text, src, 8);
				return true;
			}))
			return false;
	}
	copyPlain(cursor, size);
	if (!assign)
	{
		EmitLoadLocalRax64(text, thisOff);
		EmitStoreClassVptr(compiler, text, className);
	}
	else
		PatchCondBrRel(text, sameAt, text->Size());
	return true;
}

bool EmitClassAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &dstName, const ehs::Array<Token> &rhs)
{
	LocalVar *dst = FindLocal(locals, dstName);
	if (!dst)
		BindGlobalClassReceiver(compiler, text, locals, dstName);
	dst = FindLocal(locals, dstName);
	if (!dst || !rhs.Size())
		return false;
	if (LocalPointeeIsConst(dst) && !g_inConstructor)
		return RejectPointeeWrite(dstName);
	ehs::Str_8 className = dst->typeName;
	if (IsBraceList(rhs))
	{
		ehs::Array<Token> call;
		return BraceListToCall(compiler, text, lang, locals, className, rhs, call) &&
			EmitClassAssign(compiler, text, lang, locals, dstName, call);
	}

	const bool given = rhs[0].GetValue() == "Mv" || ExprBuildsObject(compiler, lang, locals, rhs);
	const ehs::UInt_64 at = rhs[0].GetValue() == "Mv" ? 1 : 0;
	ehs::Array<Token> value(rhs.Size() > at ? &rhs[at] : nullptr, rhs.Size() - at);
	ehs::Str_8 valueClass;
	const bool sameClass = ExprYieldsClass(compiler, locals, value, valueClass) &&
		ClassIsOrDerivesFrom(compiler, FindClassByName(compiler, valueClass), FindClassByName(compiler, className));

	auto callAssign = [&](Symbol *op, const ehs::Array<Token> &arg)
	{
		if (!CheckSymbolAccess(compiler, op))
			return false;
		ehs::Vector<ehs::Vector<Token>> args;
		ehs::Vector<Token> thisArg, srcArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, dstName));
		for (ehs::UInt_64 i = 0; i < arg.Size(); ++i)
			srcArg.Push(arg[i]);
		args.Push((ehs::Vector<Token> &&)thisArg);
		args.Push((ehs::Vector<Token> &&)srcArg);
		return EmitVirtualInstanceCall(compiler, text, lang, locals, dstName, className, op, args);
	};
	/* An object of its own that nothing else uses is moved in. */
	auto handOver = [&](const ehs::Str_8 &srcName)
	{
		return EmitReplaceObject(compiler, text, locals, dstName, true, [&]()
			{ return EmitHandOver(compiler, text, lang, locals, dstName, srcName); });
	};

	if (sameClass)
	{
		if (given)
			if (Symbol *op = FindMoveAssign(compiler, className))
				return callAssign(op, rhs);
		bool isNamed = false, moved = false;
		ehs::Str_8 srcName;
		/* The new value is complete before the old one is destroyed, since it can use the old one. */
		if (!MaterializeClassPtr(compiler, text, lang, locals, rhs, isNamed, srcName, moved))
			return false;
		if (!isNamed)
			return handOver(srcName);
		if (!moved)
			return EmitClassCopyAssign(compiler, text, lang, locals, dstName, srcName);
		ehs::UInt_32 dstOff = 0, srcOff = 0;
		if (!SpillObjectAddr(compiler, text, locals, dstName, dstOff) ||
			!SpillObjectAddr(compiler, text, locals, srcName, srcOff))
			return false;
		const ehs::UInt_64 sameAt = EmitJumpIfSame(text, dstOff, srcOff);
		if (!EmitReplaceObject(compiler, text, locals, dstName, true, [&]()
			{ return EmitClassTransfer(compiler, text, lang, locals, dstName, srcName, true); }))
			return false;
		PatchCondBrRel(text, sameAt, text->Size());
		return true;
	}

	/* '=' for this kind of value comes first. Otherwise a constructor turns the value into an object. */
	bool fits = false;
	Symbol *op = ClassOperatorFor(compiler, lang, locals, className, ehs::Str_8("="), rhs, &fits);
	if (op && fits)
		return callAssign(op, rhs);
	bool converted = false;
	if (!EmitConvertClassRhs(compiler, text, lang, locals, className, value, converted))
		return false;
	if (!converted)
	{
		ehs::Vector<ehs::Vector<Token>> ctorArgs;
		ehs::Vector<Token> arg;
		for (ehs::UInt_64 i = 0; i < value.Size(); ++i)
			arg.Push(value[i]);
		ctorArgs.Push((ehs::Vector<Token> &&)arg);
		if (!CompileClassCtorToRax(compiler, text, lang, locals, className, ctorArgs))
			return false;
	}
	const ehs::Str_8 built = g_valueTemp;
	if (Symbol *move = FindMoveAssign(compiler, className))
	{
		ehs::Array<Token> arg;
		arg.Push(Token(TokenT::KEYWORD, ehs::Str_8("Mv")));
		arg.Push(Token(TokenT::IDENTIFIER, built));
		return callAssign(move, arg);
	}
	return handOver(built);
}

bool ClassHasCopyCtor(Compiler *compiler, const ehs::Str_8 &className)
{
	return FindCopyCtor(compiler, className) != nullptr;
}

bool EmitClassReturn(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line)
{
	if (!g_fnClassRetOff)
		return false;
	ehs::Array<Token> rhs(&line[1], line.Size() - 1);
	if (IsBraceList(rhs))
	{
		ehs::Array<Token> result;
		result.Push(line[0]);
		return BraceListToCall(compiler, text, lang, locals, g_fnRetType, rhs, result) &&
			EmitClassReturn(compiler, text, lang, locals, result);
	}
	bool converted = false;
	if (!EmitConvertClassRhs(compiler, text, lang, locals, g_fnRetType, rhs, converted))
		return false;
	const ehs::Str_8 dst("$ret");
	if (!FindLocal(locals, dst))
		return false;
	if (converted)
		return EmitHandOver(compiler, text, lang, locals, dst, ehs::Str_8(g_valueTemp));

	bool named = false, moved = false;
	ehs::Str_8 srcName;
	if (!MaterializeClassPtr(compiler, text, lang, locals, rhs, named, srcName, moved))
		return false;
	LocalVar *src = FindLocal(locals, srcName);
	if (!src)
		return false;
	/* The function ends here, so its own objects are handed to the caller like a temporary. A member, a parameter,
	   or *ptr has another owner and is copied. */
	if (!src->isPtr && !src->isStatic)
		return EmitHandOver(compiler, text, lang, locals, dst, srcName);
	const bool copy = !moved && (ClassHasCopyCtor(compiler, g_fnRetType) ||
		(!FindDestructor(compiler, g_fnRetType) && !ClassHasUserMove(compiler, g_fnRetType)));
	return EmitClassTransfer(compiler, text, lang, locals, dst, srcName, !copy);
}

struct ClassVTable
{
	ehs::Str_8 className;
	ehs::Str_8 dtorName;
	ehs::Array<ehs::Str_8> keys;
	ehs::Array<ehs::Str_8> impls;
	/* A method can have several slots, because parents from different libraries may number it differently. */
	ehs::Array<ehs::UInt_32> slots;
	bool imported = false;
	/* This image creates objects of the class. Always so for its own classes. */
	bool used = false;
};

static ehs::Array<ClassVTable> g_classVTables;
/* Slots of the methods that no library numbered. They follow every slot of the libraries. */
static ehs::Array<ehs::Str_8> g_ownVTableKeys;
static ehs::UInt_32 g_ownVTableBase = 2;

static ehs::UInt_32 OwnVTableSlot(const ehs::Str_8 &key)
{
	ehs::UInt_64 i = 0;
	while (i < g_ownVTableKeys.Size() && g_ownVTableKeys[i] != key)
		++i;
	if (i == g_ownVTableKeys.Size())
		g_ownVTableKeys.Push(key);
	return g_ownVTableBase + (ehs::UInt_32)i;
}

ehs::Str_8 MethodVTableKey(Symbol *method)
{
	if (!method)
		return {};
	return CallableShortName(method->GetName()) + "#" + MangleParamList(method->GetParams());
}

ClassVTable *FindClassVTable(const ehs::Str_8 &className)
{
	for (ehs::UInt_64 i = 0; i < g_classVTables.Size(); ++i)
		if (g_classVTables[i].className == className)
			return &g_classVTables[i];
	return nullptr;
}

static void UseClassVTable(const ehs::Str_8 &className)
{
	ClassVTable *table = FindClassVTable(className);
	if (table)
		table->used = true;
}

void BuildOneClassVTable(Compiler *compiler, Symbol *cls, ehs::Array<ehs::UInt_64> &built)
{
	if (!compiler || !cls)
		return;
	for (ehs::UInt_64 i = 0; i < built.Size(); ++i)
		if (built[i] == cls->GetId())
			return;
	if (cls->GetParentName().Size())
	{
		Symbol *parent = FindClassByName(compiler, cls->GetParentName());
		if (parent)
			BuildOneClassVTable(compiler, parent, built);
	}
	ehs::Vector<ehs::Str_8> *extraParents = FindExtraParents(cls->GetName());
	if (extraParents)
	{
		for (ehs::UInt_64 e = 0; e < extraParents->Size(); ++e)
		{
			Symbol *extra = FindClassByName(compiler, (*extraParents)[e]);
			if (extra)
				BuildOneClassVTable(compiler, extra, built);
		}
	}
	built.Push(cls->GetId());

	ClassVTable table;
	table.className = cls->GetName();
	if (cls->GetParentName().Size())
	{
		Symbol *parent = FindClassByName(compiler, cls->GetParentName());
		ClassVTable *parentTable = parent ? FindClassVTable(parent->GetName()) : nullptr;
		if (parentTable)
		{
			table.dtorName = parentTable->dtorName;
			table.keys = parentTable->keys;
			table.impls = parentTable->impls;
			table.slots = parentTable->slots;
		}
	}
	if (extraParents)
	{
		for (ehs::UInt_64 e = 0; e < extraParents->Size(); ++e)
		{
			ClassVTable *extraTable = FindClassVTable((*extraParents)[e]);
			if (!extraTable)
				continue;
			for (ehs::UInt_64 k = 0; k < extraTable->keys.Size(); ++k)
			{
				bool have = false;
				ehs::Str_8 impl = extraTable->impls[k];
				for (ehs::UInt_64 t = 0; t < table.keys.Size(); ++t)
				{
					if (table.keys[t] == extraTable->keys[k])
					{
						impl = table.impls[t];
						if (table.slots[t] == extraTable->slots[k])
							have = true;
					}
					else if (table.slots[t] == extraTable->slots[k])
					{
						SetErrorLine(cls->GetLine());
						LangErr("Class '" + cls->GetName() + "' cannot inherit '" + (*extraParents)[e] +
							"': it was built separately from a library with another parent. Build one library with the other.");
						return;
					}
				}
				if (!have)
				{
					table.keys.Push(extraTable->keys[k]);
					table.impls.Push(impl);
					table.slots.Push(extraTable->slots[k]);
				}
			}
		}
	}
	Symbol *dtor = FindDestructor(compiler, cls->GetName());
	if (dtor)
		table.dtorName = dtor->GetName();

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::FUNCTION && sym->GetType() != SymbolType::METHOD)
			continue;
		if (sym->IsStatic() || !sym->IsVirt())
			continue;
		if (ClassOwnerOf(compiler, sym->GetName()) != cls->GetName())
			continue;
		ehs::Str_8 key = MethodVTableKey(sym);
		ehs::Str_8 impl = sym->IsPure() ? ehs::Str_8() : sym->GetName();
		bool replaced = false;
		for (ehs::UInt_64 k = 0; k < table.keys.Size(); ++k)
		{
			if (table.keys[k] == key)
			{
				table.impls[k] = impl;
				if (!replaced && !sym->IsExternal())
					sym->SetSlot(table.slots[k]);
				replaced = true;
			}
		}
		if (!replaced)
		{
			if (!sym->GetSlot())
				sym->SetSlot(OwnVTableSlot(key));
			table.keys.Push(key);
			table.impls.Push(impl);
			table.slots.Push(sym->GetSlot());
		}
	}
	table.imported = cls->IsExternal();
	table.used = !table.imported;
	g_classVTables.Push((ClassVTable &&)table);

	/* The constructor of an imported class stores the table of the library.
	   A constructor compiled in this image needs a table here. */
	bool localCtor = false;
	{
		const ehs::Array<Symbol> *all = compiler->GetSymbols();
		ehs::Str_8 prefix = cls->GetName() + ".";
		for (ehs::UInt_64 i = 0; all && i < all->Size(); ++i)
		{
			const Symbol &sym = (*all)[i];
			if (sym.GetType() != SymbolType::CONSTRUCTOR || sym.IsExternal())
				continue;
			if (sym.GetName().Size() >= prefix.Size() &&
				ehs::Str_8(&sym.GetName()[0], prefix.Size()) == prefix)
			{
				localCtor = true;
				break;
			}
		}
	}
	if (!cls->IsExternal() || !ClassChainHasConstructor(compiler, cls->GetName()) || localCtor)
	{
		Symbol *existingVt = compiler->GetSymbol(SymbolType::VARIABLE, VTableSymbolName(cls->GetName()));
		if (!existingVt || existingVt->IsExternal())
		{
			Symbol vt(SymbolType::VARIABLE, VTableSymbolName(cls->GetName()), 0);
			vt.SetSize((2 + table.keys.Size()) * 8);
			compiler->AddSymbol((Symbol &&)vt);
		}
	}
}

void BuildClassVTables(Compiler *compiler)
{
	while (g_classVTables.Size())
		g_classVTables.Pop();
	if (!compiler)
		return;
	{
		Symbol *ready = compiler->GetSymbol(SymbolType::VARIABLE, ehs::Str_8("$vtables_ready"));
		if (!ready || ready->IsExternal())
		{
			Symbol localReady(SymbolType::VARIABLE, ehs::Str_8("$vtables_ready"), 0);
			localReady.SetSize(8);
			compiler->AddSymbol((Symbol &&)localReady);
		}
	}
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	while (g_ownVTableKeys.Size())
		g_ownVTableKeys.Pop();
	g_ownVTableBase = 2;
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
		if ((*symbols)[i].IsExternal() && (*symbols)[i].GetSlot() >= g_ownVTableBase)
			g_ownVTableBase = (*symbols)[i].GetSlot() + 1;
	ehs::Array<ehs::UInt_64> built;
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *cls = &(*symbols)[i];
		if (cls->GetType() != SymbolType::CLASS)
			continue;
		BuildOneClassVTable(compiler, cls, built);
	}

	g_vtableSlotCount = 2;
	for (ehs::UInt_64 i = 0; i < g_classVTables.Size(); ++i)
		for (ehs::UInt_64 k = 0; k < g_classVTables[i].slots.Size(); ++k)
			if (g_classVTables[i].slots[k] >= g_vtableSlotCount)
				g_vtableSlotCount = g_classVTables[i].slots[k] + 1;
	for (ehs::UInt_64 i = 0; i < g_classVTables.Size(); ++i)
	{
		Symbol *vt = compiler->GetSymbol(SymbolType::VARIABLE, VTableSymbolName(g_classVTables[i].className));
		if (vt)
			vt->SetSize((ehs::UInt_64)g_vtableSlotCount * 8);
	}
}

ehs::SInt_32 FindVTableMethodSlot(Compiler *compiler, const ehs::Str_8 &className, Symbol *method)
{
	Symbol *cls = FindClassByName(compiler, className);
	ClassVTable *table = FindClassVTable(cls ? cls->GetName() : className);
	if (!table || !method)
		return -1;
	ehs::Str_8 key = MethodVTableKey(method);
	for (ehs::UInt_64 i = 0; i < table->keys.Size(); ++i)
		if (table->keys[i] == key)
		{
			return (ehs::SInt_32)table->slots[i];
		}
	return -1;
}

bool TypeIsInterface(const ehs::Str_8 &className)
{
	for (ehs::UInt_64 i = 0; i < g_interfaces.Size(); ++i)
	{
		if (g_interfaces[i] == className)
			return true;
		if (g_interfaces[i].Size() > className.Size() &&
			NameEndsWith(g_interfaces[i], className))
			return true;
	}
	return false;
}

bool ClassIsAbstract(Compiler *compiler, const ehs::Str_8 &className)
{
	if (TypeIsInterface(className))
		return true;
	Symbol *cls = FindClassByName(compiler, className);
	if (cls && TypeIsInterface(cls->GetName()))
		return true;
	ClassVTable *table = FindClassVTable(cls ? cls->GetName() : className);
	if (!table)
		return false;
	for (ehs::UInt_64 i = 0; i < table->impls.Size(); ++i)
		if (!table->impls[i].Size())
			return true;
	return false;
}

bool CheckConcreteClass(Compiler *compiler, const ehs::Str_8 &className)
{
	if (!ClassIsAbstract(compiler, className))
		return true;
	Symbol *cls = FindClassByName(compiler, className);
	if (TypeIsInterface(className) || (cls && TypeIsInterface(cls->GetName())))
	{
		LangErr("Interface '" + (cls ? cls->GetName() : className) + "' cannot be constructed.");
		return false;
	}
	LangErr("Class '" + (cls ? cls->GetName() : className) + "' is abstract.");
	return false;
}

void EmitClassVTableData(Compiler *compiler)
{
	Section *dataSect = compiler ? compiler->GetSection(".data") : nullptr;
	if (!dataSect)
		return;
	static ehs::Byte zero[] = {0, 0, 0, 0, 0, 0, 0, 0};
	Symbol *ready = compiler->GetSymbol(SymbolType::VARIABLE, ehs::Str_8("$vtables_ready"));
	if (ready && !ready->IsExternal())
	{
		ehs::UInt_8 padding = (8 - (dataSect->Size() % 8)) % 8;
		if (padding)
			dataSect->Push(zero, padding);
		ready->SetAddress(dataSect->Size());
		ready->SetSize(8);
		dataSect->Push(zero, 8);
	}
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *cls = &(*symbols)[i];
		if (cls->GetType() != SymbolType::CLASS)
			continue;
		Symbol *vt = compiler->GetSymbol(SymbolType::VARIABLE, VTableSymbolName(cls->GetName()));
		ClassVTable *table = FindClassVTable(cls->GetName());
		if (!vt || !table)
			continue;
		ehs::UInt_8 padding = (8 - (dataSect->Size() % 8)) % 8;
		if (padding)
			dataSect->Push(zero, padding);
		vt->SetAddress(dataSect->Size());
		ehs::UInt_64 slots = g_vtableSlotCount;
		vt->SetSize(slots * 8);
		ehs::UInt_64 typeId = cls->GetId();
		dataSect->Push((ehs::Byte *)&typeId, 8);
		for (ehs::UInt_64 s = 1; s < slots; ++s)
			dataSect->Push(zero, 8);
	}
}

/* Set once the init function of this image has run. */
const char *const g_initDoneName = "$static.library_ready";
const char *const g_libraryInitPrefix = "$library_init_";

void EmitLibraryReadyData(Compiler *compiler)
{
	Section *dataSect = compiler ? compiler->GetSection(".data") : nullptr;
	if (!dataSect)
		return;
	static ehs::Byte zero[] = {0, 0, 0, 0, 0, 0, 0, 0};
	ehs::UInt_8 padding = (8 - (dataSect->Size() % 8)) % 8;
	if (padding)
		dataSect->Push(zero, padding);
	Symbol ready(SymbolType::VARIABLE, ehs::Str_8(g_initDoneName), 0);
	ready.SetSize(8);
	ready.SetAddress(dataSect->Size());
	compiler->AddSymbol((Symbol &&)ready);
	dataSect->Push(zero, 8);
}

/* A library has no entry point, so whatever links it runs the function that constructs its global objects. */
ehs::Array<ehs::Str_8> ImportedLibraryInits(const Compiler *compiler)
{
	ehs::Array<ehs::Str_8> names;
	const ehs::UInt_64 prefix = ehs::Str_8(g_libraryInitPrefix).Size();
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		const Symbol &sym = (*symbols)[i];
		if (sym.IsExternal() && sym.GetType() == SymbolType::FUNCTION && sym.GetName().Size() > prefix &&
			ehs::Str_8(&sym.GetName()[0], prefix) == g_libraryInitPrefix)
			names.Push(sym.GetName());
	}
	return names;
}

void EmitStoreAbs64AtSaved(Compiler *compiler, Section *text, const ehs::Str_8 &symName)
{
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0); // x1 = dest
		ehs::UInt_64 immAt = text->Size();
		A64_EmitMovX0Imm64(text, 0);
		compiler->AddReloc({immAt, ehs::Str_8(symName), RelocType::ABS64});
		A64_EmitInsn(text, 0xF9000020); // str x0, [x1]
		return;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC2); // mov rdx, rax
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, ehs::Str_8(symName), RelocType::ABS64});
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x02); // mov [rdx], rax
}

void EmitVTableInitFunction(Compiler *compiler, Section *text)
{
	if (!compiler || !text)
		return;
	Symbol *initSym = compiler->GetSymbol(SymbolType::FUNCTION, ehs::Str_8("$vtable_init"));
	if (!initSym || initSym->IsExternal())
	{
		Symbol fn(SymbolType::FUNCTION, ehs::Str_8("$vtable_init"), 0);
		compiler->AddSymbol((Symbol &&)fn);
		initSym = compiler->GetSymbol(SymbolType::FUNCTION, ehs::Str_8("$vtable_init"));
	}
	if (initSym)
		initSym->SetAddress(text->Size());

	EmitPrologue(text);
	ehs::UInt_64 subAt = text->Size();
	EmitSubRspImm32(text, 0);
	Symbol *ready = compiler->GetSymbol(SymbolType::VARIABLE, ehs::Str_8("$vtables_ready"));
	if (ready)
		EmitLoadGlobalToRax(compiler, text, ready);
	else
		EmitMovEaxImm32(text, 0);
	EmitCmpRaxImm64(text, 0);
	ehs::UInt_64 fillAt = text->Size();
	EmitJeRel32(text, 0);
	PatchFrameSub(text, subAt, 48);
	EmitEpilogue(text);

	ehs::UInt_64 fillStart = text->Size();
	PatchCondBrRel(text, fillAt, fillStart);

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *cls = &(*symbols)[i];
		if (cls->GetType() != SymbolType::CLASS)
			continue;
		ClassVTable *table = FindClassVTable(cls->GetName());
		Symbol *vt = compiler->GetSymbol(SymbolType::VARIABLE, VTableSymbolName(cls->GetName()));
		if (!table || !vt || !table->used)
			continue;
		if (table->dtorName.Size())
		{
			EmitLoadGlobalAddrToRax(compiler, text, vt);
			EmitAddRaxImm(text, 8);
			EmitStoreAbs64AtSaved(compiler, text, table->dtorName);
		}
		for (ehs::UInt_64 s = 0; s < table->impls.Size(); ++s)
		{
			if (!table->impls[s].Size())
				continue;
			ehs::UInt_32 slot = table->slots[s];
			EmitLoadGlobalAddrToRax(compiler, text, vt);
			EmitAddRaxImm(text, slot * 8);
			EmitStoreAbs64AtSaved(compiler, text, table->impls[s]);
		}
	}

	if (ready)
	{
		EmitMovRaxImm64(text, 1);
		if (!EmitStoreRaxToGlobal(compiler, text, ready))
			EmitMovEaxImm32(text, 0);
	}
	PatchFrameSub(text, subAt, 48);
	EmitEpilogue(text);
}

bool EmitVirtualDestructorPtr(Compiler *compiler, Section *text, ehs::UInt_32 ptrOff)
{
	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	EmitLoadLocalRax64(text, ptrOff);
	EmitLoadTypeIdFromRax(text);
	EmitAddRaxImm(text, 8);
	EmitLoadTypeIdFromRax(text);
	EmitCmpRaxImm64(text, 0);
	ehs::UInt_64 skipAt = text->Size();
	EmitJeRel32(text, 0);
	if (!sysv)
		EmitSubRspImm32(text, 0x28);
	EmitLoadArgLocal64(text, sysv, 0, ptrOff);
	EmitVirtualDispatchCall(compiler, text, sysv, false, 1);
	if (!sysv)
		EmitAddRspImm32(text, 0x28);
	PatchCondBrRel(text, skipAt, text->Size());
	return true;
}

Symbol *FindClassMethodWithParams(Compiler *compiler, const ehs::Str_8 &className, const ehs::Str_8 &method,
	const ehs::Array<SymbolParam> &params)
{
	const ehs::Array<Symbol> *symbols = compiler ? compiler->GetSymbols() : nullptr;
	Symbol *cls = FindClassByName(compiler, className);
	ehs::Str_8 owner = cls ? cls->GetName() : className;
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::FUNCTION && sym->GetType() != SymbolType::METHOD)
			continue;
		if (ClassOwnerOf(compiler, sym->GetName()) != owner)
			continue;
		if (CallableShortName(sym->GetName()) != method)
			continue;
		if (SameParamList(sym->GetParams(), params))
			return sym;
	}
	return nullptr;
}

Symbol *FindRuntimeMethodOverride(Compiler *compiler, const ehs::Str_8 &runtimeClass, const ehs::Str_8 &method,
	const ehs::Array<SymbolParam> &params)
{
	Symbol *current = FindClassByName(compiler, runtimeClass);
	for (ehs::UInt_64 guard = 0; current && guard < 64; ++guard)
	{
		Symbol *found = FindClassMethodWithParams(compiler, current->GetName(), method, params);
		if (found)
			return found;
		ehs::Vector<ehs::Str_8> *extras = FindExtraParents(current->GetName());
		if (extras)
		{
			for (ehs::UInt_64 e = 0; e < extras->Size(); ++e)
			{
				Symbol *foundExtra = FindRuntimeMethodOverride(compiler, (*extras)[e], method, params);
				if (foundExtra)
					return foundExtra;
			}
		}
		if (!current->GetParentName().Size())
			break;
		current = FindClassByName(compiler, current->GetParentName());
	}
	return nullptr;
}

bool MethodHasDerivedOverride(Compiler *compiler, const ehs::Str_8 &declaredClass, Symbol *method)
{
	if (!compiler || !method)
		return false;
	Symbol *base = FindClassByName(compiler, declaredClass);
	if (!base)
		return false;
	ehs::Str_8 shortName = CallableShortName(method->GetName());
	ehs::Str_8 staticName = method->GetName();
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		Symbol *cls = &(*symbols)[i];
		if (cls->GetType() != SymbolType::CLASS)
			continue;
		if (!ClassIsOrDerivesFrom(compiler, cls, base))
			continue;
		Symbol *impl = FindRuntimeMethodOverride(compiler, cls->GetName(), shortName, method->GetParams());
		if (impl && impl->GetName() != staticName)
			return true;
	}
	return false;
}

bool EmitVirtualInstanceCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &recvName, const ehs::Str_8 &declaredClass, Symbol *method,
	const ehs::Vector<ehs::Vector<Token>> &callArgs)
{
	(void)recvName;
	if (!method)
		return false;
	ehs::Str_8 staticName = method->GetName();
	method = FindCallableByName(compiler, staticName);
	ehs::SInt_32 slot = -1;
	if (method && method->IsVirt())
		slot = FindVTableMethodSlot(compiler, declaredClass, method);
	return EmitFunctionCall(compiler, text, lang, locals, method, callArgs, slot);
}

bool EmitResolvedCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &callName, Symbol *fn, const ehs::Vector<ehs::Vector<Token>> &args)
{
	if (fn && FunctionTakesThis(compiler, fn) && callName.Size() && !NameHasScopeSep(callName) &&
		g_stmtThisType.Size())
	{
		ehs::Str_8 methodName = fn->GetName();
		ehs::Vector<ehs::Vector<Token>> callArgs;
		ehs::Vector<Token> thisArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, ehs::Str_8("this")));
		callArgs.Push((ehs::Vector<Token> &&)thisArg);
		for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
			callArgs.Push(args[i]);
		return EmitVirtualInstanceCall(compiler, text, lang, locals, ehs::Str_8("this"), g_stmtThisType,
			FindCallableByName(compiler, methodName), callArgs);
	}
	return EmitFunctionCall(compiler, text, lang, locals, fn, args, -1, false);
}

bool TryCompileMethodCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr, bool *recognized, ehs::Str_8 *called)
{
	if (recognized)
		*recognized = false;

	/* o.inner.Method(), inner.Method(), o.items[i].Method(), Make().Method() */
	ehs::UInt_64 callOpen = 0;
	if (expr.Size() >= 5 && expr[expr.Size() - 1].GetValue() == ")" && OpenOfLastBracket(expr, callOpen) &&
		callOpen >= 3 && expr[callOpen - 1].GetType() == TokenT::IDENTIFIER &&
		(expr[callOpen - 2].GetValue() == "." || expr[callOpen - 2].GetValue() == "->"))
	{
		const ehs::Array<Token> receiver(&expr[0], callOpen - 2);
		PathType path;
		const bool named = receiver.Size() == 1 && !GeneralPath(compiler, lang, locals, receiver, path) &&
			(receiver[0].GetValue() == "this" ||
			FindLocal(locals, receiver[0].GetValue()) || FindGlobalVariable(compiler, receiver[0].GetValue()) ||
			(g_stmtThisType.Size() && FindStaticMember(compiler, g_stmtThisType, receiver[0].GetValue())));
		ehs::UInt_64 indexClose = 0;
		const bool indexed = ClassIndexAccessShape(receiver, indexClose) && indexClose + 1 == receiver.Size();
		if (!named && !(receiver.Size() == 2 && receiver[0].GetValue() == "*") &&
			PathTypeOf(compiler, lang, locals, receiver, path) && (path.general || !indexed) &&
			path.kind != PathKind::ARRAY && FindClassByName(compiler, path.typeName))
		{
			ehs::Str_8 objName;
			if (!EmitPathBase(compiler, text, lang, locals, receiver) ||
				!SpillClassReceiver(compiler, text, locals, path.typeName, objName))
				return false;
			locals[locals.Size() - 1].pointeeConst =
				path.kind == PathKind::POINTER ? path.pointeeConst : path.isConst;
			ehs::Array<Token> rewritten;
			rewritten.Push(Token(TokenT::IDENTIFIER, objName));
			for (ehs::UInt_64 i = callOpen - 2; i < expr.Size(); ++i)
				rewritten.Push(expr[i]);
			if (TryCompileMethodCall(compiler, text, lang, locals, rewritten, recognized, called))
				return true;
			if (recognized && !*recognized)
			{
				*recognized = true;
				LangErr("'" + path.typeName + "' has no matching method '" + expr[callOpen - 1].GetValue() + "'.");
			}
			return false;
		}
	}

	{
		ehs::UInt_64 close = 0;
		if (ClassIndexAccessShape(expr, close) && close + 3 < expr.Size() &&
			(expr[close + 1].GetValue() == "." || expr[close + 1].GetValue() == "->") &&
			expr[close + 2].GetType() == TokenT::IDENTIFIER && expr[close + 3].GetValue() == "(")
		{
			ehs::UInt_64 callClose = 0;
			if (!MatchCallParens(expr, close + 3, callClose) || callClose + 1 != expr.Size())
				return false;
			ehs::Array<Token> indexExpr(&expr[0], close + 1);
			ehs::Str_8 objName;
			ehs::Str_8 className;
			if (!BindClassIndexExpr(compiler, text, lang, locals, indexExpr, objName, className))
				return false;
			ehs::Array<Token> rewritten;
			rewritten.Push(Token(TokenT::IDENTIFIER, objName));
			rewritten.Push(expr[close + 1]);
			for (ehs::UInt_64 i = close + 2; i < expr.Size(); ++i)
				rewritten.Push(expr[i]);
			return TryCompileMethodCall(compiler, text, lang, locals, rewritten, recognized, called);
		}
	}

	if (expr.Size() < 4 || expr[0].GetType() != TokenT::IDENTIFIER)
		return false;
	if (!((expr[1].GetValue() == "." || expr[1].GetValue() == "->") && expr[2].GetType() == TokenT::IDENTIFIER &&
		expr[3].GetValue() == "("))
		return false;
	LocalVar *obj = FindLocal(locals, expr[0].GetValue());
	if (!obj && expr[0].GetValue() != "this")
	{
		if (!BindGlobalClassReceiver(compiler, text, locals, expr[0].GetValue()))
			return false;
		obj = FindLocal(locals, expr[0].GetValue());
	}
	if (!obj && expr[0].GetValue() != "this")
		return false;
	ehs::Str_8 className;
	if (expr[0].GetValue() == "this")
		className = g_stmtThisType;
	else
		className = obj->typeName;
	if (!FindClassByName(compiler, className))
		return false;
	ehs::UInt_64 close = 0;
	if (!MatchCallParens(expr, 3, close) || close + 1 != expr.Size())
		return false;
	ehs::Vector<ehs::Vector<Token>> userArgs;
	CollectCallArgs(expr, 3, close, userArgs);
	Symbol *method = FindClassMethodOverload(compiler, lang, locals, className, expr[2].GetValue(), userArgs);
	if (!method)
		return false;
	if (recognized)
		*recognized = true;
	if (!CheckSymbolAccess(compiler, method))
		return false;
	if (method->IsStatic())
	{
		LangErr("Static method '" + expr[2].GetValue() + "' is called as " + className + "::" +
			expr[2].GetValue() + "().");
		return false;
	}
	ehs::Str_8 methodName = method->GetName();
	if (called)
		*called = methodName;
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, expr[0].GetValue()));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	for (ehs::UInt_64 i = 0; i < userArgs.Size(); ++i)
		callArgs.Push((ehs::Vector<Token> &&)userArgs[i]);
	method = FindCallableByName(compiler, methodName);
	return EmitVirtualInstanceCall(compiler, text, lang, locals, expr[0].GetValue(), className, method, callArgs);
}

bool TryCompileClassBinary(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &lhs, const ehs::Array<Token> &rhs, const ehs::Str_8 &op)
{
	ehs::Str_8 objName;
	ehs::Str_8 className;
	const bool named = ClassConvSource(compiler, locals, lhs, objName, className);
	/* A field, an element, a call, or another operator result: a.b + c, a[1] + b, a.Copy() + b, a + b + c. */
	if (!named && (!lhs.Size() || !ExprYieldsClass(compiler, locals, lhs, className)))
		return false;
	if (!FindClassByName(compiler, className))
		return false;
	bool fits = false;
	Symbol *method = ClassOperatorFor(compiler, lang, locals, className, op, rhs, &fits);
	if (!method || (!fits && FindFreeOperatorFor(compiler, locals, lhs, rhs, op, &className)))
		return false;
	ehs::Str_8 methodName = method->GetName();
	if (!named)
	{
		bool owned = false, moved = false;
		if (!MaterializeClassPtr(compiler, text, lang, locals, lhs, owned, objName, moved))
			return false;
	}
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, objName));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	ehs::Vector<Token> rhsArg;
	for (ehs::UInt_64 i = 0; i < rhs.Size(); ++i)
		rhsArg.Push(rhs[i]);
	callArgs.Push((ehs::Vector<Token> &&)rhsArg);
	method = FindCallableByName(compiler, methodName);
	return EmitVirtualInstanceCall(compiler, text, lang, locals, objName, className, method, callArgs);
}

struct FreeOpArgTy
{
	ehs::Str_8 typeName;
	bool pointer = false;
	bool stringLit = false;
};

bool InferFreeOpArgTy(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &expr,
	FreeOpArgTy &out)
{
	out = {};
	if (expr.Size() >= 2 && expr[0].GetValue() == "(" && expr[expr.Size() - 1].GetValue() == ")")
	{
		ehs::Array<Token> inner(&expr[1], expr.Size() - 2);
		return InferFreeOpArgTy(compiler, locals, inner, out);
	}
	if (expr.Size() != 1)
		return ExprYieldsClass(compiler, locals, expr, out.typeName);
	if (expr[0].GetType() == TokenT::STRING)
	{
		out.typeName = ehs::Str_8("Char_8");
		out.pointer = true;
		out.stringLit = true;
		return true;
	}
	if (expr[0].GetType() == TokenT::NUMBER)
	{
		out.typeName = ehs::Str_8("UInt_64");
		return true;
	}
	if (expr[0].GetType() != TokenT::IDENTIFIER)
		return false;
	LocalVar *local = FindLocal(locals, expr[0].GetValue());
	if (local)
	{
		out.typeName = local->typeName;
		/* References and class parameters are stored as addresses but are not pointers in the source. */
		out.pointer = (local->isPtr && !local->isRef && !local->isClassVal && !local->isGlobalObj) ||
			TypeNameIsArray(local->typeName);
		return out.typeName.Size() != 0;
	}
	Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
	if (!global)
		return false;
	out.typeName = global->GetValueType();
	return out.typeName.Size() != 0;
}

bool FreeOpParamMatches(const SymbolParam &param, const FreeOpArgTy &arg)
{
	if (param.pointer)
	{
		if (!arg.pointer)
			return false;
		if (param.typeName == arg.typeName)
			return true;
		return arg.stringLit && param.typeName == "Char_8";
	}
	if (arg.pointer)
		return false;
	return param.typeName == arg.typeName;
}

bool FreeOpNameMatches(const ehs::Str_8 &full, const ehs::Str_8 &op)
{
	ehs::Str_8 bare = CallableShortName(full);
	if (bare == op)
		return true;
	if (bare.Size() <= op.Size() + 1)
		return false;
	for (ehs::UInt_64 i = 0; i < op.Size(); ++i)
		if (bare[i] != op[i])
			return false;
	return bare[op.Size()] == '$';
}

Symbol *FindFreeOperator(Compiler *compiler, const ehs::Str_8 &op, const FreeOpArgTy &lhs, const FreeOpArgTy &rhs)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	if (!symbols)
		return nullptr;
	Symbol *found = nullptr;
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::FUNCTION)
			continue;
		if (ClassOwnerOf(compiler, sym->GetName()).Size())
			continue;
		if (!FreeOpNameMatches(sym->GetName(), op))
			continue;
		if (sym->GetParams().Size() != 2)
			continue;
		if (!FreeOpParamMatches(sym->GetParams()[0], lhs) || !FreeOpParamMatches(sym->GetParams()[1], rhs))
			continue;
		found = sym;
		break;
	}
	return found;
}

bool HasFreeOperator(Compiler *compiler, const ehs::Str_8 &op)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; symbols && i < symbols->Size(); ++i)
	{
		const Symbol &sym = (*symbols)[i];
		if (sym.GetType() == SymbolType::FUNCTION && sym.GetParams().Size() == 2 &&
			FreeOpNameMatches(sym.GetName(), op) && !ClassOwnerOf(compiler, sym.GetName()).Size())
			return true;
	}
	return false;
}

Symbol *FindFreeOperatorFor(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &lhs,
	const ehs::Array<Token> &rhs, const ehs::Str_8 &op, const ehs::Str_8 *lhsClass, bool lhsNotClass)
{
	if (!HasFreeOperator(compiler, op))
		return nullptr;
	FreeOpArgTy leftTy;
	FreeOpArgTy rightTy;
	if (lhsClass)
		leftTy.typeName = *lhsClass;
	else if (lhsNotClass && !(lhs[0].GetValue() == "(" && lhs[lhs.Size() - 1].GetValue() == ")"))
		return nullptr;
	else if (!InferFreeOpArgTy(compiler, locals, lhs, leftTy))
		return nullptr;
	if (!InferFreeOpArgTy(compiler, locals, rhs, rightTy))
		return nullptr;
	return FindFreeOperator(compiler, op, leftTy, rightTy);
}

bool TryCompileFreeBinary(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &lhs, const ehs::Array<Token> &rhs, const ehs::Str_8 &op)
{
	Symbol *fn = FindFreeOperatorFor(compiler, locals, lhs, rhs, op);
	if (!fn)
		return false;
	ehs::Str_8 fnName = fn->GetName();
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> leftArg;
	for (ehs::UInt_64 i = 0; i < lhs.Size(); ++i)
		leftArg.Push(lhs[i]);
	ehs::Vector<Token> rightArg;
	for (ehs::UInt_64 i = 0; i < rhs.Size(); ++i)
		rightArg.Push(rhs[i]);
	callArgs.Push((ehs::Vector<Token> &&)leftArg);
	callArgs.Push((ehs::Vector<Token> &&)rightArg);
	fn = FindCallableByName(compiler, fnName);
	return EmitFunctionCall(compiler, text, lang, locals, fn, callArgs);
}

bool ClassCompoundReceiver(Compiler *compiler, ehs::Vector<LocalVar> &locals, const ehs::Array<Token> &lhs,
	ehs::Str_8 &recvName, ehs::Str_8 &className)
{
	recvName = {};
	className = {};
	if (lhs.Size() == 2 && lhs[0].GetValue() == "*" && lhs[1].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *ptr = FindLocal(locals, lhs[1].GetValue());
		if (!LocalIsClassPointer(compiler, ptr))
			return false;
		recvName = lhs[1].GetValue();
		className = ptr->typeName;
		return true;
	}
	if (lhs.Size() != 1 || lhs[0].GetType() != TokenT::IDENTIFIER)
		return false;
	recvName = lhs[0].GetValue();
	if (lhs[0].GetValue() == "this")
	{
		if (!g_stmtThisType.Size() || !FindClassByName(compiler, g_stmtThisType))
			return false;
		className = g_stmtThisType;
		return true;
	}
	LocalVar *local = FindLocal(locals, recvName);
	if (LocalIsClassObject(compiler, local))
	{
		className = local->typeName;
		return true;
	}
	Symbol *global = FindGlobalVariable(compiler, recvName);
	if (GlobalIsClassObject(compiler, global))
	{
		className = global->GetValueType();
		return true;
	}
	return false;
}

bool EmitClassCompoundAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &recvName, const ehs::Str_8 &className, const ehs::Array<Token> &rhs, const ehs::Str_8 &op)
{
	LocalVar *recv = FindLocal(locals, recvName);
	if (LocalPointeeIsConst(recv) && !g_inConstructor)
		return RejectPointeeWrite(recvName);
	if (recvName == "this" && g_thisConst && !g_inConstructor)
		return RejectConstWrite(ehs::Str_8("this"));
	Symbol *method = ClassOperatorFor(compiler, lang, locals, className, op, rhs);
	if (!method)
	{
		if (FindClassOperator(compiler, className, op, false))
			LangErr("Class '" + className + "' has no " + op + " operator that takes the number '" + PathText(rhs) + "'.");
		else
			LangErr("Class '" + className + "' has no " + op + " operator.");
		return false;
	}
	if (!CheckSymbolAccess(compiler, method))
		return false;
	ehs::Str_8 methodName = method->GetName();
	ehs::Vector<ehs::Vector<Token>> callArgs;
	ehs::Vector<Token> thisArg;
	thisArg.Push(Token(TokenT::IDENTIFIER, recvName));
	callArgs.Push((ehs::Vector<Token> &&)thisArg);
	ehs::Vector<Token> rhsArg;
	for (ehs::UInt_64 i = 0; i < rhs.Size(); ++i)
		rhsArg.Push(rhs[i]);
	callArgs.Push((ehs::Vector<Token> &&)rhsArg);
	method = FindCallableByName(compiler, methodName);
	return EmitVirtualInstanceCall(compiler, text, lang, locals, recvName, className, method, callArgs);
}

void EmitMovRdiImm64(Section *sect, ehs::UInt_64 value)
{
	if (EmitIsAArch64()) { A64_EmitMovX0Imm64(sect, value); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0xBF);
	EmitU64(sect, value);
}

bool EmitCallSymbol(Compiler *compiler, Section *text, Symbol *fn)
{
	if (!fn)
		return false;
	/* Snapshot before any further codegen that might AddSymbol (Array realloc). */
	ehs::Str_8 fnName = fn->GetName();

	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	if (!sysv)
		EmitSubRspImm32(text, 0x28);

	ehs::UInt_64 callAt = text->Size();
	EmitCallRel32(text, 0);

	if (!sysv)
		EmitAddRspImm32(text, 0x28);

	compiler->AddReloc({EmitCallRelocOffset(callAt), (ehs::Str_8 &&)fnName, RelocType::CALL_REL32});
	return true;
}

Symbol *FindHeapOperator(Compiler *compiler, const ehs::Str_8 &name)
{
	Symbol *fn = FindFunctionByCallName(compiler, "ehs::Heap::" + name);
	if (!fn)
		fn = FindFunctionByCallName(compiler, name);
	if (fn || !compiler || compiler->GetMode() != CompileMode::Library)
		return fn;
	/* A static library leaves the heap to the program or shared library that links it. */
	ehs::Str_8 full = ehs::Str_8("ehs::Heap::") + name;
	Symbol heap(SymbolType::FUNCTION, full, 0);
	heap.SetExternal(true);
	heap.SetValueType(name == "OperatorNew" ? ehs::Str_8("UInt_64") : ehs::Str_8("Void"));
	heap.SetReturnKind(name == "OperatorNew" ? ReturnKind::VALUE : ReturnKind::VALUE);
	SymbolParam sizeArg;
	sizeArg.typeName = name == "OperatorNew" ? ehs::Str_8("UInt_64") : ehs::Str_8("UInt_64");
	sizeArg.name = name == "OperatorNew" ? ehs::Str_8("size") : ehs::Str_8("ptr");
	heap.AddParam((SymbolParam &&)sizeArg);
	compiler->AddSymbol((Symbol &&)heap);
	return FindFunctionByCallName(compiler, full);
}

ehs::UInt_64 AlignUp16(ehs::UInt_64 value)
{
	return (value + 15ull) & ~15ull;
}

bool EmitOperatorNew(Compiler *compiler, Section *text, ehs::UInt_64 bytes)
{
	Symbol *fn = FindHeapOperator(compiler, "OperatorNew");
	if (!fn)
	{
		LangErr("Heap OperatorNew not found.");
		return false;
	}

	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS()) || EmitIsAArch64();
	EmitMovImm64ToArg(text, sysv, 0, AlignUp16(bytes ? bytes : 1));
	return EmitCallSymbol(compiler, text, fn);
}

/* rax += the 8-byte local at offset. */
void EmitAddLocalToRax(Section *text, ehs::UInt_32 offset)
{
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0);
		A64_EmitLoadLocalZx(text, offset, 8);
		A64_EmitInsn(text, 0x8B010000u); /* add x0, x0, x1 */
		return;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x03); EmitRbpDisp(text, 0, offset); /* add rax, [rbp - off] */
}

/* Loads a local into the value register of EmitStoreRcxAtRax and keeps rax. */
void EmitLoadLocalToStoreReg(Section *text, ehs::UInt_32 offset)
{
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 2, 0);
		A64_EmitLoadLocalZx(text, offset, 8);
		A64_EmitMovXnXm(text, 1, 0);
		A64_EmitMovXnXm(text, 0, 2);
		return;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitRbpDisp(text, 1, offset); /* mov rcx, [rbp - off] */
}

void EmitScaleRax(Section *text, ehs::UInt_32 factor)
{
	if (factor <= 1)
		return;
	if (EmitIsAArch64())
	{
		A64_EmitMovXImm64(text, 1, factor);
		A64_EmitIntBinOp(text, true, "*");
		return;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC0); EmitU32(text, factor); /* imul rax, rax, imm32 */
}

bool EmitOperatorNewFromRax(Compiler *compiler, Section *text)
{
	Symbol *fn = FindHeapOperator(compiler, "OperatorNew");
	if (!fn)
	{
		LangErr("Heap OperatorNew not found.");
		return false;
	}

	if (EmitIsAArch64())
	{
		A64_EmitTestX0(text);
		A64_EmitMovXImm64(text, 1, 1);
		A64_EmitInsn(text, 0x9A811000u); /* csel x0, x0, x1, ne */
		A64_EmitInsn(text, 0x91003C00u); /* add x0, x0, #15 */
		A64_EmitMovXImm64(text, 1, ~15ull);
		A64_EmitInsn(text, 0x8A010000u); /* and x0, x0, x1 */
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0xC7); EmitU8(text, 0xC1); EmitU32(text, 1); /* mov rcx, 1 */
		EmitU8(text, 0x48); EmitU8(text, 0x85); EmitU8(text, 0xC0); /* test rax, rax */
		EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x44); EmitU8(text, 0xC1); /* cmovz rax, rcx */
		EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xC0); EmitU8(text, 0x0F); /* add rax, 15 */
		EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xE0); EmitU8(text, 0xF0); /* and rax, -16 */
	}

	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS()) || EmitIsAArch64();
	EmitMovRaxToArg(text, sysv, 0);
	return EmitCallSymbol(compiler, text, fn);
}

bool FindCloseBracket(const ehs::Array<Token> &toks, ehs::UInt_64 openAt, ehs::UInt_64 &closeAt)
{
	if (openAt >= toks.Size() || toks[openAt].GetValue() != "[")
		return false;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = openAt; i < toks.Size(); ++i)
	{
		if (toks[i].GetValue() == "[")
			++depth;
		else if (toks[i].GetValue() == "]")
		{
			--depth;
			if (depth == 0)
			{
				closeAt = i;
				return true;
			}
		}
	}
	return false;
}

/* The bracket at openAt closes on the last token. a[0] + b[1] also ends in "]" but is not one index. */
bool IndexEndsExpr(const ehs::Array<Token> &expr, ehs::UInt_64 openAt)
{
	ehs::UInt_64 closeAt = 0;
	return FindCloseBracket(expr, openAt, closeAt) && closeAt + 1 == expr.Size();
}

bool CompileNewToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (expr.Size() < 2 || expr[0].GetType() != TokenT::KEYWORD || expr[0].GetValue() != "New")
		return false;
	if (expr[1].GetType() != TokenT::TYPE && expr[1].GetType() != TokenT::IDENTIFIER)
		return false;

	ehs::Str_8 allocType = expr[1].GetValue();
	ehs::UInt_32 elemSize = TypeAllocSize(compiler, lang, allocType);
	if (!elemSize)
		elemSize = 1;

	if (expr.Size() >= 4 && expr[2].GetValue() == "[")
	{
		ehs::UInt_64 close = 0;
		if (!FindCloseBracket(expr, 2, close) || close + 1 != expr.Size() || close <= 3)
		{
			LangErr("Invalid heap array size for New " + allocType + ".");
			return false;
		}
		ehs::Array<Token> sizeExpr(&expr[3], close - 3);
		if (!CompileExpressionToRax(compiler, text, lang, locals, sizeExpr))
			return false;
		Symbol *arrClass = FindClassByName(compiler, allocType);
		if (arrClass && !CheckConcreteClass(compiler, arrClass->GetName()))
			return false;
		ehs::UInt_32 countOff = AllocFrameSlots(1);
		if (!countOff)
			return false;
		EmitStoreLocalFromRax(text, countOff, 8);
		EmitScaleRax(text, elemSize);
		EmitAddRaxImm(text, 8);
		if (!EmitOperatorNewFromRax(compiler, text))
			return false;
		ehs::UInt_32 rawOff = AllocFrameSlots(1);
		ehs::UInt_32 ptrOff = AllocFrameSlots(1);
		if (!rawOff || !ptrOff)
			return false;
		EmitStoreLocalFromRax(text, rawOff, 8);
		EmitPlantClassArrayCookie(text, rawOff, countOff);
		EmitLoadLocalRax64(text, rawOff);
		EmitAddRaxImm(text, 8);
		EmitStoreLocalFromRax(text, ptrOff, 8);
		if (arrClass)
		{
			if (!EmitConstructClassHeapArray(compiler, text, lang, locals, ptrOff, countOff, arrClass->GetName()))
				return false;
		}
		EmitLoadLocalRax64(text, ptrOff);
		return true;
	}

	ehs::UInt_64 ctorOpen = 0, ctorClose = 0;
	if (expr.Size() >= 4 && expr[2].GetValue() == "(")
	{
		ctorOpen = 2;
		if (!MatchCallParens(expr, ctorOpen, ctorClose) || ctorClose + 1 != expr.Size())
		{
			LangErr("Unsupported New expression for " + allocType + ".");
			return false;
		}
	}
	else if (expr.Size() != 2)
	{
		LangErr("Unsupported New expression for " + allocType + ".");
		return false;
	}
	if (FindClassByName(compiler, allocType) && !CheckConcreteClass(compiler, allocType))
		return false;

	if (EmitIsAArch64())
		A64_EmitMovX0Imm64(text, elemSize);
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0xC7); EmitU8(text, 0xC0); EmitU32(text, elemSize); /* mov rax, imm32 */
	}
	if (!EmitOperatorNewFromRax(compiler, text))
		return false;
	if (!FindClassByName(compiler, allocType))
		return true;

	ehs::UInt_32 ptrOff = AllocFrameSlots(1);
	if (!ptrOff)
		return false;
	EmitStoreLocalFromRax(text, ptrOff, 8);
	ehs::Str_8 tmpName = ehs::Str_8("$new") + ehs::Str_8::FromNum(g_classTempSeq++);
	LocalVar tmp;
	tmp.name = tmpName;
	tmp.typeName = allocType;
	tmp.offset = ptrOff;
	tmp.size = 8;
	tmp.isPtr = true;
	locals.Push((LocalVar &&)tmp);
	EmitLoadLocalRax64(text, ptrOff);
	EmitStoreClassVptr(compiler, text, allocType);

	ehs::Vector<ehs::Vector<Token>> userArgs;
	if (ctorOpen && ctorClose > ctorOpen)
		CollectCallArgs(expr, ctorOpen, ctorClose, userArgs);
	ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, allocType, userArgs);
	if (!ctorName.Size() && (userArgs.Size() || ClassHasConstructor(compiler, allocType)))
	{
		LangErr("No matching constructor for " + allocType + ".");
		return false;
	}
	if (ctorName.Size())
	{
		ehs::Vector<ehs::Vector<Token>> callArgs;
		ehs::Vector<Token> thisArg;
		thisArg.Push(Token(TokenT::IDENTIFIER, tmpName));
		callArgs.Push((ehs::Vector<Token> &&)thisArg);
		for (ehs::UInt_64 ai = 0; ai < userArgs.Size(); ++ai)
			callArgs.Push(userArgs[ai]);
		Symbol *ctor = FindCallableByName(compiler, ctorName);
		if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
			return false;
	}
	else if (!EmitFinishClassConstruction(compiler, text, lang, locals, tmpName, allocType, false))
		return false;
	EmitLoadLocalRax64(text, ptrOff);
	return true;
}

bool EmitCallDestructorPtr(Compiler *compiler, Section *text, const ehs::Str_8 &dtorName, ehs::UInt_32 ptrOff)
{
	Symbol *dtor = FindCallableByName(compiler, dtorName);
	if (!dtor)
		return false;
	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	EmitLoadArgLocal64(text, sysv, 0, ptrOff);
	return EmitCallSymbol(compiler, text, dtor);
}

bool EmitCallDestructorLocal(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, LocalVar *local)
{
	if (!local)
		return true;
	ehs::Str_8 className = local->typeName;
	if (LocalIsClassPointer(compiler, local) || local->isPtr)
		return EmitVirtualDestructorPtr(compiler, text, local->offset);
	Symbol *dtor = FindDestructor(compiler, className);
	if (!dtor)
		return true;
	ehs::Str_8 dtorName = dtor->GetName();
	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	EmitLeaArgLocal(text, sysv, 0, local->offset);
	dtor = FindCallableByName(compiler, dtorName);
	return EmitCallSymbol(compiler, text, dtor);
}

/* && and ?: can skip a temporary, and a loop condition can build one again. Only a live one is destroyed. */
bool EmitDestroyLiveTemp(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, LocalVar *local)
{
	const ehs::UInt_32 liveOff = local->liveOff;
	if (!FindDestructor(compiler, local->typeName))
		return true;
	EmitLoadLocalRax64(text, liveOff);
	EmitRaxTruthyTest(text, ExprVal());
	ehs::UInt_64 skipAt = text->Size();
	EmitJzRel32(text, 0);
	if (!EmitCallDestructorLocal(compiler, text, locals, local))
		return false;
	EmitStoreLocalImm(text, liveOff, 8, 0);
	PatchCondBrRel(text, skipAt, text->Size());
	return true;
}

/* Starts tracking a new temporary. Destroys the object an earlier loop pass left in it. */
bool BeginClassTemp(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	if (!g_trackTemps)
		return true;
	ehs::UInt_32 liveOff = AllocFrameSlots(1);
	LocalVar *local = FindLocal(locals, name);
	if (!liveOff || !local)
		return false;
	local->liveOff = liveOff;
	g_tempLiveOffs.Push(liveOff);
	return EmitDestroyLiveTemp(compiler, text, locals, local);
}

void MarkClassTempLive(Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	LocalVar *local = FindLocal(locals, name);
	if (local && local->liveOff)
		EmitStoreLocalImm(text, local->liveOff, 8, 1);
}

bool EmitDestroyClassLocals(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, ehs::UInt_64 keepCount)
{
	for (ehs::UInt_64 i = locals.Size(); i > keepCount; --i)
	{
		LocalVar *local = &locals[i - 1];
		if (local->isStatic || local->isPtr || local->handedOver)
			continue;
		if (TypeNameIsArray(local->typeName) && LocalIsClassArray(compiler, local))
		{
			Symbol *dtor = FindDestructor(compiler, IndexedTypeName(local->typeName));
			if (!dtor)
				continue;
			const ehs::Str_8 dtorName = dtor->GetName();
			const ehs::UInt_32 elemSize = TypeAllocSize(compiler, g_pathLang, IndexedTypeName(local->typeName));
			const ehs::UInt_32 baseOff = AllocFrameSlots(1);
			if (!baseOff)
				return false;
			EmitLeaRaxLocal(text, local->offset);
			EmitStoreLocalFromRax(text, baseOff, 8);
			if (!EmitForEachElement(text, baseOff, local->size / elemSize, elemSize, true, [&](ehs::UInt_32 addrOff)
				{ return EmitCallDestructorPtr(compiler, text, dtorName, addrOff); }))
				return false;
			continue;
		}
		if (!LocalIsClassObject(compiler, local))
			continue;
		if (local->liveOff)
		{
			if (!EmitDestroyLiveTemp(compiler, text, locals, local))
				return false;
			continue;
		}
		if (!EmitCallDestructorLocal(compiler, text, locals, local))
			return false;
	}
	return true;
}

bool EmitDestructorCleanup(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &className)
{
	Symbol *cls = FindClassByName(compiler, className);
	if (!cls)
		return true;
	ehs::Str_8 owner = cls->GetName();
	LocalVar *th = FindLocal(locals, ehs::Str_8("this"));
	if (!th)
		return true;

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Vector<ehs::UInt_64> memberIdx;
	for (ehs::UInt_64 m = 0; m < symbols->Size(); ++m)
	{
		Symbol *member = &(*symbols)[m];
		if (member->GetType() != SymbolType::MEMBER)
			continue;
		if (!IsOwnMemberOf(member->GetName(), owner))
			continue;
		if (MemberIsPointer(compiler, lang, member) ||
			(member->IsArray() && member->GetReturnKind() == ReturnKind::POINTER) ||
			!ClassNeedsDestruction(compiler, lang, lines, member->GetValueType()))
			continue;
		memberIdx.Push(m);
	}

	for (ehs::UInt_64 n = memberIdx.Size(); n > 0; --n)
	{
		symbols = compiler->GetSymbols();
		Symbol *member = &(*symbols)[memberIdx[n - 1]];
		ehs::UInt_32 off = (ehs::UInt_32)member->GetAddress();
		const ehs::UInt_32 elemSize = TypeAllocSize(compiler, lang, member->GetValueType());
		const ehs::UInt_64 count = member->IsArray() ? member->GetSize() / elemSize : 0;
		ehs::Str_8 memberType = member->GetValueType();
		Symbol *dtor = FindDestructor(compiler, memberType);
		if (!dtor)
			continue;
		ehs::Str_8 dtorName = dtor->GetName();
		ehs::UInt_32 spill = AllocFrameSlots(1);
		if (!spill)
			return false;
		th = FindLocal(locals, ehs::Str_8("this"));
		if (!th)
			return false;
		EmitLoadLocalRax64(text, th->offset);
		EmitAddRaxImm(text, off);
		EmitStoreLocalFromRax(text, spill, 8);
		auto destroy = [&](ehs::UInt_32 addrOff) { return EmitCallDestructorPtr(compiler, text, dtorName, addrOff); };
		if (count ? !EmitForEachElement(text, spill, count, elemSize, true, destroy) : !destroy(spill))
			return false;
	}

	cls = FindClassByName(compiler, owner);
	if (cls && cls->GetParentName().Size() && ClassNeedsDestruction(compiler, lang, lines, cls->GetParentName()))
	{
		Symbol *baseDtor = FindDestructor(compiler, cls->GetParentName());
		if (baseDtor)
		{
			ehs::Str_8 dtorName = baseDtor->GetName();
			th = FindLocal(locals, ehs::Str_8("this"));
			if (!th)
				return false;
			if (!EmitCallDestructorPtr(compiler, text, dtorName, th->offset))
				return false;
		}
	}
	return true;
}

bool EmitReturnDestructors(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<ehs::Array<Token>> &lines, bool saveRax)
{
	ehs::UInt_32 spill = 0;
	if (saveRax)
	{
		spill = AllocFrameSlots(1);
		if (!spill)
			return false;
		EmitStoreLocalFromRax(text, spill, 8);
	}
	if (g_fnStackSizePtr &&
		!EmitDefersDownTo(compiler, text, lang, locals, *g_fnStackSizePtr, g_stmtThisType, 0, false))
		return false;
	if (!EmitDestroyClassLocals(compiler, text, locals, 0))
		return false;
	if (g_inDestructor && !EmitDestructorCleanup(compiler, text, lang, locals, lines, g_stmtThisType))
		return false;
	if (saveRax)
		EmitLoadLocalRax64(text, spill);
	return true;
}

bool EmitOperatorDelete(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &ptrName, bool isArray)
{
	ehs::UInt_32 ptrOff = 0;
	ehs::Str_8 classArrayName;
	LocalVar *local = FindLocal(locals, ptrName);
	if (local)
	{
		if (!isArray && LocalIsClassPointer(compiler, local))
		{
			if (!EmitVirtualDestructorPtr(compiler, text, local->offset))
				return false;
		}
		if (isArray && LocalIsClassPointer(compiler, local))
			classArrayName = local->typeName;
		ptrOff = local->offset;
	}
	else
	{
		if (!g_stmtThisType.Size() || !FindLocal(locals, ehs::Str_8("this")))
		{
			LangErr("Unknown pointer in Del/DelArr: " + ptrName);
			return false;
		}

		Symbol *member = FindMember(compiler, g_stmtThisType, ptrName);
		if (!member)
		{
			LangErr("Unknown pointer in Del/DelArr: " + ptrName);
			return false;
		}
		if (!CheckSymbolAccess(compiler, member))
			return false;
		if (!g_inConstructor && g_thisConst)
			return RejectConstWrite(ehs::Str_8("this"));
		if (!MemberIsPointer(compiler, lang, member))
		{
			LangErr("Del/DelArr needs a pointer: " + ptrName);
			return false;
		}

		if (!EmitMemberLoadToRax(compiler, text, lang, locals, ehs::Str_8("this"), ptrName, g_stmtThisType))
			return false;

		ptrOff = AllocFrameSlots(1);
		if (!ptrOff)
			return false;
		EmitStoreLocalFromRax(text, ptrOff, 8);

		ehs::Str_8 className = member->GetValueType();
		if (!isArray)
		{
			if (FindClassByName(compiler, className))
			{
				if (!EmitVirtualDestructorPtr(compiler, text, ptrOff))
					return false;
			}
		}
		else if (FindClassByName(compiler, className))
			classArrayName = className;
	}

	if (isArray && classArrayName.Size())
		return EmitDestroyClassHeapArray(compiler, text, lang, locals, ptrOff, classArrayName);

	if (isArray)
	{
		EmitLoadLocalRax64(text, ptrOff);
		if (EmitIsAArch64())
			A64_EmitTestX0(text);
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x85); EmitU8(text, 0xC0); /* test rax, rax */
		}
		ehs::UInt_64 skipAt = text->Size();
		EmitJzRel32(text, 0);
		EmitLoadLocalRax64(text, ptrOff);
		EmitSubRaxImm(text, 8);
		EmitStoreLocalFromRax(text, ptrOff, 8);
		Symbol *fn = FindHeapOperator(compiler, ehs::Str_8("OperatorDeleteArray"));
		if (!fn)
		{
			LangErr("Heap OperatorDeleteArray not found.");
			return false;
		}
		EmitLoadArgLocal64(text, Target::UsesSysVAbi(compiler->GetTargetOS()), 0, ptrOff);
		if (!EmitCallSymbol(compiler, text, fn))
			return false;
		PatchCondBrRel(text, skipAt, text->Size());
		return true;
	}

	Symbol *fn = FindHeapOperator(compiler, ehs::Str_8("OperatorDelete"));
	if (!fn)
	{
		LangErr("Heap OperatorDelete not found.");
		return false;
	}

	EmitLoadArgLocal64(text, Target::UsesSysVAbi(compiler->GetTargetOS()), 0, ptrOff);
	return EmitCallSymbol(compiler, text, fn);
}

ehs::UInt_32 TypeAllocSize(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName)
{
	if (TypeNameEndsPointer(typeName))
		return 8;
	Symbol *classSym = FindClassByName(compiler, typeName);
	if (classSym)
		return (ehs::UInt_32)(classSym->GetSize() ? classSym->GetSize() : 1);

	ehs::UInt_8 prim = PrimitiveSize(lang, typeName);
	return prim ? prim : 1;
}

/* Store an immediate at [pointer local + disp], sized for a heap-array element. */
void EmitStoreImmViaPtr(Section *text, ehs::UInt_32 ptrOff, ehs::UInt_32 disp, ehs::UInt_8 size,
	ehs::UInt_64 value)
{
	if (EmitIsAArch64())
	{
		A64_EmitLoadLocalZx(text, ptrOff, 8);
		if (disp)
		{
			if (disp <= 4095)
				A64_EmitInsn(text, 0x91000000u | (disp << 10)); // add x0, x0, #disp
			else
			{
				A64_EmitMovXImm64(text, 1, disp);
				A64_EmitInsn(text, 0x8B010000); // add x0, x0, x1
			}
		}
		A64_EmitMovXImm64(text, 1, value);
		A64_EmitStoreViaX0(text, size);
		return;
	}

	EmitLoadLocalRax64(text, ptrOff);
	if (size == 1)
	{
		EmitU8(text, 0xC6);
		EmitU8(text, 0x80); // mov BYTE PTR [rax+disp32], imm8
		EmitU32(text, disp);
		EmitU8(text, (ehs::UInt_8)value);
	}
	else if (size == 2)
	{
		EmitU8(text, 0x66);
		EmitU8(text, 0xC7);
		EmitU8(text, 0x80); // mov WORD PTR [rax+disp32], imm16
		EmitU32(text, disp);
		EmitU8(text, (ehs::UInt_8)(value & 0xFF));
		EmitU8(text, (ehs::UInt_8)((value >> 8) & 0xFF));
	}
	else if (size == 4)
	{
		EmitU8(text, 0xC7);
		EmitU8(text, 0x80); // mov DWORD PTR [rax+disp32], imm32
		EmitU32(text, disp);
		EmitU32(text, (ehs::UInt_32)value);
	}
	else
	{
		EmitU8(text, 0x48);
		EmitU8(text, 0xB9);
		EmitU64(text, value); // movabs rcx, imm64
		EmitU8(text, 0x48);
		EmitU8(text, 0x89);
		EmitU8(text, 0x88); // mov [rax+disp32], rcx
		EmitU32(text, disp);
	}
}

/* Store rax through an 8-byte pointer local. */
void EmitStoreRaxViaPtr(Section *text, ehs::UInt_32 ptrOff, ehs::UInt_8 size)
{
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0); // x1 = value
		A64_EmitLoadLocalZx(text, ptrOff, 8);
		A64_EmitStoreViaX0(text, size);
		return;
	}

	if (size >= 8)
	{
		EmitU8(text, 0x48);
		EmitU8(text, 0x89);
		EmitU8(text, 0xC1); // mov rcx, rax
	}
	else
	{
		EmitU8(text, 0x89);
		EmitU8(text, 0xC1); // mov ecx, eax
	}
	EmitLoadLocalRax64(text, ptrOff);
	if (size == 1)
	{
		EmitU8(text, 0x88);
		EmitU8(text, 0x08); // mov [rax], cl
	}
	else if (size == 2)
	{
		EmitU8(text, 0x66);
		EmitU8(text, 0x89);
		EmitU8(text, 0x08); // mov [rax], cx
	}
	else if (size == 4)
	{
		EmitU8(text, 0x89);
		EmitU8(text, 0x08); // mov [rax], ecx
	}
	else
	{
		EmitU8(text, 0x48);
		EmitU8(text, 0x89);
		EmitU8(text, 0x08); // mov [rax], rcx
	}
}

bool EmitLoadPtrTypeId(Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName)
{
	LocalVar *local = FindLocal(locals, ptrName);
	if (!local)
		return false;

	EmitLoadLocalRax64(text, local->offset);
	EmitLoadTypeIdFromRax(text); // vptr
	EmitLoadTypeIdFromRax(text); // type id in vtable slot 0
	return true;
}

bool EmitIsAToEax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName,
	const ehs::Str_8 &typeName)
{
	Symbol *base = FindClassByName(compiler, typeName);
	if (!base)
	{
		LangErr("Type check: unknown type \"" + typeName + "\".");
		return false;
	}

	if (!EmitLoadPtrTypeId(text, locals, ptrName))
	{
		LangErr("Type check: unknown pointer \"" + ptrName + "\".");
		return false;
	}

	ehs::Array<ehs::UInt_64> matchIds;
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *cls = &(*symbols)[i];
		if (cls->GetType() != SymbolType::CLASS)
			continue;
		if (ClassIsOrDerivesFrom(compiler, cls, base))
			matchIds.Push(cls->GetId());
	}

	if (!matchIds.Size())
		matchIds.Push(base->GetId());

	ehs::Vector<ehs::UInt_64> jePatches;
	for (ehs::UInt_64 i = 0; i < matchIds.Size(); ++i)
	{
		EmitCmpRaxImm64(text, matchIds[i]);
		jePatches.Push(text->Size());
		EmitJeRel32(text, 0);
	}

	EmitMovEaxImm32(text, 0);
	ehs::UInt_64 jmpFalseAt = text->Size();
	EmitJmpRel32(text, 0);

	ehs::UInt_64 trueAt = text->Size();
	EmitMovEaxImm32(text, 1);
	ehs::UInt_64 doneAt = text->Size();

	for (ehs::UInt_64 i = 0; i < jePatches.Size(); ++i)
		PatchCondBrRel(text, jePatches[i], trueAt);

	PatchJmpRel(text, jmpFalseAt, doneAt);
	return true;
}

bool ClassPtrAssignable(Compiler *compiler, const ehs::Str_8 &dstType, const ehs::Str_8 &srcType)
{
	Symbol *dst = FindClassByName(compiler, dstType);
	Symbol *src = FindClassByName(compiler, srcType);
	if (!dst || !src)
		return dstType == srcType;
	return ClassIsOrDerivesFrom(compiler, src, dst);
}

void CompileGlobalSymbol(Compiler *compiler, const Language *lang, const Architecture *arch,
	const ehs::Array<Symbol> *symbols, const ehs::UInt_64 &index, const ehs::Vector<ehs::Array<Token>> &lines);

/* Storage in .data for the Static declaration in line, and the byte that records that it was constructed. */
static bool AddStaticStorage(Compiler *compiler, const Language *lang, const ehs::Array<Token> &line,
	const ehs::Str_8 &staticName, const ehs::Str_8 &guardName)
{
	if (compiler->GetSymbol(SymbolType::VARIABLE, staticName))
		return true;
	ehs::Vector<ehs::Array<Token>> decl;
	decl.Push(line);
	Symbol var(SymbolType::VARIABLE, staticName, 0);
	var.SetStatic(true);
	var.SetValueType(line[0].GetValue());
	compiler->AddSymbol((Symbol &&)var);
	g_storingStatic = true;
	CompileGlobalSymbol(compiler, lang, compiler->GetArchitecture(), compiler->GetSymbols(),
		compiler->GetSymbols()->Size() - 1, decl);
	g_storingStatic = false;
	if (!compiler->GetSymbol(SymbolType::VARIABLE, staticName)->GetSize())
		return false;

	Section *data = compiler->GetSection(".data");
	Symbol guard(SymbolType::VARIABLE, guardName, 0);
	guard.SetValueType(ehs::Str_8("UInt_8"));
	guard.SetSize(1);
	guard.SetAddress(data->Size());
	data->Push(0);
	compiler->AddSymbol((Symbol &&)guard);
	return true;
}

/* Runs body the first time that control reaches it. */
template <typename Body>
static bool EmitOnce(Compiler *compiler, Section *text, const ehs::Str_8 &guardName, Body body)
{
	if (!EmitLoadGlobalToRax(compiler, text, compiler->GetSymbol(SymbolType::VARIABLE, guardName)))
		return false;
	EmitRaxTruthyTest(text, ExprVal());
	const ehs::UInt_64 skipAt = text->Size();
	EmitJnzRel32(text, 0);
	if (!body())
		return false;
	EmitMovEaxImm32(text, 1);
	if (!EmitStoreRaxToGlobal(compiler, text, compiler->GetSymbol(SymbolType::VARIABLE, guardName)))
		return false;
	PatchCondBrRel(text, skipAt, text->Size());
	return true;
}

/* Static Type name[N] in a function. */
static bool DeclareStaticArray(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line, const ehs::Str_8 &name, const ehs::Str_8 &staticName, const ehs::Str_8 &guardName,
	bool isConst)
{
	if (FindLocal(locals, name))
	{
		LangErr("Static array '" + name + "' has the name of another local.");
		return false;
	}
	if (!ArrayCountIsKnown(compiler, &locals, line) || !AddStaticStorage(compiler, lang, line, staticName, guardName))
		return false;
	Symbol *stat = compiler->GetSymbol(SymbolType::VARIABLE, staticName);
	if (GlobalIsClassArray(compiler, stat) && !EmitOnce(compiler, text, guardName, [&]()
		{ return EmitConstructGlobalArray(compiler, text, lang, locals,
			compiler->GetSymbol(SymbolType::VARIABLE, staticName)); }))
		return false;
	compiler->GetSymbol(SymbolType::VARIABLE, staticName)->SetConst(isConst);
	g_staticArrays.Push({name, staticName});
	return true;
}

/* Static Type name, Static Type name(args) and Static Type name = value in a function, for a class. */
static bool DeclareStaticObject(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line, const ehs::Str_8 &name, const ehs::Str_8 &staticName, const ehs::Str_8 &guardName,
	bool isConst)
{
	const ehs::Str_8 className = FindClassByName(compiler, line[0].GetValue())->GetName();
	if (!CheckConcreteClass(compiler, className) || !AddStaticStorage(compiler, lang, line, staticName, guardName))
		return false;
	const ehs::UInt_32 spill = AllocFrameSlots(1);
	if (!spill || !EmitLoadGlobalAddrToRax(compiler, text, compiler->GetSymbol(SymbolType::VARIABLE, staticName)))
		return false;
	EmitStoreLocalFromRax(text, spill, 8);
	const ehs::UInt_64 at = locals.Size();
	LocalVar bound;
	bound.name = name;
	bound.typeName = className;
	bound.offset = spill;
	bound.size = 8;
	bound.isPtr = true;
	bound.isGlobalObj = true;
	locals.Push((LocalVar &&)bound);

	const bool built = EmitOnce(compiler, text, guardName, [&]()
	{
		if (line.Size() > 3 && line[2].GetValue() == "=")
		{
			EmitLoadLocalRax64(text, spill);
			EmitStoreClassVptr(compiler, text, className);
			return EmitFillObject(compiler, text, lang, locals, name, className,
				ehs::Array<Token>(&line[3], line.Size() - 3));
		}
		ehs::Vector<ehs::Vector<Token>> args;
		if (line.Size() > 2)
		{
			ehs::UInt_64 close = 0;
			if (line[2].GetValue() != "(" || !MatchCallParens(line, 2, close) || close + 1 != line.Size())
			{
				LangErr("Invalid constructor arguments for " + name + ".");
				return false;
			}
			CollectCallArgs(line, 2, close, args);
		}
		return EmitConstructGlobalObject(compiler, text, lang, locals, name, className, args);
	});
	locals[at].isConst = isConst;
	return built;
}

bool CompileStatement(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &line, const ehs::Str_8 &thisType);

struct MultiDest
{
	ehs::Str_8 name;
	ehs::Str_8 typeName;
	bool pointer = false;
	bool declare = false;
};

bool SplitTopCommas(const ehs::Array<Token> &line, ehs::UInt_64 start, ehs::Vector<ehs::Array<Token>> &parts)
{
	ehs::UInt_64 begin = start;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = start; i <= line.Size(); ++i)
	{
		bool atEnd = i == line.Size();
		if (!atEnd)
		{
			if (line[i].GetValue() == "(" || line[i].GetValue() == "[")
				++depth;
			else if (line[i].GetValue() == ")" || line[i].GetValue() == "]")
				--depth;
		}
		if (atEnd || (depth == 0 && line[i].GetType() == TokenT::SEPARATOR && line[i].GetValue() == ","))
		{
			if (i == begin)
				return false;
			parts.Push(ehs::Array<Token>(&line[begin], i - begin));
			begin = i + 1;
		}
	}
	return parts.Size() != 0;
}

ehs::UInt_8 DestSize(const Language *lang, const MultiDest &d)
{
	if (d.pointer)
		return 8;
	ehs::UInt_8 size = PrimitiveSize(lang, d.typeName);
	return size ? size : 8;
}

bool ParseMultiDests(const ehs::Array<Token> &line, ehs::UInt_64 eqAt, ehs::Vector<MultiDest> &dests)
{
	ehs::UInt_64 i = 0;
	ehs::Str_8 lastType;
	bool lastPtr = false;
	bool sawComma = false;
	while (i < eqAt)
	{
		MultiDest d;
		if (line[i].GetType() == TokenT::TYPE)
		{
			d.declare = true;
			d.typeName = line[i].GetValue();
			++i;
			if (i < eqAt && line[i].GetValue() == "*")
			{
				d.pointer = true;
				++i;
				if (i < eqAt && line[i].GetType() == TokenT::KEYWORD && line[i].GetValue() == "Const")
					++i;
			}
			lastType = d.typeName;
			lastPtr = d.pointer;
		}
		else if (lastType.Size())
		{
			d.declare = true;
			d.typeName = lastType;
			d.pointer = lastPtr;
		}
		if (i >= eqAt || line[i].GetType() != TokenT::IDENTIFIER)
			return false;
		d.name = line[i].GetValue();
		++i;
		dests.Push((MultiDest &&)d);
		if (i < eqAt && line[i].GetType() == TokenT::SEPARATOR && line[i].GetValue() == ",")
		{
			sawComma = true;
			++i;
			continue;
		}
		break;
	}
	return sawComma && dests.Size() >= 2 && i == eqAt;
}

bool FindTopEq(const ehs::Array<Token> &line, ehs::UInt_64 &eqAt)
{
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (line[i].GetValue() == "(" || line[i].GetValue() == "[")
			++depth;
		else if (line[i].GetValue() == ")" || line[i].GetValue() == "]")
			--depth;
		else if (depth == 0 && line[i].GetValue() == "=")
		{
			eqAt = i;
			return true;
		}
	}
	return false;
}

bool ParseCallRhs(Compiler *compiler, const ehs::Array<Token> &line, ehs::UInt_64 start, ehs::Str_8 &callName,
	ehs::UInt_64 &open, ehs::UInt_64 &close)
{
	if (start >= line.Size())
		return false;
	if (!ParseCallName(compiler, line, start, callName, open))
		return false;
	return MatchCallParens(line, open, close) && close + 1 == line.Size();
}

/* object.Method(...) from start to the end of the line. */
static bool IsMethodCallRhs(const ehs::Array<Token> &line, ehs::UInt_64 start)
{
	ehs::UInt_64 open = 0;
	return start + 4 < line.Size() && line[line.Size() - 1].GetValue() == ")" && OpenOfLastBracket(line, open) &&
		open >= start + 3 && line[open - 1].GetType() == TokenT::IDENTIFIER &&
		(line[open - 2].GetValue() == "." || line[open - 2].GetValue() == "->");
}

static bool EmitMultiMethodCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line, ehs::UInt_64 start, ehs::Str_8 &fnName)
{
	const ehs::Array<Token> call(&line[start], line.Size() - start);
	bool recognized = false;
	if (TryCompileMethodCall(compiler, text, lang, locals, call, &recognized, &fnName))
		return true;
	if (!recognized)
		LangErr("No method matches '" + PathText(call) + "'.");
	return false;
}

Symbol *ResolveCallSymbol(Compiler *compiler, const ehs::Str_8 &callName)
{
	return FindFunctionByCallName(compiler, callName);
}

void EmitLoadRetSlotToRax(Section *text, ehs::UInt_64 index, ehs::UInt_32 callBufOff)
{
	ehs::UInt_8 maxRet = MaxRetRegs();
	if (index < maxRet)
	{
		ehs::UInt_8 src = RetRegId((ehs::UInt_8)index);
		if (src != 0)
			EmitMovGp(text, 0, src);
		return;
	}
	EmitLeaRaxLocal(text, callBufOff);
	EmitLoadViaRaxDisp(text, (ehs::UInt_32)((index - maxRet) * 8));
}

bool SpillCallRets(Section *text, ehs::UInt_64 retCount, ehs::UInt_32 callBufOff, ehs::UInt_32 spillOff)
{
	/* spillOff is the rbp offset of slot 0; slots grow toward higher offsets like other locals. */
	for (ehs::UInt_64 i = 0; i < retCount; ++i)
	{
		EmitLoadRetSlotToRax(text, i, callBufOff);
		ehs::UInt_32 off = spillOff - (ehs::UInt_32)(i * 8);
		EmitStoreLocalFromRax(text, off, 8);
	}
	return true;
}

void EmitPlaceRetsFromSpill(Section *text, ehs::UInt_64 retCount, ehs::UInt_32 spillOff)
{
	ehs::UInt_8 maxRet = MaxRetRegs();
	if (retCount > maxRet && g_fnHiddenRetOff)
	{
		for (ehs::UInt_64 i = maxRet; i < retCount; ++i)
		{
			EmitLoadLocalRax64(text, spillOff - (ehs::UInt_32)(i * 8));
			EmitStoreRaxViaPtr(text, (ehs::UInt_32)((i - maxRet) * 8));
		}
	}
	ehs::UInt_64 regN = retCount < maxRet ? retCount : maxRet;
	for (ehs::UInt_64 i = 1; i < regN; ++i)
	{
		EmitLoadLocalRax64(text, spillOff - (ehs::UInt_32)(i * 8));
		EmitMovGp(text, RetRegId((ehs::UInt_8)i), EmitIsAArch64() ? 0 : 0);
	}
	if (regN)
		EmitLoadLocalRax64(text, spillOff);
}

bool CompileMultiAssign(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &line)
{
	ehs::UInt_64 eqAt = 0;
	if (!FindTopEq(line, eqAt) || eqAt < 3)
		return false;
	ehs::Vector<MultiDest> dests;
	if (!ParseMultiDests(line, eqAt, dests))
		return false;

	ehs::Str_8 callName;
	ehs::UInt_64 open = 0, close = 0;
	ehs::Vector<ehs::Vector<Token>> args;
	const bool method = !ParseCallRhs(compiler, line, eqAt + 1, callName, open, close);
	if (!method)
	{
		CollectCallArgs(line, open, close, args);
		Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);
		if (!fn)
			return false;
		if (FnRetCount(fn) != dests.Size())
		{
			LangErr("Multi-value assignment count does not match " + callName);
			return false;
		}
	}
	else if (!IsMethodCallRhs(line, eqAt + 1))
	{
		LangErr("Multi-value assignment needs a function call on the right.");
		return false;
	}

	for (ehs::UInt_64 i = 0; i < dests.Size(); ++i)
	{
		if (!dests[i].declare)
		{
			if (!FindLocal(locals, dests[i].name) && !FindGlobalVariable(compiler, dests[i].name))
				return false;
			continue;
		}
		ehs::UInt_8 size = DestSize(lang, dests[i]);
		stackSize += size;
		while (size > 1 && stackSize % size)
			++stackSize;
		LocalVar lv;
		lv.name = dests[i].name;
		lv.typeName = dests[i].typeName;
		lv.offset = stackSize;
		lv.size = size;
		lv.isPtr = dests[i].pointer;
		locals.Push((LocalVar &&)lv);
	}

	ehs::Str_8 fnName;
	if (method)
	{
		if (!EmitMultiMethodCall(compiler, text, lang, locals, line, eqAt + 1, fnName))
			return false;
		if (FnRetCount(FindCallableByName(compiler, fnName)) != dests.Size())
		{
			LangErr("Multi-value assignment count does not match " + CallableShortName(fnName));
			return false;
		}
	}
	else
	{
		Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);
		if (!fn)
			return false;
		fnName = fn->GetName();
		if (!EmitResolvedCall(compiler, text, lang, locals, callName, fn, args))
			return false;
	}
	const ehs::UInt_64 retCount = dests.Size();
	const ehs::UInt_32 callBufOff = g_lastCallRetBuf;

	ehs::UInt_32 spillOff = AllocFrameSlots(retCount);
	if (!spillOff)
		return false;
	SpillCallRets(text, retCount, callBufOff, spillOff);

	FnRetInfo *info = FindFnRet(fnName);
	if (!info)
		info = FindFnRetMatch(method ? fnName : callName);

	/* Each result is one register or slot. An object would arrive as the address of a local that is gone. */
	for (ehs::UInt_64 i = 0; info && i < info->rets.Size(); ++i)
	{
		if (info->rets[i].pointer || info->rets[i].reference || !FindClassByName(compiler, info->rets[i].typeName))
			continue;
		LangErr("Multi-value assignment cannot receive the object '" + info->rets[i].typeName + "' from " +
			CallableShortName(fnName) + ". Return a pointer to it.");
		return false;
	}

	for (ehs::UInt_64 i = 0; i < dests.Size(); ++i)
	{
		EmitLoadLocalRax64(text, spillOff - (ehs::UInt_32)(i * 8));
		ehs::Str_8 fromType = (info && i < info->rets.Size()) ? info->rets[i].typeName : dests[i].typeName;
		LocalVar *local = FindLocal(locals, dests[i].name);
		if (local)
		{
			if (!local->isPtr && local->typeName.Size())
				ConvertRaxFromValueType(text, lang, fromType, local->typeName);
			EmitStoreLocalFromRax(text, local->offset, (ehs::UInt_8)local->size);
		}
		else
		{
			Symbol *g = FindGlobalVariable(compiler, dests[i].name);
			if (!g || !EmitStoreRaxToGlobal(compiler, text, g))
				return false;
		}
	}
	return true;
}

static bool SplitsAtComma(const ehs::Array<Token> &line, ehs::UInt_64 start)
{
	ehs::Vector<ehs::Array<Token>> parts;
	return SplitTopCommas(line, start, parts) && parts.Size() > 1;
}

/* Returns every result of the call that was just emitted. */
static bool EmitReturnCallRets(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals)
{
	const ehs::UInt_32 callBufOff = g_lastCallRetBuf;
	const ehs::UInt_32 spillOff = AllocFrameSlots(g_fnRetCount);
	if (!spillOff)
		return false;
	SpillCallRets(text, g_fnRetCount, callBufOff, spillOff);
	if (g_compileLines && !EmitReturnDestructors(compiler, text, lang, locals, *g_compileLines, false))
		return false;
	EmitPlaceRetsFromSpill(text, g_fnRetCount, spillOff);
	EmitEpilogue(text);
	return true;
}

bool CompileMultiReturn(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &line)
{
	if (!g_fnCustomMulti)
	{
		LangErr("Multiple return values used in a single-return function.");
		return false;
	}

	ehs::Str_8 callName;
	ehs::UInt_64 open = 0, close = 0;
	ehs::Vector<ehs::Array<Token>> parts;
	if (!ParseCallRhs(compiler, line, 1, callName, open, close) && IsMethodCallRhs(line, 1) &&
		!SplitsAtComma(line, 1))
	{
		ehs::Str_8 fnName;
		if (!EmitMultiMethodCall(compiler, text, lang, locals, line, 1, fnName))
			return false;
		if (FnRetCount(FindCallableByName(compiler, fnName)) != g_fnRetCount)
		{
			LangErr("Return value count does not match the function signature.");
			return false;
		}
		return EmitReturnCallRets(compiler, text, lang, locals);
	}
	if (line.Size() > 1 && ParseCallRhs(compiler, line, 1, callName, open, close))
	{
		ehs::Vector<ehs::Vector<Token>> args;
		CollectCallArgs(line, open, close, args);
		Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);
		if (!fn || FnRetCount(fn) != g_fnRetCount)
			return false;
		return EmitResolvedCall(compiler, text, lang, locals, callName, fn, args) &&
			EmitReturnCallRets(compiler, text, lang, locals);
	}

	if (line.Size() < 2 || !SplitTopCommas(line, 1, parts) || parts.Size() != g_fnRetCount)
	{
		LangErr("Return value count does not match the function signature.");
		return false;
	}

	ehs::UInt_32 spillOff = AllocFrameSlots(g_fnRetCount);
	if (!spillOff)
		return false;
	for (ehs::UInt_64 i = 0; i < parts.Size(); ++i)
	{
		if (!CompileExpressionToRax(compiler, text, lang, locals, parts[i]))
			return false;
		if (i < g_curRets.Size())
		{
			ConvertRaxFromExpr(compiler, text, lang, locals, parts[i], g_curRets[i].typeName);
			if (!g_curRets[i].pointer)
				EmitNarrowRax(text, lang, InferExprVal(compiler, lang, locals, parts[i]), g_curRets[i].typeName);
		}
		EmitStoreLocalFromRax(text, spillOff - (ehs::UInt_32)(i * 8), 8);
	}
	if (g_compileLines && !EmitReturnDestructors(compiler, text, lang, locals, *g_compileLines, false))
		return false;
	EmitPlaceRetsFromSpill(text, g_fnRetCount, spillOff);
	EmitEpilogue(text);
	return true;
}

bool EmitDefersDownTo(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Str_8 &thisType, ehs::UInt_64 keepCount, bool pop)
{
	if (g_emittingDefer)
		return true;

	g_emittingDefer = true;
	for (ehs::UInt_64 i = g_defers.Size(); i > keepCount; --i)
	{
		if (!CompileStatement(compiler, text, lang, locals, stackSize, g_defers[i - 1].line, thisType))
		{
			g_emittingDefer = false;
			LangErr("Failed to compile deferred statement.");
			return false;
		}
	}
	g_emittingDefer = false;

	if (pop)
	{
		while (g_defers.Size() > keepCount)
			g_defers.Pop();
	}
	return true;
}

bool LeaveDeferScope(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Str_8 &thisType)
{
	ehs::UInt_64 start = CurrentDeferScopeStart();
	if (!EmitDefersDownTo(compiler, text, lang, locals, stackSize, thisType, start, true))
		return false;
	if (g_deferScopeStarts.Size())
		g_deferScopeStarts.Pop();
	if (g_staticArrayScopes.Size())
	{
		while (g_staticArrays.Size() > g_staticArrayScopes[g_staticArrayScopes.Size() - 1])
			g_staticArrays.Pop();
		g_staticArrayScopes.Pop();
	}
	return true;
}

void BindLocalFnPtr(Compiler *compiler, LocalVar *fp, Symbol *fn)
{
	if (!compiler || !fp || !fn)
		return;
	ehs::Str_8 symName = ehs::Str_8("$fp") + ehs::Str_8::FromNum(++g_fnPtrSeq);
	Symbol sig(SymbolType::FUNCTION, ehs::Str_8(symName), 0);
	sig.SetValueType(ehs::Str_8(fn->GetValueType()));
	ehs::Vector<FnRetSlot> rets;
	FnRetInfo *info = FindFnRet(fn->GetName());
	if (!info)
		info = FindFnRetMatch(fn->GetName());
	if (info && info->rets.Size())
		rets = info->rets;
	else
	{
		FnRetSlot slot;
		slot.typeName = fn->GetValueType();
		rets.Push((FnRetSlot &&)slot);
	}
	RememberFnRets(symName, rets, info && info->platformAbi);
	const ehs::Array<SymbolParam> &params = fn->GetParams();
	ehs::UInt_64 start = FunctionTakesThis(compiler, fn) && params.Size() ? 1 : 0;
	for (ehs::UInt_64 i = start; i < params.Size(); ++i)
		sig.AddParam(SymbolParam(params[i]));
	compiler->AddSymbol((Symbol &&)sig);
	fp->isPtr = true;
	fp->isFnPtr = true;
	fp->fnPtrSym = symName;
}

bool TryCompileFnPtrCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &callName, const ehs::Vector<ehs::Vector<Token>> &args)
{
	LocalVar *fp = FindLocal(locals, callName);
	if (!fp || !fp->isFnPtr || !fp->fnPtrSym.Size())
		return false;
	Symbol *sig = FindCallableByName(compiler, fp->fnPtrSym);
	if (!sig)
	{
		LangErr("Unknown function pointer '" + callName + "'.");
		return false;
	}
	ehs::UInt_32 off = fp->offset;
	ehs::UInt_32 prev = g_indirectCallOff;
	g_indirectCallOff = off;
	bool ok = EmitFunctionCall(compiler, text, lang, locals, sig, args, -1, false);
	g_indirectCallOff = prev;
	return ok;
}

bool TryDeclareFnPtr(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &line)
{
	if (line.Size() < 7 || line[0].GetType() != TokenT::TYPE || line[1].GetValue() != "(" ||
		line[2].GetValue() != "*" || line[3].GetType() != TokenT::IDENTIFIER ||
		line[4].GetValue() != ")" || line[5].GetValue() != "(")
		return false;
	ehs::UInt_64 close = 0;
	if (!MatchCallParens(line, 5, close))
	{
		LangErr("Invalid function-pointer declaration.");
		return false;
	}
	ehs::Str_8 retType = line[0].GetValue();
	ehs::Str_8 name = line[3].GetValue();
	ehs::Str_8 symName = ehs::Str_8("$fp") + ehs::Str_8::FromNum(++g_fnPtrSeq);
	Symbol sig(SymbolType::FUNCTION, ehs::Str_8(symName), 0);
	sig.SetValueType(ehs::Str_8(retType));
	ehs::Vector<FnRetSlot> rets;
	FnRetSlot slot;
	slot.typeName = retType;
	rets.Push((FnRetSlot &&)slot);
	RememberFnRets(symName, rets, false);

	ehs::UInt_64 i = 6;
	while (i < close)
	{
		if (line[i].GetType() == TokenT::SEPARATOR && line[i].GetValue() == ",")
		{
			++i;
			continue;
		}
		if (line[i].GetType() != TokenT::TYPE && line[i].GetType() != TokenT::IDENTIFIER)
		{
			LangErr("Invalid function-pointer parameter.");
			return false;
		}
		SymbolParam param;
		param.typeName = line[i].GetValue();
		++i;
		if (i < close && line[i].GetValue() == "*")
		{
			param.pointer = true;
			++i;
		}
		if (i < close && line[i].GetType() == TokenT::IDENTIFIER)
			++i;
		sig.AddParam((SymbolParam &&)param);
	}

	compiler->AddSymbol((Symbol &&)sig);

	stackSize += 8;
	while (stackSize % 8)
		++stackSize;
	LocalVar fp;
	fp.name = name;
	fp.typeName = retType;
	fp.offset = stackSize;
	fp.size = 8;
	fp.isPtr = true;
	fp.isFnPtr = true;
	fp.fnPtrSym = symName;
	locals.Push((LocalVar &&)fp);

	if (close + 1 == line.Size())
	{
		EmitStoreLocalImm(text, stackSize, 8, 0);
		return true;
	}
	if (close + 4 < line.Size() && line[close + 1].GetValue() == "=" &&
		line[close + 2].GetType() == TokenT::KEYWORD && line[close + 2].GetValue() == "FnAddr" &&
		line[close + 3].GetValue() == "(" && line[close + 4].GetType() == TokenT::IDENTIFIER)
	{
		Symbol *fn = FindFunctionByCallName(compiler, line[close + 4].GetValue());
		if (!fn)
		{
			LangErr("Unknown function in FnAddr.");
			return false;
		}
		ehs::UInt_64 immAt = text->Size();
		if (EmitIsAArch64())
			A64_EmitMovXImm64(text, 0, 0);
		else
		{
			immAt += 2;
			EmitU8(text, 0x48);
			EmitU8(text, 0xB8);
			EmitU64(text, 0);
		}
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
		EmitStoreLocalFromRax(text, stackSize, 8);
		FnRetInfo *info = FindFnRet(fn->GetName());
		if (!info)
			info = FindFnRetMatch(fn->GetName());
		if (info)
			RememberFnRets(symName, rets, info->platformAbi);
		return true;
	}
	LangErr("Function-pointer initializer must be FnAddr(Func).");
	return false;
}

bool CompileStatement(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &source, const ehs::Str_8 &thisType)
{
	const ehs::Array<Token> lineIn = QualifyFields(compiler, locals, source, thisType);
	if (!lineIn.Size())
		return true;
	if (!RejectWrongCaseReservedTokens(lang, lineIn))
		return false;

	if (lineIn[0].GetType() == TokenT::KEYWORD &&
		(lineIn[0].GetValue() == "Switch" || lineIn[0].GetValue() == "Case" || lineIn[0].GetValue() == "Default"))
	{
		LangErr(lineIn[0].GetValue() + " is only valid in a Switch body.");
		return false;
	}

	if (lineIn[0].GetType() == TokenT::KEYWORD && lineIn[0].GetValue() == "Defer")
	{
		if (g_emittingDefer)
		{
			LangErr("Defer cannot nest inside another Defer.");
			return false;
		}
		if (!g_deferScopeStarts.Size())
		{
			LangErr("Defer is only valid inside a function.");
			return false;
		}
		if (lineIn.Size() < 2)
		{
			LangErr("Defer needs a statement.");
			return false;
		}
		if (lineIn[1].GetType() == TokenT::KEYWORD)
		{
			const ehs::Str_8 &stmtKw = lineIn[1].GetValue();
			if (stmtKw == "Return" || stmtKw == "Break" || stmtKw == "Continue" || stmtKw == "Defer" ||
				stmtKw == "If" || stmtKw == "ElIf" || stmtKw == "Else" || stmtKw == "While" || stmtKw == "For" ||
				stmtKw == "Switch" || stmtKw == "Case" || stmtKw == "Default")
			{
				LangErr("Defer cannot take that statement.");
				return false;
			}
		}
		DeferStmt item;
		item.line = ehs::Array<Token>(&lineIn[1], lineIn.Size() - 1);
		g_defers.Push((DeferStmt &&)item);
		return true;
	}

	DeclMods mods;
	ehs::Array<Token> strippedLine;
	if (!ParseDeclMods(lineIn, mods, strippedLine))
		return false;
	bool ptrConst = false;
	if (!TakePointerBindingConst(strippedLine, ptrConst))
		return false;
	const ehs::Array<Token> &line = strippedLine;

	if (!line.Size())
		return true;

	g_stmtThisType = thisType;

	if (line.Size() >= 7 && line[0].GetType() == TokenT::TYPE && line[1].GetValue() == "(" &&
		line[2].GetValue() == "*" && line[3].GetType() == TokenT::IDENTIFIER)
	{
		if (!TryDeclareFnPtr(compiler, text, lang, locals, stackSize, line))
			return false;
		return true;
	}

	if (line.Size() >= 2 && line[0].GetType() == TokenT::TYPE &&
		(line[1].GetType() == TokenT::IDENTIFIER || line[1].GetValue() == "*"))
	{
		if (!RequireKnownType(compiler, lang, line[0].GetValue()))
			return false;
	}

	if (ptrConst && DeclIsPointer(line))
	{
		bool hasInit = false;
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (line[t].GetValue() == "=")
			{
				hasInit = t + 1 < line.Size();
				break;
			}
		}
		if (!hasInit)
		{
			LangErr("Const '" + line[2].GetValue() + "' needs an initializer.");
			return false;
		}
	}

	const bool staticPtr = mods.isStatic && DeclIsPointer(line);
	if (staticPtr && !RequireKnownType(compiler, lang, line[0].GetValue()))
		return false;
	if (staticPtr || (mods.isStatic && line.Size() >= 2 && line[0].GetType() == TokenT::TYPE &&
		line[1].GetType() == TokenT::IDENTIFIER))
	{
		ehs::Str_8 localName = staticPtr ? line[2].GetValue() : line[1].GetValue();
		/* The line keeps apart two blocks that use the same name. */
		ehs::Str_8 staticName = ehs::Str_8("$static.") + g_activeFnName + "." + ehs::Str_8::FromNum(g_errLine) + "." +
			localName;
		ehs::Str_8 guardName = staticName + ".once";
		if (!staticPtr && line.Size() >= 3 && line[2].GetValue() == "[")
			return DeclareStaticArray(compiler, text, lang, locals, line, localName, staticName, guardName, mods.isConst);
		if (!staticPtr && FindClassByName(compiler, line[0].GetValue()))
			return DeclareStaticObject(compiler, text, lang, locals, line, localName, staticName, guardName, mods.isConst);
		Symbol *stat = FindGlobalVariable(compiler, staticName);
		if (!stat)
		{
			Section *data = compiler->GetSection(".data");
			ehs::UInt_8 width = staticPtr ? 8 : PrimitiveSize(lang, line[0].GetValue());
			if (!width)
				width = 8;
			while (data->Size() % width)
			{
				ehs::Byte z = 0;
				data->Push(&z, 1);
			}
			Symbol var(SymbolType::VARIABLE, staticName, 0);
			var.SetValueType(line[0].GetValue());
			var.SetSize(width);
			var.SetAddress(data->Size());
			var.SetStatic(true);
			if (mods.isConst && staticPtr)
				var.SetPointeeConst(true);
			else if (mods.isConst)
				var.SetConst(true);
			if (ptrConst)
				var.SetConst(true);
			for (ehs::UInt_8 b = 0; b < width; ++b)
			{
				ehs::Byte z = 0;
				data->Push(&z, 1);
			}
			compiler->AddSymbol((Symbol &&)var);

			Symbol guard(SymbolType::VARIABLE, guardName, 0);
			guard.SetValueType(ehs::Str_8("UInt_8"));
			guard.SetSize(1);
			guard.SetAddress(data->Size());
			ehs::Byte z = 0;
			data->Push(&z, 1);
			compiler->AddSymbol((Symbol &&)guard);
			stat = FindGlobalVariable(compiler, staticName);
		}

		ehs::UInt_64 eqAt = staticPtr ? 3 : 2;
		bool hasInit = line.Size() >= eqAt + 2 && line[eqAt].GetValue() == "=";
		if (((mods.isConst && !staticPtr) || ptrConst) && !hasInit)
		{
			LangErr("Const '" + localName + "' needs an initializer.");
			return false;
		}
		if (hasInit)
		{
			Symbol *guard = FindGlobalVariable(compiler, guardName);
			if (!EmitLoadGlobalToRax(compiler, text, guard))
				return false;
			EmitRaxTruthyTest(text, ExprVal());
			ehs::UInt_64 skipInit = text->Size();
			EmitJnzRel32(text, 0);
			ehs::Array<Token> init(&line[eqAt + 1], line.Size() - eqAt - 1);
			if (!CompileExpressionToRax(compiler, text, lang, locals, init))
				return false;
			ConvertRaxFromExpr(compiler, text, lang, locals, init, line[0].GetValue());
			stat = FindGlobalVariable(compiler, staticName);
			bool restoreConst = stat && stat->IsConst();
			if (restoreConst)
				stat->SetConst(false);
			if (!EmitStoreRaxToGlobal(compiler, text, stat))
			{
				if (restoreConst && stat)
					stat->SetConst(true);
				return false;
			}
			if (restoreConst)
				stat->SetConst(true);
			EmitMovEaxImm32(text, 1);
			guard = FindGlobalVariable(compiler, guardName);
			if (!EmitStoreRaxToGlobal(compiler, text, guard))
				return false;
			ehs::UInt_64 afterInit = text->Size();
			PatchCondBrRel(text, skipInit, afterInit);
		}

		LocalVar lv;
		lv.name = localName;
		lv.typeName = line[0].GetValue();
		lv.offset = 0;
		lv.size = staticPtr ? 8 : PrimitiveSize(lang, line[0].GetValue());
		if (!lv.size)
			lv.size = 8;
		lv.isPtr = staticPtr;
		lv.isConst = (mods.isConst && !staticPtr) || ptrConst;
		lv.pointeeConst = mods.isConst && staticPtr;
		lv.isStatic = true;
		lv.staticName = staticName;
		locals.Push((LocalVar &&)lv);
		return true;
	}

	ehs::UInt_64 localMark = locals.Size();
	struct ConstLocalMark
	{
		ehs::Vector<LocalVar> *locals;
		ehs::UInt_64 mark;
		bool on;
		bool ptrOn;
		~ConstLocalMark()
		{
			if ((!on && !ptrOn) || !locals)
				return;
			for (ehs::UInt_64 i = mark; i < locals->Size(); ++i)
			{
				if ((*locals)[i].name.Size() && (*locals)[i].name[0] == '$')
					continue;
				if (on)
				{
					if ((*locals)[i].isPtr && !(*locals)[i].isClassVal)
						(*locals)[i].pointeeConst = true;
					else
						(*locals)[i].isConst = true;
				}
				if (ptrOn)
					(*locals)[i].isConst = true;
			}
		}
	} constMark{&locals, localMark, mods.isConst, ptrConst};

	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue() == "Return")
	{
		bool multi = false;
		ehs::SInt_64 depth = 0;
		for (ehs::UInt_64 t = 1; t < line.Size(); ++t)
		{
			if (line[t].GetValue() == "(" || line[t].GetValue() == "[" || BraceAt(line, t, "{"))
				++depth;
			else if (line[t].GetValue() == ")" || line[t].GetValue() == "]" || BraceAt(line, t, "}"))
				--depth;
			else if (depth == 0 && line[t].GetType() == TokenT::SEPARATOR && line[t].GetValue() == ",")
				multi = true;
		}
		if (multi || g_fnCustomMulti)
		{
			if (!CompileMultiReturn(compiler, text, lang, locals, line))
				return false;
			return true;
		}
	}

	{
		ehs::UInt_64 eqAt = 0;
		if (FindTopEq(line, eqAt))
		{
			ehs::Vector<MultiDest> probe;
			if (ParseMultiDests(line, eqAt, probe))
			{
				if (!CompileMultiAssign(compiler, text, lang, locals, stackSize, line))
					return false;
				return true;
			}
		}
	}

	// Break / Continue — patch targets filled by enclosing loop in CompileLinesInRange.
	if (line.Size() == 1 && line[0].GetType() == TokenT::KEYWORD)
	{
		const ehs::Str_8 &kw = line[0].GetValue();
		if (kw == "Break")
		{
			const bool breakSwitch = g_activeSwitch &&
				(!g_activeLoop || g_activeSwitch->seq > g_activeLoop->seq);
			if (breakSwitch)
			{
				if (!EmitDefersDownTo(compiler, text, lang, locals, stackSize, thisType, g_activeSwitch->deferKeep, false))
					return false;
				if (!EmitDestroyClassLocals(compiler, text, locals, g_activeSwitch->scopeMark))
					return false;
				ehs::UInt_64 at = text->Size();
				EmitJmpRel32(text, 0);
				g_activeSwitch->breaks.Push(at);
				return true;
			}
			if (!g_activeLoop)
			{
				LangErr("Break outside of loop or Switch.");
				return false;
			}
			if (!EmitDefersDownTo(compiler, text, lang, locals, stackSize, thisType, g_activeLoop->deferKeep, false))
				return false;
			if (!EmitDestroyClassLocals(compiler, text, locals, g_activeLoop->scopeMark))
				return false;
			ehs::UInt_64 at = text->Size();
			EmitJmpRel32(text, 0);
			g_activeLoop->breaks.Push(at);
			return true;
		}
		if (kw == "Continue")
		{
			if (!g_activeLoop)
			{
				LangErr("Continue outside of loop.");
				return false;
			}
			if (!EmitDefersDownTo(compiler, text, lang, locals, stackSize, thisType, g_activeLoop->deferKeep, false))
				return false;
			if (!EmitDestroyClassLocals(compiler, text, locals, g_activeLoop->scopeMark))
				return false;
			ehs::UInt_64 at = text->Size();
			EmitJmpRel32(text, 0);
			g_activeLoop->continues.Push(at);
			return true;
		}
	}

	/* o.count++ / --o.items[i] / count++ on a field of this. x = n++ and Return n++ are not steps of the whole line. */
	bool fieldIncrement = line.Size() > 3 && line[0].GetType() != TokenT::KEYWORD &&
		line[0].GetType() != TokenT::TYPE;
	{
		ehs::SInt_64 depth = 0;
		for (ehs::UInt_64 i = 0; i < line.Size() && fieldIncrement; ++i)
		{
			const ehs::Str_8 &v = line[i].GetValue();
			if (v == "(" || v == "[")
				++depth;
			else if (v == ")" || v == "]")
				--depth;
			else if (!depth && line[i].GetType() != TokenT::STRING && line[i].GetType() != TokenT::CHARACTER)
				fieldIncrement = v != "=" && !IsCompoundAssignOp(v);
		}
	}
	if (line.Size() == 2)
	{
		const bool post = line[0].GetType() == TokenT::IDENTIFIER;
		const ehs::Str_8 &step = line[post ? 1 : 0].GetValue();
		const ehs::Array<Token> target(&line[post ? 0 : 1], 1);
		if ((step == "++" || step == "--") && NamesArray(compiler, lang, locals, target))
		{
			LangErr("Cannot apply '" + step + "' to the array '" + PathText(target) + "'. Apply it to an element.");
			return false;
		}
		const ehs::Str_8 &name = line[line[0].GetType() == TokenT::IDENTIFIER ? 0 : 1].GetValue();
		fieldIncrement = g_stmtThisType.Size() && FindMember(compiler, g_stmtThisType, name) &&
			!FindLocal(locals, name) && !FindGlobalVariable(compiler, name);
		PathType path;
		fieldIncrement = fieldIncrement || (GeneralPath(compiler, lang, locals,
			ehs::Array<Token>(&line[line[0].GetType() == TokenT::IDENTIFIER ? 0 : 1], 1), path) &&
			path.kind == PathKind::POINTER);
	}
	if (fieldIncrement)
	{
		const ehs::Str_8 &first = line[0].GetValue();
		const ehs::Str_8 &last = line[line.Size() - 1].GetValue();
		const bool pre = first == "++" || first == "--";
		if (pre || last == "++" || last == "--")
		{
			const ehs::Array<Token> target(&line[pre ? 1 : 0], line.Size() - 1);
			PathType path;
			if (PathTypeOf(compiler, lang, locals, target, path) && (path.kind == PathKind::POINTER ||
				(path.kind == PathKind::VALUE && lang->GetPrimitive(path.typeName))))
			{
				ehs::Array<Token> one;
				one.Push(Token(TokenT::NUMBER, ehs::Str_8("1")));
				return EmitValueCompoundAssign(compiler, text, lang, locals, stackSize, target, one,
					ehs::Str_8((pre ? first : last) == "++" ? "+=" : "-="), thisType);
			}
			LangErr("Cannot apply '" + (pre ? first : last) + "' to '" + PathText(target) + "'.");
			return false;
		}
	}

	/* ++ident / --ident / ident++ / ident-- (local or mutable global) */
	if (line.Size() == 2)
	{
		ehs::Str_8 a = line[0].GetValue();
		ehs::Str_8 b = line[1].GetValue();
		ehs::Str_8 name;
		bool pre = false;
		bool inc = false;
		if ((a == "++" || a == "--") && line[1].GetType() == TokenT::IDENTIFIER)
		{
			pre = true;
			inc = (a == "++");
			name = b;
		}
		else if (line[0].GetType() == TokenT::IDENTIFIER && (b == "++" || b == "--"))
		{
			inc = (b == "++");
			name = a;
		}
		if (name.Size())
		{
			(void)pre;
			ehs::Str_8 className;
			LocalVar *recv = FindLocal(locals, name);
			if (name == "this" && g_stmtThisType.Size())
				className = g_stmtThisType;
			else if (LocalIsClassObject(compiler, recv))
				className = recv->typeName;
			else
			{
				Symbol *global = FindGlobalVariable(compiler, name);
				if (GlobalIsClassObject(compiler, global))
					className = global->GetValueType();
			}
			if (className.Size())
			{
				if (!FindLocal(locals, name))
					BindGlobalClassReceiver(compiler, text, locals, name);
				Symbol *method = FindClassOperator(compiler, className, inc ? ehs::Str_8("++") : ehs::Str_8("--"), false);
				if (!method)
				{
					LangErr("Class '" + className + "' has no " + (inc ? ehs::Str_8("++") : ehs::Str_8("--")) +
						" operator.");
					return false;
				}
				if (!CheckSymbolAccess(compiler, method))
					return false;
				ehs::Str_8 methodName = method->GetName();
				ehs::Vector<ehs::Vector<Token>> callArgs;
				ehs::Vector<Token> thisArg;
				thisArg.Push(Token(TokenT::IDENTIFIER, name));
				callArgs.Push((ehs::Vector<Token> &&)thisArg);
				method = FindCallableByName(compiler, methodName);
				return EmitVirtualInstanceCall(compiler, text, lang, locals, name, className, method, callArgs);
			}
			LocalVar *local = FindLocal(locals, name);
			if (local)
			{
			if (local->isConst)
				return RejectConstWrite(local->name);
			if (local->isRef)
			{
				EmitLoadLocalRax64(text, local->offset);
				ehs::UInt_32 addrSpill = AllocFrameSlots(1);
				if (!addrSpill)
					return false;
				EmitStoreLocalFromRax(text, addrSpill, 8);
				ehs::UInt_8 sz = PrimitiveSize(lang, local->typeName);
				if (!sz)
					sz = 8;
				if (EmitIsAArch64())
					A64_EmitLoadDerefX0(text, sz);
				else if (sz == 1)
				{
					EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
				}
				else if (sz == 2)
				{
					EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
				}
				else if (sz == 4)
				{
					EmitU8(text, 0x8B); EmitU8(text, 0x00);
				}
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
				}
				if (inc)
				{
					if (EmitIsAArch64())
						A64_EmitInsn(text, sz == 8 ? 0x91000400u : 0x11000400u);
					else if (sz == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
					else { EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
				}
				else
				{
					if (EmitIsAArch64())
						A64_EmitInsn(text, sz == 8 ? 0xD1000400u : 0x51000400u);
					else if (sz == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
					else { EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
				}
				ehs::UInt_32 valSpill = AllocFrameSlots(1);
				if (!valSpill)
					return false;
				EmitStoreLocalFromRax(text, valSpill, 8);
				if (EmitIsAArch64())
				{
					A64_EmitLoadLocalZx(text, valSpill, 8);
					A64_EmitMovXnXm(text, 1, 0); /* value in x1 */
					A64_EmitLoadLocalZx(text, addrSpill, 8); /* address in x0 */
					A64_EmitStoreViaX0(text, sz);
				}
				else
				{
					EmitLoadLocalRax64(text, valSpill);
					EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* rcx = value */
					EmitLoadLocalRax64(text, addrSpill); /* rax = address */
					EmitStoreRcxAtRax(text, sz);
				}
				return true;
			}
			if (local->isStatic)
			{
				Symbol *stat = FindGlobalVariable(compiler, local->staticName);
				if (!EmitLoadGlobalToRax(compiler, text, stat))
					return false;
			}
			else
				EmitLoadLocalZx(text, local->offset, (ehs::UInt_8)local->size);
			ehs::UInt_8 fw = (!local->isPtr) ? TypeFloatWidth(local->typeName) : 0;
			ehs::UInt_32 ptrStep = 1;
			if (local->isPtr && !local->isRef && !local->isClassVal && !local->isGlobalObj)
				{
					if (FindClassByName(compiler, local->typeName))
						ptrStep = TypeAllocSize(compiler, lang, local->typeName);
					else
					{
						ehs::UInt_32 elem = PointeeSize(compiler, lang, local);
						ptrStep = elem ? elem : 1;
					}
				}
				if (fw)
				{
					if (inc)
						EmitFloatAddOne(text, fw);
					else
					{
						EmitNegateRax(text, fw);
						EmitFloatAddOne(text, fw);
						EmitNegateRax(text, fw);
					}
				}
				else if (local->isPtr && !local->isClassVal && !local->isGlobalObj && ptrStep != 1)
				{
					if (inc)
						EmitAddRaxImm(text, ptrStep);
					else
						EmitSubRaxImm(text, ptrStep);
				}
				else if (inc)
				{
					if (EmitIsAArch64())
						A64_EmitInsn(text, local->size == 8 ? 0x91000400u : 0x11000400u);
					else if (local->size == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
					else { EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
				}
				else
				{
					if (EmitIsAArch64())
						A64_EmitInsn(text, local->size == 8 ? 0xD1000400u : 0x51000400u);
					else if (local->size == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
					else { EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
				}
				if (local->isStatic)
				{
					Symbol *stat = FindGlobalVariable(compiler, local->staticName);
					return EmitStoreRaxToGlobal(compiler, text, stat);
				}
				EmitStoreLocalFromRax(text, local->offset, (ehs::UInt_8)local->size);
				return true;
			}
			Symbol *global = FindGlobalVariable(compiler, name);
			if (global && global->IsConst())
				return RejectConstWrite(global->GetName());
			if (!global || global->GetAddress() == 18446744073709551615ull)
				return false;
			if (!EmitLoadGlobalToRax(compiler, text, global))
				return false;
			ehs::UInt_8 gfw = TypeFloatWidth(global->GetValueType());
			if (gfw)
			{
				if (inc)
					EmitFloatAddOne(text, gfw);
				else
				{
					EmitNegateRax(text, gfw);
					EmitFloatAddOne(text, gfw);
					EmitNegateRax(text, gfw);
				}
			}
			else if (inc)
			{
				if (EmitIsAArch64())
					A64_EmitInsn(text, 0x91000400u);
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC0);
				}
			}
			else
			{
				if (EmitIsAArch64())
					A64_EmitInsn(text, 0xD1000400u);
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC8);
				}
			}
			return EmitStoreRaxToGlobal(compiler, text, global);
		}
	}

	/* ++*ptr / --*ptr : operate on the pointee, not the address.
	   The tokenizer may emit '++*' / '--*' as one compound operator. */
	bool derefInc = false;
	bool derefIncOp = false;
	ehs::Str_8 derefPtrName;
	if (line.Size() == 3 && (line[0].GetValue() == "++" || line[0].GetValue() == "--") &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER)
	{
		derefInc = true;
		derefIncOp = line[0].GetValue() == "++";
		derefPtrName = line[2].GetValue();
	}
	else if (line.Size() == 2 && (line[0].GetValue() == "++*" || line[0].GetValue() == "--*") &&
		line[1].GetType() == TokenT::IDENTIFIER)
	{
		derefInc = true;
		derefIncOp = line[0].GetValue() == "++*";
		derefPtrName = line[1].GetValue();
	}
	if (derefInc)
	{
		bool inc = derefIncOp;
		LocalVar *ptr = FindLocal(locals, derefPtrName);
		if (RejectBadDeref(compiler, ptr, derefPtrName))
			return false;
		if (LocalPointeeIsConst(ptr))
			return RejectPointeeWrite(derefPtrName);
		if (LocalIsClassPointer(compiler, ptr))
		{
			Symbol *method = FindClassOperator(compiler, ptr->typeName, inc ? ehs::Str_8("++") : ehs::Str_8("--"), false);
			if (!method)
			{
				LangErr("Class '" + ptr->typeName + "' has no " + (inc ? ehs::Str_8("++") : ehs::Str_8("--")) +
					" operator.");
				return false;
			}
			if (!CheckSymbolAccess(compiler, method))
				return false;
			ehs::Str_8 methodName = method->GetName();
			ehs::Vector<ehs::Vector<Token>> callArgs;
			ehs::Vector<Token> thisArg;
			thisArg.Push(Token(TokenT::IDENTIFIER, derefPtrName));
			callArgs.Push((ehs::Vector<Token> &&)thisArg);
			method = FindCallableByName(compiler, methodName);
			return EmitVirtualInstanceCall(compiler, text, lang, locals, derefPtrName, ptr->typeName, method,
				callArgs);
		}
		if (!EmitLoadDerefToRax(compiler, text, lang, locals, derefPtrName))
			return false;
		ehs::UInt_32 elem = PointeeSize(compiler, lang, ptr);
		if (EmitIsAArch64())
		{
			if (inc)
				EmitAddRaxImm(text, 1);
			else
				EmitSubRaxImm(text, 1);
		}
		else if (inc)
		{
			if (elem == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
			else { EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
		}
		else
		{
			if (elem == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
			else { EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
		}
		ehs::UInt_32 spill = AllocFrameSlots(1);
		if (!spill)
			return false;
		EmitStoreLocalFromRax(text, spill, 8);
		if (EmitIsAArch64())
		{
			A64_EmitLoadLocalZx(text, spill, 8);
			A64_EmitMovXnXm(text, 1, 0);
			A64_EmitLoadLocalZx(text, ptr->offset, 8);
			A64_EmitStoreViaX0(text, elem ? elem : 8);
			return true;
		}
		EmitU8(text, 0x50);
		EmitLoadLocalRax64(text, ptr->offset);
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1);
		EmitU8(text, 0x58);
		if (elem == 1)
		{
			EmitU8(text, 0x88); EmitU8(text, 0x01);
		}
		else if (elem == 2)
		{
			EmitU8(text, 0x66); EmitU8(text, 0x89); EmitU8(text, 0x01);
		}
		else if (elem == 4)
		{
			EmitU8(text, 0x89); EmitU8(text, 0x01);
		}
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x01);
		}
		return true;
	}

	// Syscall(...) intrinsic — only low-level escape hatch for OS calls
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue() == "Syscall")
	{
		ehs::UInt_64 open = 0, close = 0;
		for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		{
			if (line[i].GetValue() == "(")
			{
				open = i;
				break;
			}
		}
		if (!MatchCallParens(line, open, close))
			return false;
		ehs::Vector<ehs::Vector<Token>> args;
		CollectCallArgs(line, open, close, args);
		return EmitSyscallCall(compiler, text, lang, locals, args);
	}

	// Del ptr  /  DelArr ptr  /  Del this->ptr  /  DelArr this.ptr
	if (line[0].GetType() == TokenT::KEYWORD)
	{
		const ehs::Str_8 &kw = line[0].GetValue();
		if (kw == "Del" || kw == "DelArr")
		{
			bool isArray = kw == "DelArr";
			PathType path;
			if (line.Size() == 2 && line[1].GetType() == TokenT::IDENTIFIER &&
				!GeneralPath(compiler, lang, locals, ehs::Array<Token>(&line[1], 1), path))
				return EmitOperatorDelete(compiler, text, lang, locals, line[1].GetValue(), isArray);
			if (line.Size() == 4 && line[1].GetType() == TokenT::IDENTIFIER &&
				line[1].GetValue() == "this" &&
				(line[2].GetValue() == "." || line[2].GetValue() == "->") &&
				line[3].GetType() == TokenT::IDENTIFIER)
				return EmitOperatorDelete(compiler, text, lang, locals, line[3].GetValue(), isArray);
			/* Del o.item  /  DelArr o.inner.items */
			const ehs::Array<Token> target(&line[line.Size() > 1 ? 1 : 0], line.Size() - 1);
			if (!PathTypeOf(compiler, lang, locals, target, path) || path.kind != PathKind::POINTER)
			{
				LangErr("Del/DelArr needs a pointer: " + PathText(target));
				return false;
			}
			if (path.isConst)
				return RejectConstWrite(PathText(target));
			LocalVar held;
			held.name = ehs::Str_8("$del") + ehs::Str_8::FromNum(g_classTempSeq++);
			held.typeName = path.typeName;
			held.offset = AllocFrameSlots(1);
			held.size = 8;
			held.isPtr = true;
			if (!held.offset || !EmitPathBase(compiler, text, lang, locals, target))
				return false;
			EmitStoreLocalFromRax(text, held.offset, 8);
			const ehs::Str_8 heldName = held.name;
			locals.Push((LocalVar &&)held);
			return EmitOperatorDelete(compiler, text, lang, locals, heldName, isArray);
		}
	}

	// TypeOf(ptr) as expression statement is unused; handled in declarations / assignment below via keyword call shape.

	{
		bool recognized = false;
		if (TryCompileMethodCall(compiler, text, lang, locals, line, &recognized))
			return true;
		if (recognized)
			return false;
	}

	// ehs::Console::Write(...) / Class::Static(...) / bare function calls
	{
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0;

		if (ParseCallName(compiler, line, 0, callName, open) && MatchCallParens(line, open, close) &&
			close + 1 == line.Size())
		{
			ehs::Vector<ehs::Vector<Token>> args;
			CollectCallArgs(line, open, close, args);
			Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);

			if (fn)
				return EmitResolvedCall(compiler, text, lang, locals, callName, fn, args);
			if (TryCompileFnPtrCall(compiler, text, lang, locals, callName, args))
				return true;
			if (FindLocal(locals, callName) && FindLocal(locals, callName)->isFnPtr)
				return false;
			if (!g_overloadConstError)
				LangErr(UnknownCallMessage(compiler, callName));
			return false;
		}
		if (RejectDottedClassStaticCall(compiler, line, 0))
			return false;
		if (LooksLikeDottedNamespaceAccess(compiler, locals, line, 0))
		{
			LangErr("Namespace access uses '::', as in ehs::Console::Write.");
			return false;
		}
	}

	// FnAddr(FuncName) — load absolute address of a function into rax (for Wayland listeners, etc.)
	if (line.Size() >= 4 && line[0].GetType() == TokenT::KEYWORD && line[0].GetValue() == "FnAddr" &&
		line[1].GetValue() == "(" && line[2].GetType() == TokenT::IDENTIFIER)
	{
		Symbol *fn = FindFunctionByCallName(compiler, line[2].GetValue());
		if (!fn)
			return false;
		ehs::UInt_64 immAt = text->Size();
		if (EmitIsAArch64())
			A64_EmitMovXImm64(text, 0, 0);
		else
		{
			immAt += 2;
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		}
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
		return true;
	}

	// ident = FnAddr(Func)  /  Type ident = FnAddr(Func)
	if (line.Size() >= 6 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "=" &&
		line[2].GetType() == TokenT::KEYWORD && line[2].GetValue() == "FnAddr" &&
		line[3].GetValue() == "(" && line[4].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, line[0].GetValue());
		Symbol *fn = FindFunctionByCallName(compiler, line[4].GetValue());
		if (!fn)
			return false;
		ehs::UInt_64 immAt = text->Size();
		if (EmitIsAArch64())
			A64_EmitMovXImm64(text, 0, 0);
		else
		{
			immAt += 2;
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		}
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
		if (local)
		{
			EmitStoreLocalFromRax(text, local->offset, 8);
			if (!local->isFnPtr)
				BindLocalFnPtr(compiler, local, fn);
			return true;
		}
		return EmitStoreRaxToGlobal(compiler, text, FindGlobalVariable(compiler, line[0].GetValue()));
	}
	if (line.Size() >= 7 && line[0].GetType() == TokenT::TYPE && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=" && line[3].GetType() == TokenT::KEYWORD &&
		line[3].GetValue() == "FnAddr" && line[4].GetValue() == "(" &&
		line[5].GetType() == TokenT::IDENTIFIER)
	{
		Symbol *fn = FindFunctionByCallName(compiler, line[5].GetValue());
		if (!fn)
			return false;
		ehs::UInt_64 immAt = text->Size();
		if (EmitIsAArch64())
			A64_EmitMovXImm64(text, 0, 0);
		else
		{
			immAt += 2;
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		}
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
		ehs::UInt_8 size = PrimitiveSize(lang, line[0].GetValue());
		if (!size)
			size = 8;
		stackSize += size;
		while (size > 1 && stackSize % size)
			++stackSize;
		locals.Push({line[1].GetValue(), line[0].GetValue(), stackSize, size});
		EmitStoreLocalFromRax(text, stackSize, size);
		BindLocalFnPtr(compiler, &locals[locals.Size() - 1], fn);
		return true;
	}

	// ident = DataAddr(globalVar) — absolute address of a .data VARIABLE
	if (line.Size() >= 6 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "=" &&
		line[2].GetType() == TokenT::KEYWORD && line[2].GetValue() == "DataAddr" &&
		line[3].GetValue() == "(" && line[4].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, line[0].GetValue());
		if (!local)
			return false;
		Symbol *global = FindGlobalVariable(compiler, line[4].GetValue());
		if (!global)
			return false;
		ehs::UInt_64 immAt = text->Size();
		if (EmitIsAArch64())
			A64_EmitMovXImm64(text, 0, 0);
		else
		{
			immAt += 2;
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		}
		compiler->AddReloc({immAt, global->GetName(), RelocType::ABS64});
		EmitDerefImportedGlobal(text, global);
		EmitStoreLocalFromRax(text, local->offset, 8);
		return true;
	}

	// Return <expr>  /  Return Func(...)  /  Return Syscall(...)
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue() == "Return")
	{
		if (g_fnClassRetOff && line.Size() > 1)
		{
			if (!EmitClassReturn(compiler, text, lang, locals, line))
				return false;
			if (g_compileLines && !EmitReturnDestructors(compiler, text, lang, locals, *g_compileLines, false))
				return false;
			/* Code after this Return still owns the variable. */
			for (ehs::UInt_64 i = 0; i < locals.Size(); ++i)
				if (locals[i].name.Size() && locals[i].name[0] != '$')
					locals[i].handedOver = false;
			EmitEpilogue(text);
			return true;
		}
		if (line.Size() == 1)
			EmitMovEaxImm32(text, 0);
		else if (line[1].GetType() == TokenT::KEYWORD && line[1].GetValue() == "Syscall")
		{
			ehs::UInt_64 open = 0, close = 0;
			for (ehs::UInt_64 i = 1; i < line.Size(); ++i)
			{
				if (line[i].GetValue() == "(")
				{
					open = i;
					break;
				}
			}
			if (!open || !MatchCallParens(line, open, close))
				return false;
			ehs::Vector<ehs::Vector<Token>> args;
			CollectCallArgs(line, open, close, args);
			if (!EmitSyscallCall(compiler, text, lang, locals, args))
				return false;
		}
		else
		{
			ehs::Str_8 callName;
			ehs::UInt_64 open = 0, close = 0, nameEnd = 1;

			ParseCallName(compiler, line, 1, callName, nameEnd);

			bool emitted = false;
			if (callName.Size() && MatchCallParens(line, nameEnd, close))
			{
				open = nameEnd;

				ehs::Vector<ehs::Vector<Token>> args;
				CollectCallArgs(line, open, close, args);
				Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);

				if (fn)
				{
					/* Bare `Return Foo(...)` only — if operators follow the call
					   (`Return Foo(x) * 12 + 24`), compile the full expression. */
					PathType refType;
					if (close + 1 >= line.Size() &&
						!GeneralPath(compiler, lang, locals, ehs::Array<Token>(&line[1], line.Size() - 1), refType))
					{
			if (!EmitResolvedCall(compiler, text, lang, locals, callName, fn, args))
				return false;
			{
				Symbol *rfn = fn;
				if (rfn)
				{
					const ExprVal from = CallVal(lang, rfn, callName);
					EmitConvertRaxToType(text, lang, from, g_fnRetType);
					if (!g_curRets.Size() || !g_curRets[0].pointer)
						EmitNarrowRax(text, lang, from, g_fnRetType);
				}
			}
			emitted = true;
					}
				}
			}

			if (!emitted)
			{
				ehs::Array<Token> expr(&line[1], line.Size() - 1);
				if (g_curRets.Size() && g_curRets[0].reference)
				{
					if (!EmitLValueAddrToRax(compiler, text, lang, locals, expr))
					{
						LangErr("Reference return needs an lvalue.");
						return false;
					}
					if (g_compileLines && !EmitReturnDestructors(compiler, text, lang, locals, *g_compileLines, true))
						return false;
					EmitEpilogue(text);
					return true;
				}
				bool destPtr = g_curRets.Size() && g_curRets[0].pointer;
				bool converted = false;
				if (!TryConvertExprTo(compiler, text, lang, locals, expr, g_fnRetType, destPtr, false, converted))
					return false;
				if (!converted)
				{
					if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
					{
						LangErr("Failed to compile return expression.");
						return false;
					}
					ConvertRaxFromExpr(compiler, text, lang, locals, expr, g_fnRetType);
					if (!destPtr)
						EmitNarrowRax(text, lang, InferExprVal(compiler, lang, locals, expr), g_fnRetType);
				}
			}
		}

		if (g_compileLines && !EmitReturnDestructors(compiler, text, lang, locals, *g_compileLines, true))
			return false;
		EmitEpilogue(text);
		return true;
	}

	// if (expr) stmt
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue() == "If")
	{
		ehs::UInt_64 open = 0;
		ehs::UInt_64 close = 0;
		for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		{
			if (line[i].GetType() == TokenT::ENCAPSULATOR && line[i].GetValue() == "(")
				open = i;
			if (line[i].GetType() == TokenT::ENCAPSULATOR && line[i].GetValue() == ")")
				close = i;
		}

		if (close <= open + 1 || close + 1 >= line.Size())
			return false;

		ehs::Array<Token> cond(&line[open + 1], close - open - 1);
		ehs::Array<Token> body(&line[close + 1], line.Size() - close - 1);

		ehs::UInt_64 jzAt = 0;
		if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
			return false;

		if (!CompileStatement(compiler, text, lang, locals, stackSize, body, thisType))
			return false;

		PatchCondBrRel(text, jzAt, text->Size());
		return true;
	}

	// while (expr) stmt
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue() == "While")
	{
		ehs::UInt_64 open = 0;
		ehs::UInt_64 close = 0;
		for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		{
			if (line[i].GetType() == TokenT::ENCAPSULATOR && line[i].GetValue() == "(")
				open = i;
			if (line[i].GetType() == TokenT::ENCAPSULATOR && line[i].GetValue() == ")")
				close = i;
		}

		if (close <= open + 1 || close + 1 >= line.Size())
			return false;

		ehs::Array<Token> cond(&line[open + 1], close - open - 1);
		ehs::Array<Token> body(&line[close + 1], line.Size() - close - 1);

		ehs::UInt_64 loopTop = text->Size();
		ehs::UInt_64 jzAt = 0;
		if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
			return false;

		if (!CompileStatement(compiler, text, lang, locals, stackSize, body, thisType))
			return false;

		ehs::UInt_64 backAt = text->Size();
		EmitJmpRel32(text, 0);
		PatchJmpRel(text, backAt, loopTop);
		PatchCondBrRel(text, jzAt, text->Size());
		return true;
	}

	// Char_8 hello[] = "..." — durable .data C-string; local holds Char_8* (safe to Return).
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 6 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "[" && line[3].GetValue() == "]" && line[4].GetValue() == "=" &&
		line[5].GetType() == TokenT::STRING)
	{
		ehs::Str_8 str = line[5].GetLiteral();
		if (!EmitCStringLiteralAddrToRax(compiler, text, str))
			return false;
		stackSize += 8;
		while (stackSize % 8)
			++stackSize;
		/* "*" so Return/calls load the pointer; indexing uses pointer pointee size 1. */
		locals.Push({line[1].GetValue(), ehs::Str_8("*"), stackSize, 8});
		locals[locals.Size() - 1].isPtr = true;
		EmitStoreLocalFromRax(text, stackSize, 8);
		return true;
	}

	// Type *name[N] — stack array of pointers
	if (line.Size() >= 5 && (line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "[")
	{
		ehs::UInt_64 count = 0, closeAt = 0;
		if (!ArrayBracketCount(compiler, &locals, line, 3, count, closeAt) || closeAt + 1 != line.Size())
		{
			LangErr("Array '" + line[2].GetValue() + "' needs a fixed count, as in Type name[4].");
			return false;
		}
		ehs::UInt_32 bytes = (ehs::UInt_32)count * 8;
		while (stackSize % 8)
			++stackSize;
		stackSize += bytes;
		ehs::Str_8 arrType = line[0].GetValue();
		arrType += "*[]";
		locals.Push({line[2].GetValue(), arrType, stackSize, bytes, StackArrayDebugType(line[0].GetValue() + "*", (ehs::UInt_32)count)});
		for (ehs::UInt_64 i = 0; i < count; ++i)
			EmitStoreLocalImm(text, stackSize - (ehs::UInt_32)(i * 8), 8, 0);
		return true;
	}

	// Char_8 buf[64] — sized stack buffer (for Read / mutable scratch)
	// Also Type name[N] = { ... } and Type name[] = { ... }
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 4 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "[" && !FindClassByName(compiler, line[0].GetValue()))
	{
		bool sized = false;
		bool unsizedBrace = false;
		ehs::UInt_32 bytes = 0;
		ehs::UInt_64 afterDecl = 0;

		if (!ArrayCountIsKnown(compiler, &locals, line))
			return false;

		ehs::UInt_64 counted = 0, countClose = 0;
		if (ArrayBracketCount(compiler, &locals, line, 2, counted, countClose))
		{
			sized = true;
			bytes = (ehs::UInt_32)counted;
			afterDecl = countClose + 1;
		}
		else if (line[3].GetValue() == "]" && line.Size() >= 6 && line[4].GetValue() == "=" &&
			line[5].GetValue() == "{")
		{
			unsizedBrace = true;
			afterDecl = 4;
		}

		if (sized || unsizedBrace)
		{
			ehs::Vector<ehs::UInt_64> inits;
			bool hasInits = false;
			if (!ParseOptionalArrayBraceInit(compiler, &locals, line, afterDecl, inits, hasInits))
			{
				LangErr("Invalid array initializer for " + line[1].GetValue() + ".");
				return false;
			}

			if (unsizedBrace)
			{
				if (!hasInits || !inits.Size())
				{
					LangErr("Unsized array " + line[1].GetValue() + " needs a brace initializer.");
					return false;
				}
				bytes = (ehs::UInt_32)inits.Size();
			}

			if (!bytes)
				return false;
			ehs::UInt_8 elem = PrimitiveSize(lang, line[0].GetValue());
			if (!elem)
				elem = 1;
			ehs::UInt_32 count = bytes;
			if (unsizedBrace)
				count = (ehs::UInt_32)inits.Size();
			if (inits.Size() > count)
			{
				LangErr("Too many initializers for array " + line[1].GetValue() + ".");
				return false;
			}

			bytes = count * elem;
			if (elem > 1)
			{
				while (stackSize % elem)
					++stackSize;
			}
			stackSize += bytes;
			locals.Push({line[1].GetValue(), MakeArrayTypeName(lang, line[0].GetValue()), stackSize, bytes,
				StackArrayDebugType(line[0].GetValue(), count)});

			for (ehs::UInt_32 i = 0; i < count; ++i)
			{
				ehs::UInt_64 v = (i < inits.Size()) ? inits[i] : 0;
				EmitStoreLocalImm(text, stackSize - i * elem, elem, v);
			}

			return true;
		}
	}

	// Class construction: Bar bar  /  Bar bar()  /  Bar bar(true)
	if (line.Size() >= 2 && line[1].GetType() == TokenT::IDENTIFIER &&
		(line[0].GetType() == TokenT::IDENTIFIER || line[0].GetType() == TokenT::TYPE))
	{
		Symbol *classSym = FindClassByName(compiler, line[0].GetValue());
		bool looksLikeCtorCall = false;
		bool hasAssign = false;
		bool hasArray = false;
		for (ehs::UInt_64 t = 2; t < line.Size(); ++t)
		{
			/* What follows belongs to the arguments, as in Bar bar(list[0]). */
			if (line[t].GetValue() == "(")
			{
				looksLikeCtorCall = true;
				break;
			}
			if (line[t].GetValue() == "=")
				hasAssign = true;
			if (line[t].GetValue() == "[")
				hasArray = true;
		}

		if (classSym && !hasAssign && line.Size() > 2 && line[2].GetValue() == "[" &&
			!ArrayCountIsKnown(compiler, &locals, line))
			return false;

		ehs::UInt_64 classCount = 0, classClose = 0;
		if (classSym && !hasAssign && hasArray && line.Size() >= 5 && line[2].GetValue() == "[" &&
			ArrayBracketCount(compiler, &locals, line, 2, classCount, classClose) && classClose + 1 == line.Size())
		{
			if (!CheckConcreteClass(compiler, classSym->GetName()))
				return false;
			ehs::UInt_64 count = classCount;
			if (!count)
				return false;
			ehs::UInt_32 elem = (ehs::UInt_32)(classSym->GetSize() ? classSym->GetSize() : 8);
			ehs::UInt_32 bytes = (ehs::UInt_32)count * elem;
			if (elem > 1)
			{
				while (stackSize % 8)
					++stackSize;
			}
			stackSize += bytes;
			ehs::Str_8 arrType = classSym->GetName();
			arrType += "[]";
			locals.Push({line[1].GetValue(), arrType, stackSize, bytes,
				StackArrayDebugType(classSym->GetName(), (ehs::UInt_32)count)});
			ehs::UInt_32 iOff = AllocFrameSlots(1);
			if (!iOff)
				return false;
			EmitStoreLocalImm(text, iOff, 8, 0);
			ehs::UInt_64 loopTop = text->Size();
			EmitLoadLocalRax64(text, iOff);
			if (EmitIsAArch64())
				A64_EmitCmpX0Imm64(text, count);
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0x3D); EmitU32(text, (ehs::UInt_32)count);
			}
			ehs::UInt_64 jaeAt = text->Size();
			if (EmitIsAArch64())
				A64_EmitBCond(text, 0x2, 0); /* HS */
			else
			{
				EmitU8(text, 0x0F); EmitU8(text, 0x83); EmitU32(text, 0);
			}
			ehs::Array<Token> indexExpr;
			indexExpr.Push(Token(TokenT::IDENTIFIER, ehs::Str_8("$carr_i")));
			/* Bind index local so items[i] can use it. */
			LocalVar *idxLocal = FindLocal(locals, ehs::Str_8("$carr_i"));
			if (!idxLocal)
			{
				stackSize += 8;
				locals.Push({ehs::Str_8("$carr_i"), ehs::Str_8("UInt_64"), stackSize, 8});
				idxLocal = FindLocal(locals, ehs::Str_8("$carr_i"));
			}
			if (idxLocal)
				idxLocal->offset = iOff;
			if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, line[1].GetValue(), indexExpr))
				return false;
			ehs::UInt_32 elemOff = AllocFrameSlots(1);
			if (!elemOff)
				return false;
			EmitStoreLocalFromRax(text, elemOff, 8);
			ehs::Str_8 tmpName = ehs::Str_8("$carr") + ehs::Str_8::FromNum(g_classTempSeq++);
			LocalVar tmp;
			tmp.name = tmpName;
			tmp.typeName = classSym->GetName();
			tmp.offset = elemOff;
			tmp.size = 8;
			tmp.isPtr = true;
			locals.Push((LocalVar &&)tmp);
			EmitZeroObject(text, elemOff, elem);
			EmitLoadLocalRax64(text, elemOff);
			EmitStoreClassVptr(compiler, text, classSym->GetName());
			ehs::Vector<ehs::Vector<Token>> noArgs;
			ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, classSym->GetName(), noArgs);
			if (ctorName.Size())
			{
				ehs::Vector<ehs::Vector<Token>> callArgs;
				ehs::Vector<Token> thisArg;
				thisArg.Push(Token(TokenT::IDENTIFIER, tmpName));
				callArgs.Push((ehs::Vector<Token> &&)thisArg);
				Symbol *ctor = FindCallableByName(compiler, ctorName);
				if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
					return false;
			}
			else if (!EmitFinishClassConstruction(compiler, text, lang, locals, tmpName, classSym->GetName(), false))
				return false;
			EmitLoadLocalRax64(text, iOff);
			if (EmitIsAArch64())
				A64_EmitAddW0Imm32(text, 1);
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xC0); EmitU8(text, 1);
			}
			EmitStoreLocalFromRax(text, iOff, 8);
			ehs::UInt_64 backAt = text->Size();
			EmitJmpRel32(text, 0);
			PatchJmpRel(text, backAt, loopTop);
			PatchCondBrRel(text, jaeAt, text->Size());
			return true;
		}

		if (classSym && !hasAssign && !hasArray && (looksLikeCtorCall || line.Size() == 2))
		{
			if (!CheckConcreteClass(compiler, classSym->GetName()))
				return false;
			ehs::UInt_32 size = (ehs::UInt_32)(classSym->GetSize() ? classSym->GetSize() : 1);
			stackSize += size;
			while (size > 1 && stackSize % size)
				++stackSize;

			ehs::Str_8 objName = line[1].GetValue();
			locals.Push({objName, classSym->GetName(), stackSize, size});

			EmitZeroLocal(text, stackSize, size);

			// Object vptr at offset 0
			EmitLeaRaxLocal(text, stackSize);
			EmitStoreClassVptr(compiler, text, classSym->GetName());

			ehs::UInt_64 ctorOpen = 0, ctorClose = 0;
			if (line.Size() >= 3 && line[2].GetValue() == "(")
			{
				ctorOpen = 2;
				if (!MatchCallParens(line, ctorOpen, ctorClose) || ctorClose + 1 != line.Size())
				{
					LangErr("Invalid constructor arguments for " + classSym->GetName() + ".");
					return false;
				}
			}
			ehs::Vector<ehs::Vector<Token>> userArgs;
			if (ctorOpen && ctorClose > ctorOpen)
				CollectCallArgs(line, ctorOpen, ctorClose, userArgs);
			ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, classSym->GetName(), userArgs);
			if (!ctorName.Size() && (userArgs.Size() || ClassHasConstructor(compiler, classSym->GetName())))
			{
				bool wantMove = userArgs.Size() == 1 && userArgs[0].Size() >= 2 &&
					userArgs[0][0].GetValue() == "Mv" &&
					userArgs[0][1].GetType() == TokenT::IDENTIFIER;
				if (wantMove && !ClassHasUserMove(compiler, classSym->GetName()))
				{
					if (!EmitClassTransfer(compiler, text, lang, locals, objName, userArgs[0][1].GetValue(), true))
						return false;
					return true;
				}
				LangErr("No matching constructor for " + classSym->GetName() + ".");
				return false;
			}
			if (ctorName.Size())
			{
				ehs::Vector<ehs::Vector<Token>> callArgs;
				ehs::Vector<Token> thisArg;
				thisArg.Push(Token(TokenT::IDENTIFIER, objName));
				callArgs.Push((ehs::Vector<Token> &&)thisArg);
				for (ehs::UInt_64 ai = 0; ai < userArgs.Size(); ++ai)
					callArgs.Push((ehs::Vector<Token> &&)userArgs[ai]);
				Symbol *ctor = FindCallableByName(compiler, ctorName);
				if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
					return false;
			}
			else if (!EmitFinishClassConstruction(compiler, text, lang, locals, objName, classSym->GetName(), false))
				return false;

			return true;
		}
	}

	// Type *name = New Type  /  Type *name = New Type[n]  /  Type *name = New Type[]{...}
	// /  Type *name = New Class(...)
	if (line.Size() >= 6 &&
		(line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=" &&
		line[4].GetType() == TokenT::KEYWORD && line[4].GetValue() == "New")
	{
		ehs::Str_8 ptrName = line[2].GetValue();
		ehs::Str_8 allocType = line[5].GetValue();
		if (FindClassByName(compiler, allocType) && !CheckConcreteClass(compiler, allocType))
			return false;
		ehs::UInt_32 elemSize = TypeAllocSize(compiler, lang, allocType);
		ehs::UInt_64 count = 1;
		bool isArray = false;
		bool unsizedArray = false;
		ehs::UInt_64 ctorOpen = 0, ctorClose = 0;
		ehs::Vector<ehs::UInt_64> arrayInits;
		bool hasArrayInits = false;

		if (line.Size() >= 8 && line[6].GetValue() == "[")
		{
			ehs::UInt_64 afterDecl = 0;
			if (line[7].GetType() == TokenT::NUMBER && line.Size() >= 9 && line[8].GetValue() == "]")
			{
				isArray = true;
				count = line[7].GetValue().ToDecimal<ehs::UInt_64>();
				if (!count)
					return false;
				afterDecl = 9;
			}
			else if (line[7].GetValue() == "]")
			{
				isArray = true;
				unsizedArray = true;
				afterDecl = 8;
			}
			else
			{
				ehs::UInt_64 close = 0;
				if (!FindCloseBracket(line, 6, close) || close <= 7)
				{
					LangErr("Invalid heap array size for " + ptrName + ".");
					return false;
				}
				isArray = true;
				afterDecl = close + 1;
			}

			ehs::UInt_64 braceAt = afterDecl;
			if (braceAt < line.Size() && line[braceAt].GetValue() == "=")
				++braceAt;
			if (braceAt < line.Size())
			{
				if (line[braceAt].GetValue() != "{")
				{
					LangErr("Invalid heap array initializer for " + ptrName + ".");
					return false;
				}
				ehs::UInt_64 end = 0;
				if (!ParseBraceInitializer(compiler, &locals, line, braceAt, arrayInits, end) || end != line.Size())
				{
					LangErr("Invalid heap array initializer for " + ptrName + ".");
					return false;
				}
				hasArrayInits = true;
			}

			if (unsizedArray)
			{
				if (!hasArrayInits || !arrayInits.Size())
				{
					LangErr("Unsized heap array " + ptrName + " needs a brace initializer.");
					return false;
				}
				count = arrayInits.Size();
			}
			if (arrayInits.Size() > count)
			{
				LangErr("Too many initializers for heap array " + ptrName + ".");
				return false;
			}
			if (hasArrayInits && (!lang || !lang->GetPrimitive(allocType) ||
				(elemSize != 1 && elemSize != 2 && elemSize != 4 && elemSize != 8)))
			{
				LangErr("Heap array initializer requires a primitive element type.");
				return false;
			}
		}
		else
		{
			for (ehs::UInt_64 i = 6; i < line.Size(); ++i)
			{
				if (line[i].GetValue() == "(")
				{
					ctorOpen = i;
					if (!MatchCallParens(line, ctorOpen, ctorClose))
						return false;
					break;
				}
			}
		}

		Symbol *lhsClass = FindClassByName(compiler, line[0].GetValue());
		Symbol *allocClass = FindClassByName(compiler, allocType);

		/* Snapshot names/ids before EmitOperatorNew / ctor args AddSymbol. */
		ehs::Str_8 lhsClassName;
		ehs::Str_8 allocClassName;
		ehs::UInt_64 allocClassId = 0;
		if (lhsClass)
			lhsClassName = lhsClass->GetName();
		if (allocClass)
		{
			allocClassName = allocClass->GetName();
			allocClassId = allocClass->GetId();
		}
		lhsClass = nullptr;
		allocClass = nullptr;

		if (lhsClassName.Size() && allocClassName.Size() &&
			!ClassPtrAssignable(compiler, lhsClassName, allocClassName))
		{
			LangErr("Cannot store \"" + allocType + "\" in \"" + line[0].GetValue() + " *\".");
			return false;
		}

		ehs::UInt_64 bytes = (ehs::UInt_64)elemSize * count;
		bool classArray = isArray && allocClassName.Size();
		if (isArray)
			bytes += 8;
		ehs::UInt_32 declCountOff = 0;
		bool runtimeCount = isArray && !unsizedArray && !hasArrayInits &&
			!(line.Size() >= 9 && line[7].GetType() == TokenT::NUMBER && line[8].GetValue() == "]");
		if (runtimeCount)
		{
			ehs::UInt_64 close = 0;
			if (!FindCloseBracket(line, 6, close) || close <= 7)
			{
				LangErr("Invalid heap array size for " + ptrName + ".");
				return false;
			}
			ehs::Array<Token> sizeExpr(&line[7], close - 7);
			if (!CompileExpressionToRax(compiler, text, lang, locals, sizeExpr))
				return false;
			declCountOff = AllocFrameSlots(1);
			if (!declCountOff)
				return false;
			EmitStoreLocalFromRax(text, declCountOff, 8);
			EmitScaleRax(text, elemSize);
			EmitAddRaxImm(text, 8);
			if (!EmitOperatorNewFromRax(compiler, text))
				return false;
		}
		else if (!EmitOperatorNew(compiler, text, bytes))
			return false;

		if (isArray)
		{
			ehs::UInt_32 rawOff = AllocFrameSlots(1);
			if (!rawOff)
				return false;
			EmitStoreLocalFromRax(text, rawOff, 8);
			if (!declCountOff)
			{
				declCountOff = AllocFrameSlots(1);
				if (!declCountOff)
					return false;
				EmitStoreLocalImm(text, declCountOff, 8, count);
			}
			EmitPlantClassArrayCookie(text, rawOff, declCountOff);
			EmitLoadLocalRax64(text, rawOff);
			EmitAddRaxImm(text, 8);
		}

		stackSize += 8;
		while (stackSize % 8)
			++stackSize;

		ehs::Str_8 localType = allocType;
		if (lhsClassName.Size())
			localType = lhsClassName;
		else if (allocClassName.Size())
			localType = allocClassName;
		else if (!allocType.Size())
			localType = isArray ? ehs::Str_8("*[]") : ehs::Str_8("*");

		locals.Push({ptrName, (ehs::Str_8 &&)localType, stackSize, 8});
		locals[locals.Size() - 1].isPtr = true;
		locals[locals.Size() - 1].isArrayPtr = isArray;
		EmitStoreLocalFromRax(text, stackSize, 8);

		if (isArray && hasArrayInits)
		{
			ehs::UInt_8 storeSize = (ehs::UInt_8)elemSize;
			for (ehs::UInt_64 i = 0; i < count; ++i)
			{
				ehs::UInt_64 v = (i < arrayInits.Size()) ? arrayInits[i] : 0;
				EmitStoreImmViaPtr(text, stackSize, (ehs::UInt_32)(i * elemSize), storeSize, v);
			}
		}

		if (!isArray && !allocClassName.Size() && ctorOpen && ctorClose > ctorOpen + 1 &&
			lang && lang->GetPrimitive(allocType))
		{
			if (elemSize != 1 && elemSize != 2 && elemSize != 4 && elemSize != 8)
			{
				LangErr("Heap initializer requires a primitive element type.");
				return false;
			}
			ehs::Array<Token> initExpr(&line[ctorOpen + 1], ctorClose - ctorOpen - 1);
			if (!CompileExpressionToRax(compiler, text, lang, locals, initExpr))
				return false;
			ConvertRaxFromExpr(compiler, text, lang, locals, initExpr, allocType);
			EmitStoreRaxViaPtr(text, stackSize, (ehs::UInt_8)elemSize);
		}

		if (isArray && allocClassName.Size())
		{
			ehs::UInt_32 ptrOff = stackSize;
			if (!declCountOff)
				return false;
			if (!EmitConstructClassHeapArray(compiler, text, lang, locals, ptrOff, declCountOff, allocClassName))
				return false;
		}
		else if (allocClassName.Size())
		{
			EmitLoadLocalRax64(text, stackSize);
			EmitStoreClassVptr(compiler, text, allocClassName);

			ehs::Vector<ehs::Vector<Token>> userArgs;
			if (ctorOpen && ctorClose > ctorOpen)
				CollectCallArgs(line, ctorOpen, ctorClose, userArgs);
			ehs::Str_8 ctorName = SelectConstructorName(compiler, lang, locals, allocClassName, userArgs);
			if (!ctorName.Size() && (userArgs.Size() || ClassHasConstructor(compiler, allocClassName)))
			{
				LangErr("No matching constructor for " + allocClassName + ".");
				return false;
			}
			if (ctorName.Size())
			{
				ehs::Vector<ehs::Vector<Token>> callArgs;
				ehs::Vector<Token> thisArg;
				thisArg.Push(Token(TokenT::IDENTIFIER, ptrName));
				callArgs.Push((ehs::Vector<Token> &&)thisArg);
				for (ehs::UInt_64 ai = 0; ai < userArgs.Size(); ++ai)
					callArgs.Push((ehs::Vector<Token> &&)userArgs[ai]);
				Symbol *ctor = FindCallableByName(compiler, ctorName);
				if (!EmitFunctionCall(compiler, text, lang, locals, ctor, callArgs))
					return false;
			}
			else if (!EmitFinishClassConstruction(compiler, text, lang, locals, ptrName, allocClassName, false))
				return false;
		}

		return true;
	}

	// Type *name = TypeOf(ptr) is invalid; TypeOf returns UInt_64.
	// UInt_64 name = TypeOf(ptr)
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 5 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=" && line[3].GetType() == TokenT::KEYWORD)
	{
		const ehs::Str_8 &kw = line[3].GetValue();
		if (kw == "TypeOf" && line.Size() >= 6 && line[4].GetValue() == "(" &&
			line[5].GetType() == TokenT::IDENTIFIER)
		{
			if (!EmitLoadPtrTypeId(text, locals, line[5].GetValue()))
				return false;

			stackSize += 8;
			while (stackSize % 8)
				++stackSize;
			locals.Push({line[1].GetValue(), line[0].GetValue(), stackSize, 8});
			EmitStoreLocalFromRax(text, stackSize, 8);
			return true;
		}
	}

	// Base *name = derivedPtr  (polymorphic upcast)
	if ((line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) && line.Size() == 5 &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=" &&
		line[4].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *src = FindLocal(locals, line[4].GetValue());
		Symbol *dstClass = FindClassByName(compiler, line[0].GetValue());
		if (src && dstClass && src->size == 8 && src->typeName != "*[]")
		{
			if (!(src->typeName.Size() && src->typeName != "*" &&
				!ClassPtrAssignable(compiler, line[0].GetValue(), src->typeName)))
			{
				ehs::UInt_32 srcOff = src->offset;
				stackSize += 8;
				while (stackSize % 8)
					++stackSize;
				locals.Push({line[2].GetValue(), dstClass->GetName(), stackSize, 8});
				locals[locals.Size() - 1].isPtr = true;
				EmitLoadLocalRax64(text, srcOff);
				EmitStoreLocalFromRax(text, stackSize, 8);
				return true;
			}
		}
	}

	// Type *name = expr  (primitive reinterpret / general pointer init, including casts)
	if (line.Size() >= 5 &&
		(line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=")
	{
		const Primitive *prim = lang->GetPrimitive(line[0].GetValue());
		Symbol *dstClass = FindClassByName(compiler, line[0].GetValue());
		if (prim || dstClass)
		{
			ehs::Array<Token> expr(&line[4], line.Size() - 4);
			if (!RejectConstAddress(compiler, locals, expr, mods.isConst))
				return false;
			bool converted = false;
			if (!TryConvertExprTo(compiler, text, lang, locals, expr, line[0].GetValue(), true, false, converted,
				mods.isConst))
				return false;
			if (!converted && !CompileExpressionToRax(compiler, text, lang, locals, expr))
				return false;

			stackSize += 8;
			while (stackSize % 8)
				++stackSize;

			ehs::Str_8 localType = dstClass ? dstClass->GetName() : line[0].GetValue();
			locals.Push({line[2].GetValue(), (ehs::Str_8 &&)localType, stackSize, 8});
			locals[locals.Size() - 1].isPtr = true;
			locals[locals.Size() - 1].isArrayPtr = ExprKeepsArrayLength(compiler, locals, expr);
			EmitStoreLocalFromRax(text, stackSize, 8);
			return true;
		}
	}

	// Class value init: Buf x = Make() / Buf y = x / Buf z = Mv y
	if ((line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) && line.Size() >= 4 &&
		line[1].GetType() == TokenT::IDENTIFIER && line[2].GetValue() == "=" &&
		FindClassByName(compiler, line[0].GetValue()))
	{
		ehs::Array<Token> rhs(&line[3], line.Size() - 3);
		if (IsBraceList(rhs))
		{
			ehs::Array<Token> decl;
			decl.Push(line[0]);
			decl.Push(line[1]);
			return EmitBraceListArgs(compiler, text, lang, locals, FindClassByName(compiler, line[0].GetValue())->GetName(),
				rhs, decl) && CompileStatement(compiler, text, lang, locals, stackSize, decl, thisType);
		}
		return EmitClassInit(compiler, text, lang, locals, stackSize, line[0].GetValue(), line[1].GetValue(), rhs);
	}

	// Type name = expr  (literal, local/param/global, call, or longer expression)
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 4 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=")
	{
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0, nameAt = 3;

		ParseCallName(compiler, line, 3, callName, nameAt);
		if (!callName.Size() && line[3].GetType() == TokenT::KEYWORD && line[3].GetValue() == "Syscall")
		{
			for (ehs::UInt_64 i = 3; i < line.Size(); ++i)
			{
				if (line[i].GetValue() == "(")
				{
					open = i;
					break;
				}
			}
			if (!open || !MatchCallParens(line, open, close))
				return false;
			ehs::Vector<ehs::Vector<Token>> args;
			CollectCallArgs(line, open, close, args);
			if (!EmitSyscallCall(compiler, text, lang, locals, args))
				return false;

			ehs::UInt_8 size = PrimitiveSize(lang, line[0].GetValue());
			if (!size)
				size = 8;
			stackSize += size;
			while (size > 1 && stackSize % size)
				++stackSize;
			locals.Push({line[1].GetValue(), line[0].GetValue(), stackSize, size});
			EmitStoreLocalFromRax(text, stackSize, size);
			return true;
		}

		if (callName.Size() && MatchCallParens(line, nameAt, close))
		{
			open = nameAt;
			/* Pure call init only when ')' ends the RHS. Otherwise
			   `UInt_64 n = Scroll() + i + 1` must use the expression compiler
			   (same rule as CompileExpressionToRax for `Foo() != 9`). */
			PathType refType;
			if (close + 1 == line.Size() &&
				!GeneralPath(compiler, lang, locals, ehs::Array<Token>(&line[3], line.Size() - 3), refType))
			{
				ehs::Vector<ehs::Vector<Token>> args;
				CollectCallArgs(line, open, close, args);
				Symbol *fn = ResolveFunctionOverload(compiler, lang, locals, callName, args);

				if (!fn)
				{
					if (!TryCompileFnPtrCall(compiler, text, lang, locals, callName, args))
					{
						if (FindLocal(locals, callName) && FindLocal(locals, callName)->isFnPtr)
							return false;
						if (!g_overloadConstError)
							LangErr(UnknownCallMessage(compiler, callName));
						return false;
					}
					LocalVar *fp = FindLocal(locals, callName);
					Symbol *sig = fp ? FindCallableByName(compiler, fp->fnPtrSym) : nullptr;
					if (sig)
						ConvertRaxFromValueType(text, lang, sig->GetValueType(), line[0].GetValue());
				}
				else if (!EmitResolvedCall(compiler, text, lang, locals, callName, fn, args))
					return false;
				else
				{
					Symbol *rfn = fn;
					if (rfn)
						ConvertRaxFromValueType(text, lang, rfn->GetValueType(), line[0].GetValue());
				}

				ehs::UInt_8 size = PrimitiveSize(lang, line[0].GetValue());
				if (!size)
					size = 8;
				stackSize += size;
				while (stackSize % size)
					++stackSize;
				locals.Push({line[1].GetValue(), line[0].GetValue(), stackSize, size});
				EmitStoreLocalFromRax(text, stackSize, size);
				return true;
			}
		}

		// Type name = general expression (*p, p[i], Call()+x, a<b, ...)
		{
			ehs::Array<Token> expr(&line[3], line.Size() - 3);
			bool converted = false;
			if (!TryConvertExprTo(compiler, text, lang, locals, expr, line[0].GetValue(), false, false, converted))
				return false;
			if (converted || CompileExpressionToRax(compiler, text, lang, locals, expr))
			{
				if (!converted)
					ConvertRaxFromExpr(compiler, text, lang, locals, expr, line[0].GetValue());
				ehs::UInt_8 size = PrimitiveSize(lang, line[0].GetValue());
				if (!size)
					size = 8;
				stackSize += size;
				while (stackSize % size)
					++stackSize;
				locals.Push({line[1].GetValue(), line[0].GetValue(), stackSize, size});
				if (mods.isConst)
					RememberLocalConst(compiler, locals, expr);
				EmitStoreLocalFromRax(text, stackSize, size);
				return true;
			}
			bool initComma = false;
			ehs::SInt_64 initDepth = 0;
			for (ehs::UInt_64 ei = 0; ei < expr.Size(); ++ei)
			{
				if (expr[ei].GetValue() == "(" || expr[ei].GetValue() == "[")
					++initDepth;
				else if (expr[ei].GetValue() == ")" || expr[ei].GetValue() == "]")
					--initDepth;
				else if (initDepth == 0 && expr[ei].GetValue() == ",")
					initComma = true;
			}
			if (!initComma)
				return false;
		}
	}

	// Type &name = lvalue
	if (line.Size() >= 5 && (line[0].GetType() == TokenT::TYPE || (line[0].GetType() == TokenT::IDENTIFIER &&
			!FindLocal(locals, line[0].GetValue()) && FindClassByName(compiler, line[0].GetValue()))) &&
		line[1].GetValue() == "&" &&
		line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=")
	{
		ehs::Array<Token> rhs(&line[4], line.Size() - 4);
		if (!RejectConstBinding(compiler, locals, rhs, mods.isConst))
			return false;
		if (!EmitLValueAddrToRax(compiler, text, lang, locals, rhs))
		{
			LangErr("Reference initializer must be an lvalue.");
			return false;
		}
		stackSize += 8;
		while (stackSize % 8)
			++stackSize;
		LocalVar rv;
		rv.name = line[2].GetValue();
		rv.typeName = line[0].GetValue();
		rv.offset = stackSize;
		rv.size = 8;
		rv.isPtr = true;
		rv.isRef = true;
		rv.isClassVal = FindClassByName(compiler, rv.typeName) != nullptr;
		locals.Push((LocalVar &&)rv);
		EmitStoreLocalFromRax(text, stackSize, 8);
		return true;
	}

	// Multi / single declarations: Type a = 1, b = 2
	if (line[0].GetType() == TokenT::TYPE && line[1].GetType() == TokenT::IDENTIFIER)
	{
		if (FindClassByName(compiler, line[0].GetValue()))
			return false;

		bool isArray = false;
		for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
			if (line[i].GetValue() == "[")
				isArray = true;

		if (isArray)
			return false;

		if (!lang->GetPrimitive(line[0].GetValue()))
			return false;

		ehs::UInt_8 size = PrimitiveSize(lang, line[0].GetValue());
		ehs::UInt_64 i = 1;

		while (i < line.Size())
		{
			if (line[i].GetType() != TokenT::IDENTIFIER)
				break;

			ehs::Str_8 name = line[i].GetValue();
			++i;

			ehs::UInt_64 init = 0;
			bool hasInit = false;

			if (mods.isConst && !(i < line.Size() && line[i].GetValue() == "="))
			{
				LangErr("Const '" + name + "' needs an initializer.");
				return false;
			}

			if (i < line.Size() && line[i].GetValue() == "=")
			{
				++i;
				if (i >= line.Size())
					return false;

				init = ConvertConstBits(lang, line[i], false, line[0].GetValue());

				hasInit = true;
				++i;
			}

			stackSize += size;
			while (size && stackSize % size)
				++stackSize;

			locals.Push({name, line[0].GetValue(), stackSize, size});
			if (mods.isConst && hasInit)
				RememberLocalConst(compiler, locals, ehs::Array<Token>(&line[i - 1], 1));

			if (hasInit)
				EmitStoreLocalImm(text, stackSize, size, init);

			if (i < line.Size() && line[i].GetType() == TokenT::SEPARATOR)
				++i;
		}

		return true;
	}

	// Object held in a member: this->name = expr  /  name = expr  /  o.inner.item = expr
	{
		ehs::SInt_64 depth = 0;
		ehs::UInt_64 eqAt = 0;
		for (ehs::UInt_64 t = 0; t < line.Size() && !eqAt; ++t)
		{
			const ehs::Str_8 &v = line[t].GetValue();
			if (v == "(" || v == "[")
				++depth;
			else if (v == ")" || v == "]")
				--depth;
			else if (depth == 0 && v == "=")
				eqAt = t;
		}
		if (eqAt && eqAt + 1 < line.Size())
		{
			ehs::Array<Token> path(&line[0], eqAt);
			ehs::Array<Token> rhs(&line[eqAt + 1], line.Size() - eqAt - 1);
			ehs::Str_8 className;
			ehs::Str_8 objName;
			PathType pathType;
			if (GeneralPath(compiler, lang, locals, path, pathType))
			{
				if (pathType.kind != PathKind::VALUE || !FindClassByName(compiler, pathType.typeName))
					return EmitPathAssign(compiler, text, lang, locals, path, pathType, rhs);
				if (pathType.isConst)
					return RejectConstWrite(PathText(path));
				return EmitPathSlot(compiler, text, lang, locals, path) &&
					EmitClassElemAssign(compiler, text, lang, locals, pathType.typeName, rhs);
			}
			if (ClassMemberPath(compiler, locals, path, className))
				return ClassMemberWriteAllowed(compiler, locals, path) &&
					BindClassMemberPath(compiler, text, lang, locals, path, objName, className) &&
					EmitClassAssign(compiler, text, lang, locals, objName, rhs);
			if (eqAt == 1 && !FindLocal(locals, line[0].GetValue()) && g_stmtThisType.Size())
			{
				Symbol *stat = FindStaticMember(compiler, g_stmtThisType, line[0].GetValue());
				if (GlobalIsClassObject(compiler, stat))
				{
					if (stat->IsConst() && !g_inConstructor)
						return RejectConstWrite(stat->GetName());
					return EmitClassAssign(compiler, text, lang, locals, line[0].GetValue(), rhs);
				}
			}
		}
	}

	// Member chain assign: o.inner.value = expr  /  Make().value = expr  /  items[i].inner.field = expr
	{
		ehs::SInt_64 sep = -1;
		ehs::SInt_32 depth = 0;
		ehs::UInt_64 hops = 0;
		ehs::UInt_64 eqAt = 0;
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			const ehs::Str_8 &v = line[t].GetValue();
			if (v == "(" || v == "[")
				++depth;
			else if (v == ")" || v == "]")
				--depth;
			else if (depth == 0 && (v == "." || v == "->"))
			{
				sep = (ehs::SInt_64)t;
				++hops;
			}
			else if (depth == 0 && v == "=")
			{
				eqAt = t;
				break;
			}
		}
		if (eqAt && sep > 0 && (ehs::UInt_64)sep + 2 == eqAt &&
			line[(ehs::UInt_64)sep + 1].GetType() == TokenT::IDENTIFIER &&
			(hops > 1 || line[0].GetValue() == "(" || (line.Size() > 2 && line[1].GetValue() == "(") ||
				(line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "[")))
		{
			ehs::Array<Token> prefix(&line[0], (ehs::UInt_64)sep);
			ehs::Str_8 objName;
			ehs::Str_8 className;
			const ehs::Array<Token> target(&line[0], eqAt);
			PathType targetType;
			if (PathTypeOf(compiler, lang, locals, target, targetType) && targetType.isConst)
				return RejectConstWrite(PathText(target));
			if (!BindClassPrefixExpr(compiler, text, lang, locals, prefix, objName, className))
				return false;
			ehs::Array<Token> rhs(&line[eqAt + 1], line.Size() - eqAt - 1);
			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;
			Symbol *member = FindMember(compiler, className, line[(ehs::UInt_64)sep + 1].GetValue());
			if (member && !MemberIsPointer(compiler, lang, member))
				ConvertRaxFromExpr(compiler, text, lang, locals, rhs, member->GetValueType());
			return EmitMemberStoreFromRax(compiler, text, locals, objName, line[(ehs::UInt_64)sep + 1].GetValue(),
				g_stmtThisType);
		}
	}

	// Member assign: this->enabled = expr  or  bar.enabled = expr
	if (line.Size() >= 5 && line[0].GetType() == TokenT::IDENTIFIER &&
		(line[1].GetValue() == "." || line[1].GetValue() == "->") &&
		line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=")
	{
		ehs::Str_8 objName = line[0].GetValue();
		ehs::Str_8 memberName = line[2].GetValue();
		ehs::Array<Token> expr(&line[4], line.Size() - 4);

		if (!FindLocal(locals, objName) && objName != "this" && FindClassByName(compiler, objName))
		{
			Symbol *stat = FindStaticMember(compiler, objName, memberName);
			if (!stat)
				return false;
			if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
				return false;
			ConvertRaxFromExpr(compiler, text, lang, locals, expr, stat->GetValueType());
			return EmitStoreRaxToGlobal(compiler, text, stat);
		}

		if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
			return false;

		{
			Symbol *memberHint = nullptr;
			if (objName == "this")
			{
				LocalVar *thisLocal = FindLocal(locals, "this");
				if (thisLocal)
					memberHint = FindMember(compiler, thisType.Size() ? thisType : thisLocal->typeName, memberName);
			}
			else
			{
				LocalVar *obj = FindLocal(locals, objName);
				if (obj)
					memberHint = FindMember(compiler, obj->typeName, memberName);
			}
			if (memberHint && !MemberIsPointer(compiler, lang, memberHint))
				ConvertRaxFromExpr(compiler, text, lang, locals, expr, memberHint->GetValueType());
		}

		return EmitMemberStoreFromRax(compiler, text, locals, objName, memberName,
			thisType.Size() ? thisType : g_stmtThisType);
	}

	// *ptr = expr
	if (line.Size() >= 4 && line[0].GetValue() == "*" && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=")
	{
		LocalVar *local = FindLocal(locals, line[1].GetValue());
		if (RejectBadDeref(compiler, local, line[1].GetValue()))
			return false;
		if (LocalPointeeIsConst(local))
			return RejectPointeeWrite(line[1].GetValue());

		if (LocalIsClassPointer(compiler, local))
		{
			ehs::Array<Token> rhs(&line[3], line.Size() - 3);
			return EmitClassAssign(compiler, text, lang, locals, line[1].GetValue(), rhs);
		}

		ehs::Array<Token> expr(&line[3], line.Size() - 3);
		if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
			return false;
		ConvertRaxFromExpr(compiler, text, lang, locals, expr, local->typeName);

		ehs::UInt_32 elem = PointeeSize(compiler, lang, local);
		if (EmitIsAArch64())
		{
			A64_EmitMovXnXm(text, 1, 0);
			if (local->isStatic)
			{
				Symbol *stat = FindGlobalVariable(compiler, local->staticName);
				if (!EmitLoadGlobalToRax(compiler, text, stat))
					return false;
			}
			else
				A64_EmitLoadLocalZx(text, local->offset, 8);
			A64_EmitStoreViaX0(text, elem ? elem : 8);
			return true;
		}
		if (elem >= 8)
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax
		}
		else
		{
			EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov ecx, eax
		}
		if (local->isStatic)
		{
			Symbol *stat = FindGlobalVariable(compiler, local->staticName);
			if (!EmitLoadGlobalToRax(compiler, text, stat))
				return false;
		}
		else
			EmitLoadLocalRax64(text, local->offset);
		if (elem == 1)
		{
			EmitU8(text, 0x88); EmitU8(text, 0x08); // mov [rax], cl
		}
		else if (elem == 2)
		{
			EmitU8(text, 0x66); EmitU8(text, 0x89); EmitU8(text, 0x08); // mov [rax], cx
		}
		else if (elem == 4)
		{
			EmitU8(text, 0x89); EmitU8(text, 0x08); // mov [rax], ecx
		}
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x08); // mov [rax], rcx
		}
		return true;
	}

	// items[index].field = expr  /  obj.member[index].field = expr
	{
		ehs::UInt_64 close = 0;
		if (ClassIndexAccessShape(line, close) && close + 4 < line.Size() &&
			(line[close + 1].GetValue() == "." || line[close + 1].GetValue() == "->") &&
			line[close + 2].GetType() == TokenT::IDENTIFIER && line[close + 3].GetValue() == "=")
		{
			ehs::Array<Token> rhs(&line[close + 4], line.Size() - close - 4);
			LocalVar *recv = FindLocal(locals, line[0].GetValue());
			if (LocalPointeeIsConst(recv))
				return RejectPointeeWrite(line[0].GetValue());
			if (!g_inConstructor && ClassReceiverIsConst(compiler, locals, line[0].GetValue()))
				return RejectConstWrite(line[0].GetValue());
			ehs::Array<Token> indexExpr(&line[0], close + 1);
			ehs::Str_8 objName;
			ehs::Str_8 className;
			if (!BindClassIndexExpr(compiler, text, lang, locals, indexExpr, objName, className))
				return false;
			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;
			ehs::Str_8 fieldType;
			if (ClassIndexFieldName(compiler, locals, ehs::Array<Token>(&line[0], close + 3), fieldType))
				ConvertRaxFromExpr(compiler, text, lang, locals, rhs, fieldType);
			return EmitMemberStoreFromRax(compiler, text, locals, objName, line[close + 2].GetValue(),
				g_stmtThisType);
		}
	}

	// this->member[index] = expr  /  obj.member[index] = expr
	ehs::UInt_64 close = 0;
	if (line.Size() >= 8 && line[0].GetType() == TokenT::IDENTIFIER &&
		(line[1].GetValue() == "." || line[1].GetValue() == "->") &&
		line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "[" &&
		FindCloseBracket(line, 3, close) && close + 2 < line.Size() && line[close + 1].GetValue() == "=")
	{
		ehs::Array<Token> rhs(&line[close + 2], line.Size() - close - 2);
		ehs::Array<Token> indexExpr(&line[4], close - 4);
		ehs::Str_8 ownerType = thisType;
		if (line[0].GetValue() != "this")
		{
			LocalVar *obj = FindLocal(locals, line[0].GetValue());
			if (obj)
				ownerType = obj->typeName;
		}
		Symbol *classMem = ownerType.Size() ? FindMember(compiler, ownerType, line[2].GetValue()) : nullptr;
		if (classMem && FindClassByName(compiler, classMem->GetValueType()))
		{
			if (!g_inConstructor && ClassReceiverIsConst(compiler, locals, line[0].GetValue()))
				return RejectConstWrite(line[0].GetValue());
			ehs::UInt_32 elem = 1;
			if (!EmitMemberIndexAddrToRax(compiler, text, lang, locals, line[0].GetValue(), line[2].GetValue(),
				indexExpr, thisType, elem))
				return false;
			return EmitClassElemAssign(compiler, text, lang, locals, classMem->GetValueType(), rhs);
		}
		if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
			return false;
		if (classMem && lang->GetPrimitive(classMem->GetValueType()))
			ConvertRaxFromExpr(compiler, text, lang, locals, rhs, classMem->GetValueType());
		if (!g_inConstructor && ClassReceiverIsConst(compiler, locals, line[0].GetValue()))
			return RejectConstWrite(line[0].GetValue());
		ehs::UInt_32 spill = AllocFrameSlots(1);
		if (!spill)
			return false;
		EmitStoreLocalFromRax(text, spill, 8);
		ehs::UInt_32 elem = 1;
		if (!EmitMemberIndexAddrToRax(compiler, text, lang, locals, line[0].GetValue(), line[2].GetValue(),
			indexExpr, thisType, elem))
			return false;
		if (EmitIsAArch64())
		{
			A64_EmitMovXnXm(text, 2, 0);
			A64_EmitLoadLocalZx(text, spill, 8);
			A64_EmitMovXnXm(text, 1, 0);
			A64_EmitMovXnXm(text, 0, 2);
			A64_EmitStoreViaX0(text, elem ? elem : 8);
			return true;
		}
		EmitU8(text, 0x50); /* push addr */
		EmitLoadLocalRax64(text, spill);
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, value */
		EmitU8(text, 0x58); /* pop rax */
		EmitStoreRcxAtRax(text, elem ? elem : 8);
		return true;
	}

	// obj[index] = expr via [] overload
	if (line.Size() >= 6 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "[")
	{
		ehs::UInt_64 close = 0;
		ehs::SInt_64 depth = 0;
		for (ehs::UInt_64 t = 1; t < line.Size(); ++t)
		{
			if (line[t].GetValue() == "[")
				++depth;
			else if (line[t].GetValue() == "]")
			{
				--depth;
				if (depth == 0)
				{
					close = t;
					break;
				}
			}
		}
		LocalVar *idxObj = FindLocal(locals, line[0].GetValue());
		if (close && close + 1 < line.Size() && line[close + 1].GetValue() == "=" && idxObj &&
			FindClassByName(compiler, idxObj->typeName) && !LocalIsClassArray(compiler, idxObj))
		{
			Symbol *method = ClassOperatorFor(compiler, lang, locals, idxObj->typeName, ehs::Str_8("[]"),
				ehs::Array<Token>(&line[2], close - 2));
			if (method)
			{
				ehs::Array<Token> rhs(&line[close + 2], line.Size() - close - 2);
				if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
					return false;
				ehs::UInt_32 valSpill = AllocFrameSlots(1);
				if (!valSpill)
					return false;
				EmitStoreLocalFromRax(text, valSpill, 8);
				if (!TryCompileIndexOverloadToRax(compiler, text, lang, locals, ehs::Array<Token>(&line[0], close + 1)))
					return false;
				ehs::Str_8 retType = method->GetValueType();
				FnRetInfo *info = FindFnRet(method->GetName());
				if (!info)
					info = FindFnRetMatch(method->GetName());
				bool retPtr = info && info->rets.Size() && (info->rets[0].pointer || info->rets[0].reference);
				if (!retPtr)
				{
					LangErr("[] assignment needs a pointer or reference return from operator[].");
					return false;
				}
				ehs::UInt_32 addrSpill = AllocFrameSlots(1);
				if (!addrSpill)
					return false;
				EmitStoreLocalFromRax(text, addrSpill, 8);
				EmitLoadLocalRax64(text, valSpill);
				ConvertRaxFromExpr(compiler, text, lang, locals, rhs, retType);
				ehs::UInt_8 elem = PrimitiveSize(lang, retType);
				if (!elem)
					elem = 8;
				if (EmitIsAArch64())
				{
					A64_EmitMovXnXm(text, 1, 0);
					A64_EmitLoadLocalZx(text, addrSpill, 8);
					A64_EmitStoreViaX0(text, elem);
				}
				else
				{
					EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1);
					EmitLoadLocalRax64(text, addrSpill);
					EmitStoreRcxAtRax(text, elem);
				}
				return true;
			}
		}
	}

	// name[index] = expr  (index may be a multi-token expression)
	if (line.Size() >= 6 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "[")
	{
		ehs::UInt_64 close = 0;
		ehs::SInt_64 depth = 0;
		for (ehs::UInt_64 t = 1; t < line.Size(); ++t)
		{
			if (line[t].GetValue() == "[")
				++depth;
			else if (line[t].GetValue() == "]")
			{
				--depth;
				if (depth == 0)
				{
					close = t;
					break;
				}
			}
		}
		if (close && close + 1 < line.Size() && line[close + 1].GetValue() == "=")
		{
			ehs::Array<Token> rhs(&line[close + 2], line.Size() - close - 2);
			LocalVar *local = FindLocal(locals, line[0].GetValue());
			if (LocalPointeeIsConst(local))
				return RejectPointeeWrite(line[0].GetValue());
			if (!local && g_stmtThisType.Size() &&
				MemberPointeeIsConst(compiler, g_stmtThisType, line[0].GetValue()))
				return RejectPointeeWrite(line[0].GetValue());
			if (LocalIsClassArray(compiler, local))
			{
				ehs::Array<Token> indexExpr(&line[2], close - 2);
				if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, line[0].GetValue(), indexExpr))
					return false;
				ehs::Str_8 elemClass = local->typeName;
				if (TypeNameIsArray(elemClass) && elemClass != "[]")
					elemClass = ehs::Str_8(&elemClass[0], elemClass.Size() - 2);
				return EmitClassElemAssign(compiler, text, lang, locals, elemClass, rhs);
			}
			if (!local && g_stmtThisType.Size())
			{
				Symbol *member = FindMember(compiler, g_stmtThisType, line[0].GetValue());
				if (member && FindClassByName(compiler, member->GetValueType()))
				{
					if (!g_inConstructor && g_thisConst)
						return RejectConstWrite(ehs::Str_8("this"));
					ehs::Array<Token> indexExpr(&line[2], close - 2);
					ehs::UInt_32 elem = 1;
					if (!EmitMemberIndexAddrToRax(compiler, text, lang, locals, ehs::Str_8("this"),
						line[0].GetValue(), indexExpr, thisType, elem))
						return false;
					return EmitClassElemAssign(compiler, text, lang, locals, member->GetValueType(), rhs);
				}
			}
			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;

			if (local && local->isPtr)
				ConvertRaxFromExpr(compiler, text, lang, locals, rhs, local->typeName);
			else if (local && TypeNameIsArray(local->typeName))
				ConvertRaxFromExpr(compiler, text, lang, locals, rhs, IndexedTypeName(local->typeName));
			if (local && LocalIsClassObject(compiler, local) &&
				FindClassPointerConversion(compiler, local->typeName))
			{
				ehs::UInt_32 spill = AllocFrameSlots(1);
				if (!spill)
					return false;
				EmitStoreLocalFromRax(text, spill, 8);
				ehs::Array<Token> indexExpr(&line[2], close - 2);
				ehs::UInt_32 convElem = 1;
				if (!EmitClassConvertedIndexAddrToRax(compiler, text, lang, locals, line[0].GetValue(),
					indexExpr, convElem))
					return false;
				if (EmitIsAArch64())
				{
					A64_EmitMovXnXm(text, 2, 0);
					A64_EmitLoadLocalZx(text, spill, 8);
					A64_EmitMovXnXm(text, 1, 0);
					A64_EmitMovXnXm(text, 0, 2);
					A64_EmitStoreViaX0(text, convElem ? convElem : 8);
					return true;
				}
				EmitU8(text, 0x50); /* push addr */
				EmitLoadLocalRax64(text, spill);
				EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); /* mov rcx, value */
				EmitU8(text, 0x58); /* pop rax */
				EmitStoreRcxAtRax(text, convElem ? convElem : 8);
				return true;
			}
			Symbol *gArr = local ? nullptr : FindGlobalVariable(compiler, line[0].GetValue());
			ehs::UInt_32 elem = 1;
			if (local)
			{
				elem = PointeeSize(compiler, lang, local);
				if (TypeNameIsArray(local->typeName))
					elem = ArrayElemBytes(compiler, lang, local->typeName);
				else if (!LocalIsPointerLike(local) && local->size >= 1 && !local->typeName.Size())
					elem = 1;
			}
			else if (!GlobalIsByteArray(gArr))
			{
				if (!g_inConstructor && g_thisConst)
					return RejectConstWrite(ehs::Str_8("this"));
				Symbol *member = thisType.Size() ? FindMember(compiler, thisType, line[0].GetValue()) : nullptr;
				if (member && lang->GetPrimitive(member->GetValueType()))
					ConvertRaxFromExpr(compiler, text, lang, locals, rhs, member->GetValueType());
				ehs::Array<Token> indexExpr(&line[2], close - 2);
				ehs::UInt_32 spill = AllocFrameSlots(1);
				if (!spill)
					return false;
				EmitStoreLocalFromRax(text, spill, 8);
				if (!EmitMemberIndexAddrToRax(compiler, text, lang, locals, ehs::Str_8("this"), line[0].GetValue(),
					indexExpr, thisType, elem))
					return false;
				if (EmitIsAArch64())
				{
					A64_EmitMovXnXm(text, 2, 0);
					A64_EmitLoadLocalZx(text, spill, 8);
					A64_EmitMovXnXm(text, 1, 0);
					A64_EmitMovXnXm(text, 0, 2);
					A64_EmitStoreViaX0(text, elem ? elem : 8);
					return true;
				}
				EmitU8(text, 0x50); /* push addr */
				EmitLoadLocalRax64(text, spill);
				EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1);
				EmitU8(text, 0x58); /* pop rax */
				EmitStoreRcxAtRax(text, elem ? elem : 8);
				return true;
			}
			else
				elem = ArrayElemSizeFromTypeName(lang, gArr->GetValueType());

			if (EmitIsAArch64())
			{
				EmitSubRspImm32(text, 16);
				EmitStoreRaxToRspDisp(text, 0);
				if (close == 3)
				{
					if (!EmitEffectiveAddressToRax(compiler, text, lang, locals, line[0].GetValue(), line[2]))
						return false;
				}
				else
				{
					ehs::Array<Token> indexExpr(&line[2], close - 2);
					if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, line[0].GetValue(), indexExpr))
						return false;
				}
				A64_EmitInsn(text, 0xF9400000u | (31u << 5) | 1u); /* ldr x1, [sp] */
				A64_EmitStoreViaX0(text, elem ? elem : 8);
				EmitAddRspImm32(text, 16);
				return true;
			}
			EmitU8(text, 0x50); // push value
			if (close == 3)
			{
				if (!EmitEffectiveAddressToRax(compiler, text, lang, locals, line[0].GetValue(), line[2]))
					return false;
			}
			else
			{
				ehs::Array<Token> indexExpr(&line[2], close - 2);
				if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, line[0].GetValue(), indexExpr))
					return false;
			}
			EmitU8(text, 0x59); // pop rcx
			if (elem == 1)
			{
				EmitU8(text, 0x88); EmitU8(text, 0x08);
			}
			else if (elem == 2)
			{
				EmitU8(text, 0x66); EmitU8(text, 0x89); EmitU8(text, 0x08);
			}
			else if (elem == 4)
			{
				EmitU8(text, 0x89); EmitU8(text, 0x08);
			}
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x08);
			}
			return true;
		}
	}

	// Assignment: name = expr / name = Call(...) (local or global VARIABLE)
	if (line.Size() >= 3 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "=")
	{
		LocalVar *classDst = FindLocal(locals, line[0].GetValue());
		if (classDst && classDst->isConst)
			return RejectConstWrite(classDst->name);
		if (classDst && (LocalIsClassObject(compiler, classDst) ||
			(classDst->isRef && FindClassByName(compiler, classDst->typeName))))
		{
			ehs::Array<Token> rhs(&line[2], line.Size() - 2);
			return EmitClassAssign(compiler, text, lang, locals, line[0].GetValue(), rhs);
		}
		if (!classDst && GlobalIsClassObject(compiler, FindGlobalVariable(compiler, line[0].GetValue())))
		{
			ehs::Array<Token> rhs(&line[2], line.Size() - 2);
			return EmitClassAssign(compiler, text, lang, locals, line[0].GetValue(), rhs);
		}

		auto storeRaxToTarget = [&]() -> bool
		{
			LocalVar *local = FindLocal(locals, line[0].GetValue());
			if (local)
			{
				if (local->isConst)
					return RejectConstWrite(local->name);
				if (local->isRef)
				{
					ehs::UInt_32 spill = AllocFrameSlots(1);
					if (!spill)
						return false;
					EmitStoreLocalFromRax(text, spill, 8);
					ehs::UInt_8 sz = PrimitiveSize(lang, local->typeName);
					if (!sz)
						sz = 8;
					if (EmitIsAArch64())
					{
						A64_EmitLoadLocalZx(text, spill, 8);
						A64_EmitMovXnXm(text, 1, 0); /* value in x1 */
						EmitLoadLocalRax64(text, local->offset); /* address in x0 */
						A64_EmitStoreViaX0(text, sz);
					}
					else
					{
						EmitLoadLocalRax64(text, local->offset);
						EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1);
						EmitLoadLocalRax64(text, spill);
						if (sz == 1)
						{
							EmitU8(text, 0x88); EmitU8(text, 0x01);
						}
						else if (sz == 2)
						{
							EmitU8(text, 0x66); EmitU8(text, 0x89); EmitU8(text, 0x01);
						}
						else if (sz == 4)
						{
							EmitU8(text, 0x89); EmitU8(text, 0x01);
						}
						else
						{
							EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x01);
						}
					}
					return true;
				}
				if (local->isStatic)
				{
					Symbol *stat = FindGlobalVariable(compiler, local->staticName);
					return EmitStoreRaxToGlobal(compiler, text, stat);
				}
				EmitStoreLocalFromRax(text, local->offset, (ehs::UInt_8)local->size);
				return true;
			}
			Symbol *global = FindGlobalVariable(compiler, line[0].GetValue());
			if (!global && g_stmtThisType.Size())
				global = FindStaticMember(compiler, g_stmtThisType, line[0].GetValue());
			if (global)
				return EmitStoreRaxToGlobal(compiler, text, global);
			if (g_stmtThisType.Size() && FindLocal(locals, ehs::Str_8("this")))
				return EmitMemberStoreFromRax(compiler, text, locals, ehs::Str_8("this"),
					line[0].GetValue(), g_stmtThisType);
			return false;
		};

		// RHS via expression compiler (literals, ops, Func(), Ns.Func(), ...).
		ehs::Array<Token> expr(&line[2], line.Size() - 2);
		{
			LocalVar *dstPtr = FindLocal(locals, line[0].GetValue());
			if (dstPtr && dstPtr->isPtr && !dstPtr->isRef &&
				!RejectConstAddress(compiler, locals, expr, dstPtr->pointeeConst))
				return false;
		}
		bool converted = false;
		{
			LocalVar *dstConv = FindLocal(locals, line[0].GetValue());
			if (dstConv && dstConv->typeName.Size() && dstConv->typeName != "[]")
			{
				if (!TryConvertExprTo(compiler, text, lang, locals, expr, dstConv->typeName, dstConv->isPtr,
					false, converted, dstConv->pointeeConst))
					return false;
			}
		}
		if (!converted && !CompileExpressionToRax(compiler, text, lang, locals, expr))
			return false;
		if (!converted)
		{
			LocalVar *dst = FindLocal(locals, line[0].GetValue());
			if (dst && !dst->isPtr && dst->typeName.Size() && dst->typeName != "[]")
				ConvertRaxFromExpr(compiler, text, lang, locals, expr, dst->typeName);
			else
			{
				Symbol *g = FindGlobalVariable(compiler, line[0].GetValue());
				if (g)
					ConvertRaxFromExpr(compiler, text, lang, locals, expr, g->GetValueType());
				PathType member;
				if (!dst && !g && PathTypeOf(compiler, lang, locals, ehs::Array<Token>(&line[0], 1), member) &&
					member.kind == PathKind::VALUE)
					ConvertRaxFromExpr(compiler, text, lang, locals, expr, member.typeName);
			}
		}
		if (storeRaxToTarget())
		{
			LocalVar *dstPtr = FindLocal(locals, line[0].GetValue());
			if (dstPtr && dstPtr->isPtr && !dstPtr->isRef)
				dstPtr->isArrayPtr = ExprKeepsArrayLength(compiler, locals, expr);
			return true;
		}
		return false;
	}

	// Compound assignment: n += x, *p += x, obj.m += x, *a += "..."
	{
		ehs::UInt_64 opAt = line.Size();
		ehs::SInt_64 depth = 0;
		for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
		{
			ehs::Str_8 v = line[i].GetValue();
			if (v == "(" || v == "[")
				++depth;
			else if (v == ")" || v == "]")
				--depth;
			else if (depth == 0 && IsCompoundAssignOp(v))
			{
				opAt = i;
				break;
			}
		}
		if (opAt > 0 && opAt + 1 < line.Size())
		{
			ehs::Str_8 op = line[opAt].GetValue();
			ehs::Array<Token> lhs(&line[0], opAt);
			ehs::Array<Token> rhs(&line[opAt + 1], line.Size() - opAt - 1);
			ehs::Str_8 recvName;
			ehs::Str_8 className;
			PathType pathType;
			if (GeneralPath(compiler, lang, locals, lhs, pathType) && pathType.kind == PathKind::VALUE &&
				FindClassByName(compiler, pathType.typeName))
			{
				if (pathType.isConst)
					return RejectConstWrite(PathText(lhs));
				return BindClassPrefixExpr(compiler, text, lang, locals, lhs, recvName, className) &&
					EmitClassCompoundAssign(compiler, text, lang, locals, recvName, className, rhs, op);
			}
			if (ClassCompoundReceiver(compiler, locals, lhs, recvName, className))
				return EmitClassCompoundAssign(compiler, text, lang, locals, recvName, className, rhs, op);
			if (ClassMemberPath(compiler, locals, lhs, className))
				return ClassMemberWriteAllowed(compiler, locals, lhs) &&
					BindClassMemberPath(compiler, text, lang, locals, lhs, recvName, className) &&
					EmitClassCompoundAssign(compiler, text, lang, locals, recvName, className, rhs, op);

			return CheckCompoundTarget(compiler, lang, locals, lhs, op) &&
				EmitValueCompoundAssign(compiler, text, lang, locals, stackSize, lhs, rhs, op, thisType);
		}
	}

	LangErr("Unknown statement.");
	return false;
}

void EmitStoreArgToLocal(Section *text, bool sysv, ehs::UInt_8 argReg, ehs::UInt_32 offset, ehs::UInt_32 size)
{
	if (EmitIsAArch64())
	{
		A64_EmitStoreArgToLocal(text, sysv, argReg, offset, size);
		return;
	}

	ehs::UInt_8 disp = (ehs::UInt_8)(-((ehs::SInt_32)offset));

	if (sysv)
	{
		if (size == 8)
		{
			if (argReg == 0) EmitStoreLocalRdi(text, offset);
			else if (argReg == 1) EmitStoreLocalRsi(text, offset);
			else if (argReg == 2) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x55); EmitU8(text, disp); }
			else if (argReg == 3) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
			else if (argReg == 4) { EmitU8(text, 0x4C); EmitU8(text, 0x89); EmitU8(text, 0x45); EmitU8(text, disp); }
			else if (argReg == 5) { EmitU8(text, 0x4C); EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
		}
		else if (size == 4 || size == 2)
		{
			if (size == 2)
				EmitU8(text, 0x66);
			if (argReg <= 3)
			{
				static const ehs::UInt_8 modrm[] = {0x7D, 0x75, 0x55, 0x4D};
				EmitU8(text, 0x89); EmitU8(text, modrm[argReg]); EmitU8(text, disp);
			}
			else if (argReg == 4) { EmitU8(text, 0x44); EmitU8(text, 0x89); EmitU8(text, 0x45); EmitU8(text, disp); }
			else if (argReg == 5) { EmitU8(text, 0x44); EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
		}
		else
		{
			if (argReg == 0) { EmitU8(text, 0x40); EmitU8(text, 0x88); EmitU8(text, 0x7D); EmitU8(text, disp); }
			else if (argReg == 1) { EmitU8(text, 0x40); EmitU8(text, 0x88); EmitU8(text, 0x75); EmitU8(text, disp); }
			else if (argReg == 2) { EmitU8(text, 0x88); EmitU8(text, 0x55); EmitU8(text, disp); }
			else if (argReg == 3) { EmitU8(text, 0x88); EmitU8(text, 0x4D); EmitU8(text, disp); }
			else if (argReg == 4) { EmitU8(text, 0x44); EmitU8(text, 0x88); EmitU8(text, 0x45); EmitU8(text, disp); }
			else if (argReg == 5) { EmitU8(text, 0x44); EmitU8(text, 0x88); EmitU8(text, 0x4D); EmitU8(text, disp); }
		}
		return;
	}

	// Win64: rcx, rdx, r8, r9
	if (size == 8)
	{
		if (argReg == 0) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
		else if (argReg == 1) { EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x55); EmitU8(text, disp); }
		else if (argReg == 2) { EmitU8(text, 0x4C); EmitU8(text, 0x89); EmitU8(text, 0x45); EmitU8(text, disp); }
		else { EmitU8(text, 0x4C); EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
	}
	else if (size == 4 || size == 2)
	{
		if (size == 2)
			EmitU8(text, 0x66);
		if (argReg == 0) { EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
		else if (argReg == 1) { EmitU8(text, 0x89); EmitU8(text, 0x55); EmitU8(text, disp); }
		else if (argReg == 2) { EmitU8(text, 0x44); EmitU8(text, 0x89); EmitU8(text, 0x45); EmitU8(text, disp); }
		else { EmitU8(text, 0x44); EmitU8(text, 0x89); EmitU8(text, 0x4D); EmitU8(text, disp); }
	}
	else
	{
		if (argReg == 0) { EmitU8(text, 0x88); EmitU8(text, 0x4D); EmitU8(text, disp); }
		else if (argReg == 1) { EmitU8(text, 0x88); EmitU8(text, 0x55); EmitU8(text, disp); }
		else if (argReg == 2) { EmitU8(text, 0x44); EmitU8(text, 0x88); EmitU8(text, 0x45); EmitU8(text, disp); }
		else { EmitU8(text, 0x44); EmitU8(text, 0x88); EmitU8(text, 0x4D); EmitU8(text, disp); }
	}
}

void BindFunctionParams(Compiler *compiler, const Language *lang, Symbol *symbol,
	const ehs::Vector<ehs::Array<Token>> &lines, ehs::Vector<LocalVar> &locals, ehs::UInt_32 &stackSize,
	Section *text)
{
	ehs::Array<Token> decl = lines[symbol->GetLine()];
	ehs::UInt_8 argReg = 0;
	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	ehs::UInt_8 maxRegArgs = MaxRegArgs(sysv);

	if (FnReturnsClass(compiler, symbol))
	{
		stackSize += 8;
		LocalVar ret;
		ret.name = ehs::Str_8("$ret");
		ret.typeName = symbol->GetValueType();
		ret.offset = stackSize;
		ret.size = 8;
		ret.isPtr = true;
		locals.Push((LocalVar &&)ret);
		g_fnClassRetOff = stackSize;
		EmitStoreArgToLocal(text, sysv, argReg, stackSize, 8);
		++argReg;
	}

	if (FunctionTakesThis(compiler, symbol))
	{
		ehs::Str_8 owner = (symbol->GetType() == SymbolType::CONSTRUCTOR ||
			symbol->GetType() == SymbolType::DESTRUCTOR)
			? CtorClassName(StripOverloadSuffix(symbol->GetName()))
			: ClassOwnerOf(compiler, symbol->GetName());
		stackSize += 8;
		locals.Push({"this", (ehs::Str_8 &&)owner, stackSize, 8});
		locals[locals.Size() - 1].isPtr = true;
		EmitStoreArgToLocal(text, sysv, argReg, stackSize, 8);
		++argReg;
	}

	ehs::UInt_64 open = 0, close = 0;
	for (ehs::UInt_64 i = 0; i < decl.Size(); ++i)
	{
		if (decl[i].GetValue() == "(") open = i;
		if (decl[i].GetValue() == ")") close = i;
	}

	if (close > open + 1)
	for (ehs::UInt_64 i = open + 1; i < close; ++i)
	{
		bool isMove = false;
		if (decl[i].GetType() == TokenT::KEYWORD && decl[i].GetValue() == "Mv")
		{
			isMove = true;
			++i;
			if (i >= close)
				break;
		}
		if (decl[i].GetType() != TokenT::TYPE && decl[i].GetType() != TokenT::IDENTIFIER)
			continue;

		bool paramConst = i > open + 1 && decl[i - 1].GetType() == TokenT::KEYWORD &&
			decl[i - 1].GetValue() == "Const";
		ehs::Str_8 typeName = decl[i].GetValue();
		bool isPtr = false;
		ehs::UInt_64 j = i + 1;
		if (j < close && decl[j].GetValue() == "*")
		{
			if (isMove)
				LangErr("Mv parameters are references. Write 'Mv " + typeName + " &name'.");
			isPtr = true;
			++j;
		}
		bool ptrBindingConst = false;
		if (isPtr && j < close && decl[j].GetType() == TokenT::KEYWORD && decl[j].GetValue() == "Const")
		{
			ptrBindingConst = true;
			++j;
		}
		bool isRef = false;
		if (j < close && decl[j].GetValue() == "&")
		{
			isRef = true;
			++j;
		}
		if (isMove && !isRef && !isPtr)
			LangErr("Mv parameters are references. Write 'Mv " + typeName + " &name'.");
		if (isRef)
			isPtr = true;

		if (j >= close || decl[j].GetType() != TokenT::IDENTIFIER)
			continue;

		ehs::Str_8 paramName = decl[j].GetValue();
		ehs::UInt_32 size = isPtr ? 8 : PrimitiveSize(lang, typeName);
		if (!isPtr && FindClassByName(compiler, typeName))
		{
			size = 8;
			isPtr = true;
		}
		stackSize += size;
		while (size > 1 && stackSize % (size > 8 ? 8 : size))
			++stackSize;

		/* Keep pointee type (UInt_64/Char_8/…) so *ptr stores use the right width.
		   size==8 makes LocalIsPointerLike; typeName "*" forced 1-byte PointeeSize. */
		{
			LocalVar pv;
			pv.name = paramName;
			pv.typeName = typeName;
			pv.offset = stackSize;
			pv.size = size;
			pv.isPtr = isPtr;
			pv.isRef = isRef;
			pv.isClassVal = isPtr && FindClassByName(compiler, typeName) &&
				((!isMove && !isRef && !(j > i + 1)) || isRef);
			pv.isConst = ptrBindingConst || (paramConst && (!isPtr || isRef || pv.isClassVal));
			pv.pointeeConst = paramConst && isPtr && !pv.isClassVal;
			locals.Push((LocalVar &&)pv);
		}
		if (argReg < maxRegArgs)
			EmitStoreArgToLocal(text, sysv, argReg, stackSize, size);
		else
		{
			/* SysV/AAPCS: [rbp/x29+16]…  Win64: past 32-byte shadow at [rbp+48]… */
			ehs::UInt_32 slot = (ehs::UInt_32)(argReg - maxRegArgs);
			ehs::UInt_32 home = 16 + slot * 8;
			if (!sysv && !EmitIsAArch64())
				home = 48 + slot * 8;
			EmitStoreStackArgToLocal(text, home, stackSize, size);
		}

		++argReg;
		i = j;
		if (i + 1 < close && decl[i + 1].GetValue() == "=")
		{
			ehs::SInt_64 depth = 0;
			i += 2;
			while (i < close)
			{
				const ehs::Str_8 &v = decl[i].GetValue();
				if (v == "(" || v == "[")
					++depth;
				else if (v == ")" || v == "]")
					--depth;
				else if (depth == 0 && decl[i].GetType() == TokenT::SEPARATOR && v == ",")
					break;
				++i;
			}
		}
	}

	if (g_fnCustomMulti && g_fnRetCount > MaxRetRegs())
	{
		stackSize += 8;
		g_fnHiddenRetOff = stackSize;
		if (argReg < maxRegArgs)
			EmitStoreArgToLocal(text, sysv, argReg, stackSize, 8);
		else
		{
			ehs::UInt_32 slot = (ehs::UInt_32)(argReg - maxRegArgs);
			ehs::UInt_32 home = 16 + slot * 8;
			if (!sysv && !EmitIsAArch64())
				home = 48 + slot * 8;
			EmitStoreStackArgToLocal(text, home, stackSize, 8);
		}
	}
}

ehs::Array<Token> ExtractCondTokens(const ehs::Array<Token> &line)
{
	ehs::Array<Token> cond;
	ehs::UInt_64 open = 0;
	bool haveOpen = false;
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
	{
		if (line[t].GetValue() == "(")
		{
			if (!haveOpen)
			{
				haveOpen = true;
				open = t;
				depth = 1;
				continue;
			}
			++depth;
		}
		else if (haveOpen && line[t].GetValue() == ")")
		{
			--depth;
			if (depth == 0)
			{
				if (t > open + 1)
					cond = ehs::Array<Token>(&line[open + 1], t - open - 1);
				return cond;
			}
		}
	}
	return cond;
}

bool LineHasOpenBraceAfter(const ehs::Array<Token> &line, ehs::UInt_64 from)
{
	for (ehs::UInt_64 t = from; t < line.Size(); ++t)
		if (line[t].GetType() == TokenT::ENCAPSULATOR && line[t].GetValue() == "{")
			return true;
	return false;
}

void CompileLinesInRange(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 rangeStart, ehs::UInt_64 rangeEnd,
	const ehs::Str_8 &thisType, bool emitDebug, ehs::UInt_32 debugFile, const ehs::Str_8 &fnName);

/* A token position. A branch can start after the closing brace of the one before it: } Else { */
struct BodyPos
{
	ehs::UInt_64 line;
	ehs::UInt_64 token;
};

/* First token after the condition of the If, ElIf, Else If, While, For or Switch that starts at from. */
static ehs::UInt_64 HeaderBodyToken(const ehs::Array<Token> &line, ehs::UInt_64 from)
{
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 t = from; t < line.Size(); ++t)
	{
		if (line[t].GetValue() == "(")
			++depth;
		else if (line[t].GetValue() == ")" && --depth == 0)
			return t + 1;
	}
	return line.Size();
}

static bool KeywordAt(const ehs::Array<Token> &line, ehs::UInt_64 at, const char *kw)
{
	return at < line.Size() && line[at].GetType() == TokenT::KEYWORD && line[at].GetValue() == kw;
}

static bool ElseIfAt(const ehs::Array<Token> &line, ehs::UInt_64 at)
{
	return KeywordAt(line, at, "ElIf") || (KeywordAt(line, at, "Else") && KeywordAt(line, at + 1, "If"));
}

static bool HashAt(const ehs::Array<Token> &line, ehs::UInt_64 at)
{
	return at < line.Size() && line[at].GetValue() == "#";
}

static bool HashKeywordAt(const ehs::Array<Token> &line, ehs::UInt_64 at, const char *kw)
{
	return HashAt(line, at) && KeywordAt(line, at + 1, kw);
}

static bool HashElseIfAt(const ehs::Array<Token> &line, ehs::UInt_64 at)
{
	return HashKeywordAt(line, at, "ElIf") ||
		(HashKeywordAt(line, at, "Else") && KeywordAt(line, at + 2, "If"));
}

static bool HashIfAt(const ehs::Array<Token> &line, ehs::UInt_64 at)
{
	return HashKeywordAt(line, at, "If");
}

/* Closing brace that matches the brace at open. */
static BodyPos MatchBrace(const ehs::Vector<ehs::Array<Token>> &lines, BodyPos open)
{
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = open.line; i < lines.Size(); ++i)
		for (ehs::UInt_64 t = i == open.line ? open.token : 0; t < lines[i].Size(); ++t)
		{
			if (BraceAt(lines[i], t, "{"))
				++depth;
			else if (BraceAt(lines[i], t, "}") && --depth == 0)
				return {i, t};
		}
	return {lines.Size(), 0};
}

/* Finds the opening brace of the body after token after of line header. */
static bool BodyOpenBrace(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 header, ehs::UInt_64 after,
	ehs::UInt_64 rangeEnd, BodyPos &open)
{
	open = {header, after};
	if (after >= lines[header].Size())
		open = {header + 1, 0};
	return open.line < rangeEnd && BraceAt(lines[open.line], open.token, "{");
}

/* Finds the Else, Else If or ElIf that follows a body which ends at end. */
static bool NextBranch(const ehs::Vector<ehs::Array<Token>> &lines, BodyPos end, ehs::UInt_64 rangeEnd, BodyPos &next)
{
	next = end;
	if (next.line < lines.Size() && next.token >= lines[next.line].Size())
	{
		next = {end.line + 1, 0};
		while (next.line < rangeEnd && !lines[next.line].Size())
			++next.line;
	}
	/* The line that closes this body can also close the enclosing range, so only a new line is limited. */
	if (next.line >= lines.Size() || (next.line != end.line && next.line >= rangeEnd))
		return false;
	return KeywordAt(lines[next.line], next.token, "ElIf") || KeywordAt(lines[next.line], next.token, "Else");
}

/* Finds the #ElIf, #Else If or #Else that follows a #If body which ends at end. */
static bool HashNextBranch(const ehs::Vector<ehs::Array<Token>> &lines, BodyPos end, ehs::UInt_64 rangeEnd, BodyPos &next)
{
	next = end;
	if (next.line < lines.Size() && next.token >= lines[next.line].Size())
	{
		next = {end.line + 1, 0};
		while (next.line < rangeEnd && !lines[next.line].Size())
			++next.line;
	}
	if (next.line >= lines.Size() || (next.line != end.line && next.line >= rangeEnd))
		return false;
	return HashKeywordAt(lines[next.line], next.token, "ElIf") || HashKeywordAt(lines[next.line], next.token, "Else");
}

static BodyPos StatementEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 at, ehs::UInt_64 rangeEnd);

/* Position after the last token of the body that follows token after of line header. */
static BodyPos BodyEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 header, ehs::UInt_64 after,
	ehs::UInt_64 rangeEnd)
{
	BodyPos open;
	if (BodyOpenBrace(lines, header, after, rangeEnd, open))
	{
		const BodyPos close = MatchBrace(lines, open);
		return {close.line, close.token + 1};
	}
	if (after < lines[header].Size() || header + 1 >= rangeEnd)
		return {header, lines[header].Size()};
	return StatementEnd(lines, header + 1, rangeEnd);
}

/* Position after the statement that starts at line at, with its nested bodies and Else branches. */
static BodyPos StatementEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 at, ehs::UInt_64 rangeEnd)
{
	const ehs::Array<Token> &line = lines[at];
	const bool isHashIf = HashIfAt(line, 0);
	const bool isIf = KeywordAt(line, 0, "If") || isHashIf;
	if (!isIf && !KeywordAt(line, 0, "While") && !KeywordAt(line, 0, "For") && !KeywordAt(line, 0, "Switch"))
		return {at, line.Size()};
	BodyPos end = BodyEnd(lines, at, HeaderBodyToken(line, 0), rangeEnd);
	BodyPos next;
	while (isIf && (isHashIf ? HashNextBranch(lines, end, rangeEnd, next) : NextBranch(lines, end, rangeEnd, next)))
	{
		const bool conditional = isHashIf ? HashElseIfAt(lines[next.line], next.token) :
			ElseIfAt(lines[next.line], next.token);
		const ehs::UInt_64 elseBody = isHashIf ? next.token + 2 : next.token + 1;
		end = BodyEnd(lines, next.line,
			conditional ? HeaderBodyToken(lines[next.line], next.token) : elseBody, rangeEnd);
		if (!conditional)
			break;
	}
	return end;
}

/* Compiles the body after token after of the header line: { ... }, a statement on the same line, or the
   statement on the next line. outEnd is the position after it. */
static bool CompileBodyAfter(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 headerLine, ehs::UInt_64 after,
	ehs::UInt_64 rangeEnd, BodyPos &outEnd, const ehs::Str_8 &thisType, bool emitDebug,
	ehs::UInt_32 debugFile, const ehs::Str_8 &fnName)
{
	SetErrorLine(headerLine);
	const ehs::Array<Token> &line = lines[headerLine];
	outEnd = {headerLine, line.Size()};
	if (after >= line.Size() && headerLine + 1 >= rangeEnd)
	{
		LangErr("Missing body in " + fnName + ".");
		g_fnCompileFailed = true;
		return false;
	}

	const ehs::UInt_64 scopeMark = locals.Size();
	bool ok = true;
	auto compilePart = [&](ehs::UInt_64 at, ehs::UInt_64 from, ehs::UInt_64 to)
	{
		if (from >= to)
			return;
		SetErrorLine(at);
		if (!CompileStatement(compiler, text, lang, locals, stackSize,
			ehs::Array<Token>(&lines[at][from], to - from), thisType))
		{
			LangErr("Failed to compile statement in " + fnName + ".");
			ok = false;
		}
	};

	PushDeferScope();
	outEnd = BodyEnd(lines, headerLine, after, rangeEnd);
	BodyPos open;
	if (BodyOpenBrace(lines, headerLine, after, rangeEnd, open))
	{
		const BodyPos close = {outEnd.line, outEnd.token - 1};
		if (close.line == open.line)
			compilePart(open.line, open.token + 1, close.token);
		else
		{
			/* Statements may share a line with either brace. */
			compilePart(open.line, open.token + 1, lines[open.line].Size());
			CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, open.line + 1, close.line, thisType,
				emitDebug, debugFile, fnName);
			if (close.line < lines.Size())
				compilePart(close.line, 0, close.token);
		}
	}
	else if (after < line.Size())
		compilePart(headerLine, after, line.Size());
	else
		CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, headerLine + 1, outEnd.line + 1, thisType,
			emitDebug, debugFile, fnName);
	if (!LeaveDeferScope(compiler, text, lang, locals, stackSize, thisType))
		ok = false;
	if (!EmitDestroyClassLocals(compiler, text, locals, scopeMark))
		ok = false;
	KeepDebugLocals(locals, scopeMark);
	while (locals.Size() > scopeMark)
		locals.Pop();
	if (!ok)
		g_fnCompileFailed = true;
	return ok;
}

bool CompileBracedOrSingle(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 headerLine, ehs::UInt_64 rangeEnd,
	ehs::UInt_64 &outConsumedEnd, const ehs::Str_8 &thisType, bool emitDebug, ehs::UInt_32 debugFile,
	const ehs::Str_8 &fnName)
{
	BodyPos end;
	const bool ok = CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, headerLine,
		HeaderBodyToken(lines[headerLine], 0), rangeEnd, end, thisType, emitDebug, debugFile, fnName);
	outConsumedEnd = end.line;
	return ok;
}

void SplitForClauses(const ehs::Array<Token> &line, ehs::Array<Token> &init, ehs::Array<Token> &cond,
	ehs::Array<Token> &step)
{
	ehs::UInt_64 open = 0, close = 0;
	ehs::SInt_64 depth = 0;
	bool have = false;
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
	{
		if (line[t].GetValue() == "(")
		{
			if (!have)
			{
				have = true;
				open = t;
				depth = 1;
				continue;
			}
			++depth;
		}
		else if (have && line[t].GetValue() == ")")
		{
			--depth;
			if (depth == 0)
			{
				close = t;
				break;
			}
		}
	}
	if (!have || close <= open + 1)
		return;

	ehs::UInt_64 c1 = 0, c2 = 0;
	ehs::UInt_64 seps = 0;
	for (ehs::UInt_64 t = open + 1; t < close; ++t)
	{
		/* ';' may be SEPARATOR (inside parens) or EOL if paren-depth tracking failed. */
		ehs::Str_8 v = line[t].GetValue();
		bool isSemi = (v == ";");
		if (!isSemi)
			continue;
		if (seps == 0)
			c1 = t;
		else if (seps == 1)
			c2 = t;
		++seps;
	}
	if (seps < 2)
		return;
	if (c1 > open + 1)
		init = ehs::Array<Token>(&line[open + 1], c1 - open - 1);
	if (c2 > c1 + 1)
		cond = ehs::Array<Token>(&line[c1 + 1], c2 - c1 - 1);
	if (close > c2 + 1)
		step = ehs::Array<Token>(&line[c2 + 1], close - c2 - 1);
}

void EmitDebugLine(Compiler *compiler, Section *text, bool emitDebug, ehs::UInt_32 debugFile, ehs::UInt_64 lineIndex)
{
	if (!emitDebug || !compiler || !text)
		return;
	ehs::UInt_32 fi = debugFile;
	ehs::UInt_32 ol = (ehs::UInt_32)(lineIndex + 1);
	compiler->GetDebugInfo().ResolveConcatLine(ol, fi, ol);
	compiler->GetDebugInfo().AddLine(text->Size(), fi, ol);
}

bool EvalSwitchCaseValue(Compiler *compiler, const ehs::Array<Token> &toks, ehs::UInt_64 &outVal)
{
	if (toks.Size() == 1 && toks[0].GetType() == TokenT::BOOLEAN)
	{
		outVal = toks[0].GetValue() == "True" ? 1 : 0;
		return true;
	}
	ehs::SInt_64 value = 0;
	if (!EvalConstTokens(compiler, nullptr, toks, 0, toks.Size(), value))
		return false;
	outVal = (ehs::UInt_64)value;
	return true;
}

ehs::UInt_64 FindSwitchColon(const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 1; i < line.Size(); ++i)
	{
		if (line[i].GetValue() == ":")
			return i;
	}
	return line.Size();
}

bool CompileSwitch(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 headerLine, ehs::UInt_64 rangeEnd,
	ehs::UInt_64 &outConsumedEnd, const ehs::Str_8 &thisType, bool emitDebug, ehs::UInt_32 debugFile,
	const ehs::Str_8 &fnName)
{
	const ehs::Array<Token> &line = lines[headerLine];
	ehs::Array<Token> cond = QualifyFields(compiler, locals, ExtractCondTokens(line), thisType);
	if (!cond.Size())
	{
		LangErr("Switch needs a condition in parentheses.");
		return false;
	}

	ehs::UInt_64 close = 0;
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		if (line[t].GetType() == TokenT::ENCAPSULATOR && line[t].GetValue() == ")")
			close = t;

	bool opensBrace = LineHasOpenBraceAfter(line, close + 1);
	ehs::UInt_64 blockStart = headerLine;
	if (!opensBrace && headerLine + 1 < rangeEnd && lines[headerLine + 1].Size() == 1 &&
		lines[headerLine + 1][0].GetType() == TokenT::ENCAPSULATOR && lines[headerLine + 1][0].GetValue() == "{")
	{
		opensBrace = true;
		blockStart = headerLine + 1;
	}
	if (!opensBrace)
	{
		LangErr("Switch needs a braced body.");
		return false;
	}

	ehs::UInt_64 blockEnd = FindBodyEnd(lines, blockStart);
	SwitchContext sw;
	sw.seq = ++g_controlSeq;
	ehs::SInt_64 depth = 0;
	bool sawArm = false;
	for (ehs::UInt_64 bi = blockStart + 1; bi < blockEnd; ++bi)
	{
		const ehs::Array<Token> &bl = lines[bi];
		ehs::SInt_64 lineDepth = depth;
		for (ehs::UInt_64 t = 0; t < bl.Size(); ++t)
		{
			if (bl[t].GetType() != TokenT::ENCAPSULATOR)
				continue;
			if (bl[t].GetValue() == "{")
				++depth;
			else if (bl[t].GetValue() == "}")
				--depth;
		}
		if (!bl.Size() || (bl.Size() == 1 && bl[0].GetType() == TokenT::ENCAPSULATOR))
			continue;
		if (bl[0].GetType() != TokenT::KEYWORD)
		{
			if (lineDepth == 0 && !sawArm)
			{
				LangErr("Switch statements must follow a Case or Default.");
				return false;
			}
			continue;
		}
		const ehs::Str_8 &bkw = bl[0].GetValue();
		if (bkw != "Case" && bkw != "Default")
		{
			if (lineDepth == 0 && !sawArm)
			{
				LangErr("Switch statements must follow a Case or Default.");
				return false;
			}
			continue;
		}
		if (lineDepth != 0)
		{
			LangErr(bkw + " must appear in the Switch body.");
			return false;
		}
		ehs::UInt_64 colon = FindSwitchColon(bl);
		if (colon >= bl.Size())
		{
			LangErr(bkw + " needs ':'.");
			return false;
		}
		SwitchArm arm;
		arm.line = bi;
		arm.isDefault = bkw == "Default";
		if (arm.isDefault)
		{
			if (colon != 1)
			{
				LangErr("Default does not take a value.");
				return false;
			}
			if (sw.hasDefault)
			{
				LangErr("Switch already has a Default.");
				return false;
			}
			sw.hasDefault = true;
		}
		else
		{
			if (colon < 2)
			{
				LangErr("Case needs a constant value.");
				return false;
			}
			ehs::Array<Token> valueToks(&bl[1], colon - 1);
			if (!EvalSwitchCaseValue(compiler, valueToks, arm.value))
			{
				LangErr("Case needs a constant integer, character, or enum value.");
				return false;
			}
			for (ehs::UInt_64 ai = 0; ai < sw.arms.Size(); ++ai)
			{
				if (!sw.arms[ai].isDefault && sw.arms[ai].value == arm.value)
				{
					LangErr("Duplicate Case value.");
					return false;
				}
			}
		}
		sw.arms.Push((SwitchArm &&)arm);
		sawArm = true;
	}

	if (!CompileExpressionToRax(compiler, text, lang, locals, cond))
	{
		LangErr("Failed to compile Switch condition in " + fnName + ".");
		return false;
	}
	EmitSignExtendRax(text, InferExprVal(compiler, lang, locals, cond));

	stackSize += 8;
	while (stackSize % 8)
		++stackSize;
	ehs::Str_8 tempName = ehs::Str_8("$switch") + ehs::Str_8::FromNum(sw.seq);
	locals.Push({tempName, ehs::Str_8("UInt_64"), stackSize, 8});
	EmitStoreLocalFromRax(text, stackSize, 8);
	ehs::UInt_32 tempOff = stackSize;

	for (ehs::UInt_64 ai = 0; ai < sw.arms.Size(); ++ai)
	{
		if (sw.arms[ai].isDefault)
			continue;
		EmitLoadLocalRax64(text, tempOff);
		EmitCmpRaxImm64(text, sw.arms[ai].value);
		sw.arms[ai].jePatch = text->Size();
		EmitJeRel32(text, 0);
	}
	sw.defaultJmp = text->Size();
	EmitJmpRel32(text, 0);

	SwitchContext *prev = g_activeSwitch;
	g_activeSwitch = &sw;
	ehs::UInt_64 scopeMark = locals.Size();
	sw.scopeMark = scopeMark;
	sw.deferKeep = g_defers.Size();
	PushDeferScope();
	CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, blockStart + 1, blockEnd, thisType,
		emitDebug, debugFile, fnName);
	if (!LeaveDeferScope(compiler, text, lang, locals, stackSize, thisType))
		g_fnCompileFailed = true;
	if (!EmitDestroyClassLocals(compiler, text, locals, scopeMark))
		g_fnCompileFailed = true;
	KeepDebugLocals(locals, scopeMark);
	while (locals.Size() > scopeMark)
		locals.Pop();
	if (locals.Size() && locals[locals.Size() - 1].name == tempName)
		locals.Pop();

	ehs::UInt_64 endAt = text->Size();
	if (sw.hasDefault)
	{
		ehs::UInt_64 defaultAt = endAt;
		for (ehs::UInt_64 ai = 0; ai < sw.arms.Size(); ++ai)
		{
			if (sw.arms[ai].isDefault)
			{
				/* Body compile records the Default address in jePatch. */
				defaultAt = sw.arms[ai].jePatch;
				break;
			}
		}
		PatchJmpRel(text, sw.defaultJmp, defaultAt);
	}
	else
		PatchJmpRel(text, sw.defaultJmp, endAt);

	for (ehs::UInt_64 bi = 0; bi < sw.breaks.Size(); ++bi)
		PatchJmpRel(text, sw.breaks[bi], endAt);

	g_activeSwitch = prev;
	outConsumedEnd = blockEnd;
	return true;
}

void CompileLinesInRange(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 rangeStart, ehs::UInt_64 rangeEnd,
	const ehs::Str_8 &thisType, bool emitDebug, ehs::UInt_32 debugFile, const ehs::Str_8 &fnName)
{
	for (ehs::UInt_64 i = rangeStart; i < rangeEnd; ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> &line = lines[i];
		if (!line.Size())
			continue;
		if (BraceAt(line, 0, "{"))
		{
			/* A block on its own has its own scope. */
			BodyPos end;
			if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, i, 0, rangeEnd, end, thisType,
				emitDebug, debugFile, fnName))
				g_fnCompileFailed = true;
			i = end.line;
			continue;
		}
		if (line.Size() == 1 && line[0].GetType() == TokenT::ENCAPSULATOR)
			continue;
		if (g_inConstructor && g_hasParentCtorLine && i == g_parentCtorLine)
			continue;

		if (line[0].GetValue() == "#")
		{
			const BodyPos chain = StatementEnd(lines, i, rangeEnd);
			if (!HashIfAt(line, 0))
			{
				if (HashKeywordAt(line, 0, "ElIf"))
					LangErr("#ElIf without #If.");
				else if (HashKeywordAt(line, 0, "Else"))
					LangErr("#Else without #If.");
				else
					LangErr("Unknown directive.");
				g_fnCompileFailed = true;
				i = chain.line;
				continue;
			}

			EmitDebugLine(compiler, text, emitDebug, debugFile, i);
			bool taken = false;
			ehs::Array<Token> cond = ExtractCondTokens(line);
			ehs::SInt_64 value = 0;
			if (!cond.Size() || !EvalCompileTime(compiler, lang, &locals, cond, value))
			{
				LangErr("#If needs a compile-time condition.");
				g_fnCompileFailed = true;
				i = chain.line;
				continue;
			}

			BodyPos end;
			if (value)
			{
				if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, i, HeaderBodyToken(line, 0),
					rangeEnd, end, thisType, emitDebug, debugFile, fnName))
					g_fnCompileFailed = true;
				taken = true;
			}
			else
				end = BodyEnd(lines, i, HeaderBodyToken(line, 0), rangeEnd);

			BodyPos next;
			while (HashNextBranch(lines, end, rangeEnd, next))
			{
				const ehs::Array<Token> &nline = lines[next.line];
				const bool conditional = HashElseIfAt(nline, next.token);
				const ehs::UInt_64 after = conditional ? HeaderBodyToken(nline, next.token) : next.token + 2;
				if (taken)
				{
					end = BodyEnd(lines, next.line, after, rangeEnd);
					if (!conditional)
						break;
					continue;
				}
				if (!conditional)
				{
					EmitDebugLine(compiler, text, emitDebug, debugFile, next.line);
					if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, next.line, after, rangeEnd,
						end, thisType, emitDebug, debugFile, fnName))
						g_fnCompileFailed = true;
					taken = true;
					break;
				}
				SetErrorLine(next.line);
				ehs::Array<Token> econd = ExtractCondTokens(
					ehs::Array<Token>(&nline[next.token], nline.Size() - next.token));
				ehs::SInt_64 evalue = 0;
				if (!econd.Size() || !EvalCompileTime(compiler, lang, &locals, econd, evalue))
				{
					LangErr("#If needs a compile-time condition.");
					g_fnCompileFailed = true;
					end = BodyEnd(lines, next.line, after, rangeEnd);
					continue;
				}
				if (evalue)
				{
					EmitDebugLine(compiler, text, emitDebug, debugFile, next.line);
					if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, next.line, after, rangeEnd,
						end, thisType, emitDebug, debugFile, fnName))
						g_fnCompileFailed = true;
					taken = true;
				}
				else
					end = BodyEnd(lines, next.line, after, rangeEnd);
			}
			i = chain.line;
			continue;
		}

		if (line[0].GetType() == TokenT::KEYWORD)
		{
			const ehs::Str_8 &kw = line[0].GetValue();
			if (kw == "Case" || kw == "Default")
			{
				if (!g_activeSwitch)
				{
					LangErr(kw + " outside of Switch.");
					g_fnCompileFailed = true;
					continue;
				}
				ehs::UInt_64 colon = FindSwitchColon(line);
				if (colon >= line.Size())
				{
					LangErr(kw + " needs ':'.");
					g_fnCompileFailed = true;
					continue;
				}
				bool found = false;
				for (ehs::UInt_64 ai = 0; ai < g_activeSwitch->arms.Size(); ++ai)
				{
					if (g_activeSwitch->arms[ai].line != i)
						continue;
					found = true;
					if (g_activeSwitch->arms[ai].isDefault)
						g_activeSwitch->arms[ai].jePatch = text->Size();
					else
						PatchCondBrRel(text, g_activeSwitch->arms[ai].jePatch, text->Size());
					break;
				}
				if (!found)
				{
					LangErr(kw + " must appear in the Switch body.");
					g_fnCompileFailed = true;
					continue;
				}
				if (BraceAt(line, colon + 1, "{"))
				{
					BodyPos end;
					if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, i, colon + 1, rangeEnd, end,
						thisType, emitDebug, debugFile, fnName))
						g_fnCompileFailed = true;
					i = end.line;
				}
				else if (colon + 1 < line.Size())
				{
					ehs::Array<Token> rest(&line[colon + 1], line.Size() - colon - 1);
					if (!CompileStatement(compiler, text, lang, locals, stackSize, rest, thisType))
					{
						LangErr("Failed to compile statement in " + fnName + ".");
						g_fnCompileFailed = true;
					}
				}
				continue;
			}
			if (kw == "Switch")
			{
				EmitDebugLine(compiler, text, emitDebug, debugFile, i);
				ehs::UInt_64 consumed = i;
				if (!CompileSwitch(compiler, text, lang, locals, stackSize, lines, i, rangeEnd, consumed, thisType,
					emitDebug, debugFile, fnName))
					g_fnCompileFailed = true;
				i = consumed;
				continue;
			}
			if (kw == "If")
			{
				EmitDebugLine(compiler, text, emitDebug, debugFile, i);
				ehs::Array<Token> cond = ExtractCondTokens(line);
				ehs::UInt_64 jzAt = 0;
				if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
				{
					LangErr("Failed to compile if-condition in " + fnName + ".");
					g_fnCompileFailed = true;
					continue;
				}

				BodyPos end;
				if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, i, HeaderBodyToken(line, 0),
					rangeEnd, end, thisType, emitDebug, debugFile, fnName))
					g_fnCompileFailed = true;

				ehs::Vector<ehs::UInt_64> endJmps;
				ehs::UInt_64 endJmp = text->Size();
				EmitJmpRel32(text, 0);
				endJmps.Push(endJmp);
				PatchCondBrRel(text, jzAt, text->Size());

				BodyPos next;
				while (NextBranch(lines, end, rangeEnd, next))
				{
					const ehs::Array<Token> &nline = lines[next.line];
					EmitDebugLine(compiler, text, emitDebug, debugFile, next.line);
					if (!ElseIfAt(nline, next.token))
					{
						if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, next.line,
							next.token + 1, rangeEnd, end, thisType, emitDebug, debugFile, fnName))
							g_fnCompileFailed = true;
						break;
					}
					const ehs::UInt_64 after = HeaderBodyToken(nline, next.token);
					ehs::Array<Token> econd = ExtractCondTokens(
						ehs::Array<Token>(&nline[next.token], after - next.token));
					ehs::UInt_64 ejz = 0;
					SetErrorLine(next.line);
					if (!EmitBranchIfFalse(compiler, text, lang, locals, econd, ejz))
					{
						LangErr("Failed to compile if-condition in " + fnName + ".");
						g_fnCompileFailed = true;
						end = BodyEnd(lines, next.line, after, rangeEnd);
						continue;
					}
					if (!CompileBodyAfter(compiler, text, lang, locals, stackSize, lines, next.line, after, rangeEnd,
						end, thisType, emitDebug, debugFile, fnName))
						g_fnCompileFailed = true;
					ehs::UInt_64 ej = text->Size();
					EmitJmpRel32(text, 0);
					endJmps.Push(ej);
					PatchCondBrRel(text, ejz, text->Size());
				}

				ehs::UInt_64 endAt = text->Size();
				for (ehs::UInt_64 j = 0; j < endJmps.Size(); ++j)
					PatchJmpRel(text, endJmps[j], endAt);
				i = end.line;
				continue;
			}

			if (kw == "While")
			{
				ehs::Array<Token> cond = ExtractCondTokens(line);
				LoopContext loopCtx;
				loopCtx.scopeMark = locals.Size();
				loopCtx.deferKeep = g_defers.Size();
				loopCtx.seq = ++g_controlSeq;
				LoopContext *prev = g_activeLoop;
				g_activeLoop = &loopCtx;
				EmitDebugLine(compiler, text, emitDebug, debugFile, i);
				ehs::UInt_64 loopTop = text->Size();
				ehs::UInt_64 jzAt = 0;
				if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
				{
					g_activeLoop = prev;
					LangErr("Failed to compile while-condition in " + fnName + ".");
					g_fnCompileFailed = true;
					continue;
				}
				ehs::UInt_64 consumed = i;
				if (!CompileBracedOrSingle(compiler, text, lang, locals, stackSize, lines, i, rangeEnd, consumed,
					thisType, emitDebug, debugFile, fnName))
					g_fnCompileFailed = true;
				ehs::UInt_64 contAt = text->Size();
				ehs::UInt_64 backAt = text->Size();
				EmitJmpRel32(text, 0);
				PatchJmpRel(text, backAt, loopTop);
				ehs::UInt_64 breakAt = text->Size();
				PatchCondBrRel(text, jzAt, breakAt);
				for (ehs::UInt_64 bi = 0; bi < loopCtx.breaks.Size(); ++bi)
					PatchJmpRel(text, loopCtx.breaks[bi], breakAt);
				for (ehs::UInt_64 ci = 0; ci < loopCtx.continues.Size(); ++ci)
					PatchJmpRel(text, loopCtx.continues[ci], contAt);
				g_activeLoop = prev;
				i = consumed;
				continue;
			}

			if (kw == "For")
			{
				ehs::UInt_64 colonAt = 0;
				ehs::UInt_64 openAt = 0, closeAt = 0;
				for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
				{
					if (line[t].GetValue() == "(" && !openAt)
						openAt = t;
					if (line[t].GetValue() == ")")
						closeAt = t;
					if (line[t].GetValue() == ":")
						colonAt = t;
					if (openAt && t + 1 == HeaderBodyToken(line, 0))
						break;
				}
				if (colonAt && openAt && closeAt > colonAt && colonAt > openAt + 1)
				{
					ehs::Str_8 elemType;
					ehs::Str_8 elemName;
					if (line[openAt + 1].GetType() == TokenT::TYPE && line[openAt + 2].GetType() == TokenT::IDENTIFIER)
					{
						elemType = line[openAt + 1].GetValue();
						elemName = line[openAt + 2].GetValue();
					}
					else if (line[openAt + 1].GetType() == TokenT::IDENTIFIER)
						elemName = line[openAt + 1].GetValue();
					ehs::Array<Token> range = QualifyFields(compiler, locals,
						ehs::Array<Token>(&line[colonAt + 1], closeAt - colonAt - 1), thisType);
					ehs::UInt_64 fieldCount = 0;
					PathType fieldPath;
					const bool globalRange = range.Size() == 1 && !FindLocal(locals, range[0].GetValue()) &&
						PathTypeOf(compiler, lang, locals, range, fieldPath);
					if ((globalRange || GeneralPath(compiler, lang, locals, range, fieldPath)) &&
						fieldPath.kind == PathKind::ARRAY)
					{
						LocalVar base;
						base.name = ehs::Str_8("$rfa") + ehs::Str_8::FromNum(++g_controlSeq);
						base.typeName = fieldPath.typeName;
						base.offset = AllocFrameSlots(1);
						base.size = 8;
						base.isPtr = true;
						base.pointeeConst = fieldPath.isConst;
						if (!base.offset || !EmitPathBase(compiler, text, lang, locals, range))
						{
							g_fnCompileFailed = true;
							continue;
						}
						EmitStoreLocalFromRax(text, base.offset, 8);
						fieldCount = fieldPath.count;
						range = ehs::Array<Token>();
						range.Push(Token(TokenT::IDENTIFIER, base.name));
						locals.Push((LocalVar &&)base);
					}
					if (!elemName.Size() || range.Size() != 1 || range[0].GetType() != TokenT::IDENTIFIER)
					{
						LangErr("Range-for needs For (Type name : array).");
						g_fnCompileFailed = true;
						continue;
					}
					LocalVar *arr = FindLocal(locals, range[0].GetValue());
					bool stackArray = arr && TypeNameIsArray(arr->typeName);
					bool heapArray = arr && arr->isArrayPtr;
					if (!stackArray && !heapArray && !fieldCount)
					{
						LangErr("Range-for needs an array.");
						g_fnCompileFailed = true;
						continue;
					}
					ehs::UInt_32 elemBytes = 1;
					if (stackArray)
						elemBytes = ArrayElemBytes(compiler, lang, arr->typeName);
					else if (FindClassByName(compiler, arr->typeName))
						elemBytes = TypeAllocSize(compiler, lang, arr->typeName);
					else
						elemBytes = PrimitiveSize(lang, arr->typeName);
					if (!elemBytes)
						elemBytes = 1;
					ehs::UInt_32 stackCount = stackArray ? (arr->size / elemBytes) : 0;
					if (!elemType.Size())
					{
						if (stackArray)
						{
							if (arr->typeName == "[]")
								elemType = ehs::Str_8("UInt_8");
							else
								elemType = ehs::Str_8(&arr->typeName[0], arr->typeName.Size() - 2);
						}
						else
							elemType = arr->typeName;
					}
					ehs::Str_8 idxName = ehs::Str_8("$rf") + ehs::Str_8::FromNum(++g_controlSeq);
					stackSize += 8;
					locals.Push({idxName, ehs::Str_8("UInt_64"), stackSize, 8});
					EmitStoreLocalImm(text, stackSize, 8, 0);
					ehs::UInt_32 idxOff = stackSize;
					stackSize += 8;
					ehs::Str_8 countName = ehs::Str_8("$rfn") + ehs::Str_8::FromNum(g_controlSeq);
					locals.Push({countName, ehs::Str_8("UInt_64"), stackSize, 8});
					ehs::UInt_32 countOff = stackSize;
					if (stackArray)
						EmitStoreLocalImm(text, countOff, 8, stackCount);
					else if (fieldCount)
						EmitStoreLocalImm(text, countOff, 8, fieldCount);
					else
					{
						if (!EmitArrayLengthToRax(compiler, lang, text, locals, range[0].GetValue()))
						{
							g_fnCompileFailed = true;
							continue;
						}
						EmitStoreLocalFromRax(text, countOff, 8);
					}
					bool classElem = FindClassByName(compiler, elemType) != nullptr;
					if (classElem)
					{
						stackSize += 8;
						LocalVar ev;
						ev.name = elemName;
						ev.typeName = elemType;
						ev.offset = stackSize;
						ev.size = 8;
						ev.isPtr = true;
						ev.pointeeConst = fieldCount && fieldPath.isConst;
						locals.Push((LocalVar &&)ev);
					}
					else
					{
						ehs::UInt_8 psz = PrimitiveSize(lang, elemType);
						if (!psz)
							psz = 8;
						stackSize += psz;
						while (psz > 1 && stackSize % psz)
							++stackSize;
						locals.Push({elemName, elemType, stackSize, psz});
					}
					LoopContext loopCtx;
					loopCtx.scopeMark = locals.Size();
					loopCtx.deferKeep = g_defers.Size();
					loopCtx.seq = ++g_controlSeq;
					LoopContext *prev = g_activeLoop;
					g_activeLoop = &loopCtx;
					ehs::UInt_64 loopTop = text->Size();
					EmitLoadLocalRax64(text, idxOff);
					if (EmitIsAArch64())
						A64_EmitCmpX0Local(text, countOff, 8);
					else
					{
						EmitU8(text, 0x48); EmitU8(text, 0x3B);
						EmitRbpDisp(text, 0, countOff);
					}
					ehs::UInt_64 jzAt = text->Size();
					if (EmitIsAArch64())
						A64_EmitBCond(text, 0x2, 0);
					else
					{
						EmitU8(text, 0x0F); EmitU8(text, 0x83); EmitU32(text, 0);
					}
					ehs::Array<Token> indexExpr;
					indexExpr.Push(Token(TokenT::IDENTIFIER, idxName));
					if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, range[0].GetValue(), indexExpr))
					{
						g_activeLoop = prev;
						g_fnCompileFailed = true;
						continue;
					}
					LocalVar *elemLocal = FindLocal(locals, elemName);
					if (classElem)
						EmitStoreLocalFromRax(text, elemLocal->offset, 8);
					else
					{
						ehs::UInt_8 psz = (ehs::UInt_8)elemLocal->size;
						if (EmitIsAArch64())
							A64_EmitLoadDerefX0(text, psz);
						else if (psz == 1)
						{
							EmitU8(text, 0x0F); EmitU8(text, 0xB6); EmitU8(text, 0x00);
						}
						else if (psz == 2)
						{
							EmitU8(text, 0x0F); EmitU8(text, 0xB7); EmitU8(text, 0x00);
						}
						else if (psz == 4)
						{
							EmitU8(text, 0x8B); EmitU8(text, 0x00);
						}
						else
						{
							EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00);
						}
						EmitStoreLocalFromRax(text, elemLocal->offset, psz);
					}
					ehs::UInt_64 consumed = i;
					CompileBracedOrSingle(compiler, text, lang, locals, stackSize, lines, i, rangeEnd, consumed,
						thisType, emitDebug, debugFile, fnName);
					ehs::UInt_64 contAt = text->Size();
					EmitLoadLocalRax64(text, idxOff);
					if (EmitIsAArch64())
						A64_EmitAddW0Imm32(text, 1);
					else
					{
						EmitU8(text, 0x48); EmitU8(text, 0x83); EmitU8(text, 0xC0); EmitU8(text, 1);
					}
					EmitStoreLocalFromRax(text, idxOff, 8);
					ehs::UInt_64 backAt = text->Size();
					EmitJmpRel32(text, 0);
					PatchJmpRel(text, backAt, loopTop);
					ehs::UInt_64 breakAt = text->Size();
					PatchCondBrRel(text, jzAt, breakAt);
					for (ehs::UInt_64 bi = 0; bi < loopCtx.breaks.Size(); ++bi)
						PatchJmpRel(text, loopCtx.breaks[bi], breakAt);
					for (ehs::UInt_64 ci = 0; ci < loopCtx.continues.Size(); ++ci)
						PatchJmpRel(text, loopCtx.continues[ci], contAt);
					g_activeLoop = prev;
					i = consumed;
					continue;
				}

				ehs::Array<Token> init, cond, step;
				SplitForClauses(line, init, cond, step);
				if (init.Size())
				{
					if (!CompileStatement(compiler, text, lang, locals, stackSize, init, thisType))
					{
						LangErr("Failed to compile the For initializer in " + fnName + ".");
						g_fnCompileFailed = true;
					}
				}
				LoopContext loopCtx;
				loopCtx.scopeMark = locals.Size();
				loopCtx.deferKeep = g_defers.Size();
				loopCtx.seq = ++g_controlSeq;
				LoopContext *prev = g_activeLoop;
				g_activeLoop = &loopCtx;
				EmitDebugLine(compiler, text, emitDebug, debugFile, i);
				ehs::UInt_64 loopTop = text->Size();
				ehs::UInt_64 jzAt = 0;
				bool haveCond = cond.Size() > 0;
				if (haveCond)
				{
					if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
					{
						g_activeLoop = prev;
						LangErr("Failed to compile the For condition in " + fnName + ".");
						g_fnCompileFailed = true;
						continue;
					}
				}
				ehs::UInt_64 consumed = i;
				CompileBracedOrSingle(compiler, text, lang, locals, stackSize, lines, i, rangeEnd, consumed,
					thisType, emitDebug, debugFile, fnName);
				ehs::UInt_64 contAt = text->Size();
				if (step.Size())
				{
					if (!CompileStatement(compiler, text, lang, locals, stackSize, step, thisType))
					{
						LangErr("Failed to compile the For step in " + fnName + ".");
						g_fnCompileFailed = true;
					}
				}
				ehs::UInt_64 backAt = text->Size();
				EmitJmpRel32(text, 0);
				PatchJmpRel(text, backAt, loopTop);
				ehs::UInt_64 breakAt = text->Size();
				if (haveCond)
					PatchCondBrRel(text, jzAt, breakAt);
				for (ehs::UInt_64 bi = 0; bi < loopCtx.breaks.Size(); ++bi)
					PatchJmpRel(text, loopCtx.breaks[bi], breakAt);
				for (ehs::UInt_64 ci = 0; ci < loopCtx.continues.Size(); ++ci)
					PatchJmpRel(text, loopCtx.continues[ci], contAt);
				g_activeLoop = prev;
				i = consumed;
				continue;
			}
		}

		if (emitDebug)
		{
			ehs::UInt_32 fi = debugFile;
			ehs::UInt_32 ol = (ehs::UInt_32)(i + 1);
			compiler->GetDebugInfo().ResolveConcatLine((ehs::UInt_32)(i + 1), fi, ol);
			compiler->GetDebugInfo().AddLine(text->Size(), fi, ol);
		}

		if (!CompileStatement(compiler, text, lang, locals, stackSize, line, thisType))
		{
			LangErr("Failed to compile statement in " + fnName + ".");
			g_fnCompileFailed = true;
		}
	}
}

/* Each temporary has a flag that says whether it holds an object. The code between these two calls uses them. */
static ehs::UInt_64 BeginTempFlags(Section *text)
{
	while (g_tempLiveOffs.Size())
		g_tempLiveOffs.Pop();
	g_trackTemps = true;
	const ehs::UInt_64 clearTempsAt = text->Size();
	EmitJmpRel32(text, 0);
	return clearTempsAt;
}

/* Follows the epilogue. */
static void EndTempFlags(Section *text, ehs::UInt_64 clearTempsAt)
{
	g_trackTemps = false;
	/* The temporaries are only known now, so the entry code jumps out here to clear their flags. */
	if (g_tempLiveOffs.Size())
	{
		PatchJmpRel(text, clearTempsAt, text->Size());
		for (ehs::UInt_64 ti = 0; ti < g_tempLiveOffs.Size(); ++ti)
			EmitStoreLocalImm(text, g_tempLiveOffs[ti], 8, 0);
		ehs::UInt_64 backAt = text->Size();
		EmitJmpRel32(text, 0);
		PatchJmpRel(text, backAt, clearTempsAt + (EmitIsAArch64() ? 4 : 5));
	}
	else if (EmitIsAArch64())
	{
		const ehs::UInt_8 nop[4] = {0x1F, 0x20, 0x03, 0xD5};
		for (ehs::UInt_64 ni = 0; ni < 4; ++ni)
			(*text)[clearTempsAt + ni] = nop[ni];
	}
	else
	{
		const ehs::UInt_8 nop[5] = {0x0F, 0x1F, 0x44, 0x00, 0x00};
		for (ehs::UInt_64 ni = 0; ni < 5; ++ni)
			(*text)[clearTempsAt + ni] = nop[ni];
	}
}

void CompileFunction(Compiler *compiler, const Language *lang, ehs::UInt_64 symIndex,
	const ehs::Vector<ehs::Array<Token>> &lines)
{
	/* Body codegen may AddSymbol ($lit.*), reallocating globalSymbols — never keep Symbol* across that. */
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	if (!symbols || symIndex >= symbols->Size())
		return;
	Symbol *symbol = &(*symbols)[symIndex];
	ehs::Str_8 fnName = symbol->GetName();
	ehs::UInt_64 fnLine = symbol->GetLine();
	SymbolType fnType = symbol->GetType();

	Section *text = compiler->GetSection(".text");
	ehs::UInt_64 start = text->Size();
	symbol->SetAddress(start);
	symbol = nullptr;

	EmitPrologue(text);

	ehs::UInt_64 subRspAt = text->Size();
	EmitSubRspImm32(text, 0);

	ehs::Vector<LocalVar> locals;
	ehs::UInt_32 stackSize = 0;
	ehs::UInt_64 paramCount = 0;
	ehs::Str_8 thisType;

	const bool implicitCopy = IsImplicitCopy(fnName);
	ehs::UInt_32 implicitSrcOff = 0;
	g_fnClassRetOff = 0;
	if (fnType == SymbolType::CONSTRUCTOR || fnType == SymbolType::DESTRUCTOR)
		thisType = CtorClassName(StripOverloadSuffix(fnName));
	else
	{
		ehs::Str_8 owner = ClassOwnerOf(compiler, fnName);
		if (owner.Size())
			thisType = owner;
	}

	g_fnHiddenRetOff = 0;
	g_fnRetCount = 1;
	g_fnCustomMulti = false;
	bool platformMulti = false;
	while (g_curRets.Size())
		g_curRets.Pop();
	{
		FnRetInfo *info = FindFnRet(fnName);
		if (!info)
			info = FindFnRetMatch(fnName);
		if (info && info->rets.Size())
		{
			g_fnRetCount = info->rets.Size();
			g_curRets = info->rets;
			g_fnCustomMulti = !info->platformAbi && g_fnRetCount > 1;
			platformMulti = info->platformAbi && g_fnRetCount > 1;
		}
	}

	if (fnType == SymbolType::CONSTRUCTOR || fnType == SymbolType::DESTRUCTOR ||
		fnType == SymbolType::FUNCTION || fnType == SymbolType::METHOD)
	{
		symbol = &(*compiler->GetSymbols())[symIndex];
		BindFunctionParams(compiler, lang, symbol, lines, locals, stackSize, text);
		if (implicitCopy)
		{
			stackSize += 8;
			implicitSrcOff = stackSize;
			EmitStoreArgToLocal(text, Target::UsesSysVAbi(compiler->GetTargetOS()), 1, implicitSrcOff, 8);
		}
		paramCount = locals.Size();
		symbol = nullptr;
	}

	const bool emitDebug = compiler->IsDebugEnabled();
	ehs::UInt_32 debugFile = 1;
	if (emitDebug)
	{
		ehs::UInt_32 fi = 1;
		ehs::UInt_32 ol = (ehs::UInt_32)(fnLine + 1);
		if (!compiler->GetDebugInfo().ResolveConcatLine(ol, fi, ol))
		{
			ehs::Str_8 src = compiler->GetSourcePath();
			if (src.Size())
				fi = compiler->GetDebugInfo().AddFile(src);
		}
		debugFile = fi;
		compiler->GetDebugInfo().AddLine(start, fi, ol);
	}

	if (fnType == SymbolType::CONSTRUCTOR)
	{
		LocalVar *thisLocal = FindLocal(locals, "this");
		Symbol *cls = FindClassByName(compiler, thisType);
		if (thisLocal && cls)
		{
			EmitCallVTableInit(compiler, text);
			EmitLoadLocalRax64(text, thisLocal->offset);
			EmitStoreClassVptr(compiler, text, cls->GetName());
		}
	}

	g_stmtThisType = thisType;
	ResetDefers();
	PushDeferScope();
	ehs::Str_8 prevFnName = g_activeFnName;
	bool prevCtor = g_inConstructor;
	bool prevDtor = g_inDestructor;
	bool prevThisConst = g_thisConst;
	const ehs::Vector<ehs::Array<Token>> *prevLines = g_compileLines;
	g_activeFnName = fnName;
	g_inConstructor = fnType == SymbolType::CONSTRUCTOR;
	g_inDestructor = fnType == SymbolType::DESTRUCTOR;
	g_thisConst = false;
	if (thisType.Size() && !g_inConstructor && !g_inDestructor)
	{
		Symbol *constSym = &(*compiler->GetSymbols())[symIndex];
		if (constSym && constSym->IsConst() && !constSym->IsStatic())
			g_thisConst = true;
	}
	g_compileLines = &lines;
	while (g_debugKept.Size())
		g_debugKept.Pop();
	g_keepDebugLocals = emitDebug;
	g_hasParentCtorLine = false;
	g_parentCtorLine = 0;
	SetErrorLine(fnLine);

	ehs::Str_8 prevScope = g_activeFnScope;
	ehs::Str_8 prevRet = g_fnRetType;
	g_activeFnScope = ParentScopeOf(fnName);
	{
		Symbol *retSym = &(*compiler->GetSymbols())[symIndex];
		g_fnRetType = retSym ? retSym->GetValueType() : ehs::Str_8();
	}
	g_binOpSpillDepth = 0;
	g_binOpSpillMax = 0;
	g_spillSlotsReady = 0;
	for (ehs::UInt_32 si = 0; si < 64; ++si)
		g_spillSlotOff[si] = 0;
	g_fnStackSizePtr = &stackSize;
	g_fnCompileFailed = false;
	g_bodyThisType = thisType;
	const ehs::UInt_64 clearTempsAt = BeginTempFlags(text);
	if (platformMulti)
	{
		LangErr("Platform ABI function cannot return multiple values: " + fnName);
		g_fnCompileFailed = true;
	}
	const bool implicitCtor = fnType == SymbolType::CONSTRUCTOR && IsImplicitConstructor(fnName);
	const bool implicitDtor = fnType == SymbolType::DESTRUCTOR && IsImplicitDestructor(fnName);
	ehs::Vector<ehs::Vector<Token>> parentCtorArgs;
	if (implicitCopy)
	{
		LocalVar *thisLocal = FindLocal(locals, "this");
		if (!thisLocal || !EmitImplicitCopyBody(compiler, text, lang, locals, thisType, thisLocal->offset,
			implicitSrcOff, fnType != SymbolType::CONSTRUCTOR))
			g_fnCompileFailed = true;
	}
	else if (fnType == SymbolType::CONSTRUCTOR)
	{
		if (!implicitCtor)
		{
			ehs::UInt_64 bodyEnd = FindBodyEnd(lines, fnLine);
			Symbol *cls = FindClassByName(compiler, thisType);
			Symbol *parent = (cls && cls->GetParentName().Size()) ?
				FindClassByName(compiler, cls->GetParentName()) : nullptr;
			bool parentCallFailed = false;
			if (parent && FindParentCtorCall(compiler, lines, fnLine + 1, bodyEnd, parent,
				g_parentCtorLine, parentCtorArgs, parentCallFailed))
				g_hasParentCtorLine = true;
			if (parentCallFailed)
				g_fnCompileFailed = true;
		}
		if (!EmitConstructBaseClass(compiler, text, lang, locals, thisType, parentCtorArgs))
			g_fnCompileFailed = true;
		else
		{
			LocalVar *thisLocal = FindLocal(locals, "this");
			Symbol *cls = FindClassByName(compiler, thisType);
			if (thisLocal && cls)
			{
				EmitLoadLocalRax64(text, thisLocal->offset);
				EmitStoreClassVptr(compiler, text, cls->GetName());
			}
			if (!EmitConstructEmbeddedMembers(compiler, text, lang, locals, ehs::Str_8("this"), thisType))
				g_fnCompileFailed = true;
		}
	}
	if (!implicitDtor && !implicitCtor && !implicitCopy)
	{
		ehs::UInt_64 bodyEnd = FindBodyEnd(lines, fnLine);
		/* Bind global class objects before any branch so If/Else paths share a live receiver. */
		for (ehs::UInt_64 bi = fnLine + 1; bi < bodyEnd; ++bi)
		{
			const ehs::Array<Token> &bline = lines[bi];
			for (ehs::UInt_64 bt = 0; bt < bline.Size(); ++bt)
			{
				if (bline[bt].GetType() != TokenT::IDENTIFIER)
					continue;
				const ehs::Str_8 &bname = bline[bt].GetValue();
				if (FindLocal(locals, bname))
					continue;
				Symbol *bglobal = FindGlobalVariable(compiler, bname);
				if (GlobalIsClassObject(compiler, bglobal))
					BindGlobalClassReceiver(compiler, text, locals, bname);
			}
		}
		/* The function's own opening brace is not a nested block. */
		ehs::UInt_64 bodyStart = fnLine + 1;
		if (!LineHasOpenBraceAfter(lines[fnLine], 0))
		{
			while (bodyStart < bodyEnd && !lines[bodyStart].Size())
				++bodyStart;
			if (bodyStart >= lines.Size() || !BraceAt(lines[bodyStart], 0, "{"))
			{
				LangErr("Function '" + fnName + "' has no body.");
				g_fnCompileFailed = true;
				bodyEnd = bodyStart;
			}
			else if (bodyStart < bodyEnd && lines[bodyStart].Size() == 1)
				++bodyStart;
		}
		CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, bodyStart, bodyEnd, thisType,
			emitDebug, debugFile, fnName);
	}
	if (!LeaveDeferScope(compiler, text, lang, locals, stackSize, thisType))
		g_fnCompileFailed = true;
	if (!EmitDestroyClassLocals(compiler, text, locals, 0))
		g_fnCompileFailed = true;
	if (fnType == SymbolType::DESTRUCTOR &&
		!EmitDestructorCleanup(compiler, text, lang, locals, lines, thisType))
		g_fnCompileFailed = true;
	ResetDefers();
	g_bodyThisType = {};
	g_fnStackSizePtr = nullptr;
	g_activeFnScope = prevScope;
	g_fnRetType = prevRet;
	g_activeFnName = prevFnName;
	g_inConstructor = prevCtor;
	g_inDestructor = prevDtor;
	g_hasParentCtorLine = false;
	g_parentCtorLine = 0;
	g_thisConst = prevThisConst;
	g_compileLines = prevLines;
	if (g_fnCompileFailed)
	{
		ClearErrorLine();
		LangErr("Function body failed to compile: " + fnName);
		g_codegenFailed = true;
	}

	ehs::UInt_32 frame = stackSize;
	if (frame % 16)
		frame += 16 - (frame % 16);
	if (frame == 0)
		frame = 16;

	PatchFrameSub(text, subRspAt, frame);

	EmitMovEaxImm32(text, 0);
	EmitEpilogue(text);

	EndTempFlags(text, clearTempsAt);

	symbol = &(*compiler->GetSymbols())[symIndex];
	symbol->SetSize(text->Size() - start);

	if (emitDebug)
	{
		DebugFunction fn;
		fn.name = fnName;
		fn.lowPc = start;
		fn.highPc = text->Size();
		fn.declFile = debugFile;
		fn.declLine = (ehs::UInt_32)(fnLine + 1);
		auto addDebugLocal = [&](const LocalVar &local, bool isParam)
		{
			if (!local.name.Size() || local.name[0] == '$')
				return;
			DebugLocal loc;
			loc.name = local.name;
			if (local.dbgType.Size())
				loc.typeName = local.dbgType;
			else
				loc.typeName = local.typeName.Size() ? local.typeName : ehs::Str_8("UInt_64");
			if (local.isPtr)
			{
				bool hasStar = false;
				for (ehs::UInt_64 ti = 0; ti < loc.typeName.Size(); ++ti)
					if (loc.typeName[ti] == '*')
						hasStar = true;
				if (!hasStar)
					loc.typeName += "*";
				loc.size = 8;
			}
			else
				loc.size = local.size;
			loc.rbpOffset = -(ehs::SInt_32)local.offset;
			loc.isParam = isParam;
			fn.locals.Push((DebugLocal &&)loc);
		};
		for (ehs::UInt_64 li = 0; li < locals.Size(); ++li)
			addDebugLocal(locals[li], li < paramCount);
		for (ehs::UInt_64 li = 0; li < g_debugKept.Size(); ++li)
			addDebugLocal(g_debugKept[li], false);
		g_keepDebugLocals = false;
		compiler->GetDebugInfo().AddFunction((DebugFunction &&)fn);
	}
}

/* The initializer of a scalar or pointer global that has to run before Main. Empty for a literal, which .data
   holds, and for every other declaration. */
static ehs::Array<Token> GlobalRuntimeInit(const Language *lang, const Symbol &global,
	const ehs::Vector<ehs::Array<Token>> &lines)
{
	if (global.GetType() != SymbolType::VARIABLE || global.IsExternal() || !global.GetName().Size() ||
		global.GetName()[0] == '$' || global.GetAddress() == 18446744073709551615ull || global.GetLine() >= lines.Size())
		return {};
	const ehs::Array<Token> decl = StripDeclMods(lines[global.GetLine()]);
	const bool pointer = GlobalIsPointer(&global);
	const ehs::UInt_64 eqAt = pointer ? 3 : 2;
	if (decl.Size() < eqAt + 2 || decl[eqAt].GetValue() != "=" || (!pointer && !lang->GetPrimitive(decl[0].GetValue())))
		return {};
	const ehs::Array<Token> init(&decl[eqAt + 1], decl.Size() - eqAt - 1);
	const TokenT first = init[0].GetType();
	if (pointer ? init.Size() == 1 && init[0].GetValue() == "Null" :
		(init.Size() == 1 && (first == TokenT::NUMBER || first == TokenT::BOOLEAN || first == TokenT::STRING)) ||
		(init.Size() == 2 && init[0].GetValue() == "-" && init[1].GetType() == TokenT::NUMBER))
		return {};
	return init;
}

/* name = init, for a global whose initializer is not a literal. */
static ehs::Str_8 GlobalScopeOf(const ehs::Str_8 &name)
{
	ehs::UInt_64 cut = 0;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
		if (name[i] == '.' || (name[i] == ':' && i && name[i - 1] != ':'))
			cut = i;
	return cut ? ehs::Str_8(&name[0], cut) : ehs::Str_8();
}

/* Type name = init for a global object, by the same rules as for a local one. */
static bool EmitGlobalObjectInit(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name, const ehs::Str_8 &typeName, const ehs::Array<Token> &init)
{
	Symbol *cls = FindClassByName(compiler, typeName);
	if (!cls)
		return false;
	const ehs::Str_8 className = cls->GetName();
	const ehs::Str_8 scope = g_activeFnScope;
	g_activeFnScope = GlobalScopeOf(name);
	const ehs::UInt_64 mark = locals.Size();
	bool ok = BindGlobalClassReceiver(compiler, text, locals, name) &&
		EmitObjectAddrToRax(compiler, text, locals, name);
	if (ok)
	{
		EmitStoreClassVptr(compiler, text, className);
		ok = EmitFillObject(compiler, text, lang, locals, name, className, init) &&
			EmitDestroyClassLocals(compiler, text, locals, mark);
	}
	while (locals.Size() > mark)
		locals.Pop();
	g_activeFnScope = scope;
	if (!ok)
		LangErr("Failed to initialize global " + name + ".");
	return ok;
}

static bool EmitGlobalRuntimeInit(Compiler *compiler, Section *text, const Language *lang,
	ehs::Vector<LocalVar> &locals, ehs::UInt_32 &stackSize, ehs::UInt_64 index, const ehs::Array<Token> &init)
{
	Symbol *global = &(*compiler->GetSymbols())[index];
	const ehs::Str_8 name = global->GetName();
	const bool isConst = global->IsConst();
	ehs::Array<Token> line;
	line.Push(Token(TokenT::IDENTIFIER, name));
	line.Push(Token(TokenT::UNARY_OPERATOR, ehs::Str_8("=")));
	for (ehs::UInt_64 i = 0; i < init.Size(); ++i)
		line.Push(init[i]);

	const ehs::Str_8 scope = g_activeFnScope;
	g_activeFnScope = GlobalScopeOf(name);
	const ehs::UInt_64 mark = locals.Size();
	global->SetConst(false);
	const bool ok = CompileStatement(compiler, text, lang, locals, stackSize, line, {}) &&
		EmitDestroyClassLocals(compiler, text, locals, mark);
	(*compiler->GetSymbols())[index].SetConst(isConst);
	while (locals.Size() > mark)
		locals.Pop();
	g_activeFnScope = scope;
	if (!ok)
		LangErr("Failed to initialize global " + name + ".");
	return ok;
}

void CompileGlobalSymbol(Compiler *compiler, const Language *lang, const Architecture *arch, const ehs::Array<Symbol> *symbols, const ehs::UInt_64 &index, const ehs::Vector<ehs::Array<Token>> &lines)
{
	static ehs::Byte zero[] = {0, 0, 0, 0, 0, 0, 0, 0};
	Symbol *symbol = &(*symbols)[index];
	if (!g_storingStatic)
		SetErrorLine(symbol->GetLine());

	if (symbol->GetType() == SymbolType::VARIABLE)
	{
		/* Enum member constants are immediates — no .data slot. */
		if (symbol->GetAddress() == 18446744073709551615ull)
			return;
		if (symbol->GetName() == "$vtables_ready" ||
			(symbol->GetName().Size() > 8 &&
				ehs::Str_8(&symbol->GetName()[symbol->GetName().Size() - 8], 8) == ".$vtable"))
			return;

		Section *dataSect = compiler->GetSection(".data");
		ehs::Array<Token> line = StripDeclMods(lines[symbol->GetLine()]);

		const Primitive *primitive = lang->GetPrimitive(line[0].GetValue());
		Symbol *classType = primitive ? nullptr : FindClassByName(compiler, line[0].GetValue());
		if ((!primitive && !classType) || line.Size() < 2)
			return;

		ehs::UInt_8 byteDepth = primitive ? primitive->GetByteDepth() : 8;
		if (!byteDepth)
			return;

		/* Class name[N]: storage for the objects. The init function constructs them before Main. */
		if (classType && line.Size() >= 3 && line[2].GetValue() == "[")
		{
			const ehs::UInt_64 count = MemberArrayCount(compiler, line);
			if (!count)
			{
				LangErr("Array '" + line[1].GetValue() + "' needs a fixed count, as in Type name[4], and no initializer.");
				g_codegenFailed = true;
				return;
			}
			const ehs::UInt_64 bytes = count * (classType->GetSize() ? classType->GetSize() : 8);
			while (dataSect->Size() % 8)
				dataSect->Push(0);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(bytes);
			symbol->SetValueType(classType->GetName() + "[]");
			for (ehs::UInt_64 z = 0; z < bytes; ++z)
				dataSect->Push(0);
			return;
		}

		if (line.Size() >= 2 && line[1].GetValue() == "*" && line.Size() >= 4 && line[3].GetValue() == "[")
		{
			ehs::UInt_64 count = 0, closeAt = 0;
			if (!ArrayBracketCount(compiler, nullptr, line, 3, count, closeAt))
			{
				LangErr("Array '" + line[2].GetValue() + "' needs a fixed count, as in Type name[4].");
				g_codegenFailed = true;
				return;
			}
			ehs::UInt_64 bytes = count * 8;
			while (dataSect->Size() % 8)
				dataSect->Push(0);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(bytes);
			ehs::Str_8 arrType = line[0].GetValue();
			arrType += "*[]";
			symbol->SetValueType((ehs::Str_8 &&)arrType);
			symbol->SetArray(true);
			for (ehs::UInt_64 z = 0; z < bytes; ++z)
				dataSect->Push(0);
			return;
		}

		if (line.Size() >= 3 && line[2].GetValue() == "[" && !ArrayCountIsKnown(compiler, nullptr, line))
			return;

		/* Type name[N] — typed buffer in .data; optional = { ... } */
		ehs::UInt_64 globalCount = 0, globalClose = 0;
		if (line.Size() >= 4 && line[2].GetValue() == "[" &&
			ArrayBracketCount(compiler, nullptr, line, 2, globalCount, globalClose))
		{
			ehs::UInt_64 count = globalCount;
			if (!count)
				return;

			ehs::Vector<ehs::UInt_64> inits;
			bool hasInits = false;
			if (!ParseOptionalArrayBraceInit(compiler, nullptr, line, globalClose + 1, inits, hasInits))
			{
				LangErr("Invalid array initializer for " + line[1].GetValue() + ".");
				return;
			}
			if (inits.Size() > count)
			{
				LangErr("Too many initializers for array " + line[1].GetValue() + ".");
				return;
			}

			ehs::UInt_8 elem = byteDepth ? byteDepth : 1;
			ehs::UInt_64 bytes = count * elem;
			ehs::UInt_8 align = elem > 1 ? elem : 8;
			ehs::UInt_8 padding = (align - (dataSect->Size() % align)) % align;
			if (padding)
				dataSect->Push(zero, padding);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(bytes);
			symbol->SetValueType(MakeArrayTypeName(lang, line[0].GetValue()));
			for (ehs::UInt_64 i = 0; i < count; ++i)
			{
				ehs::UInt_64 v = (i < inits.Size()) ? inits[i] : 0;
				dataSect->Push((ehs::Byte *)&v, elem);
			}
			return;
		}

		/* Char_8 name[] = "..." — string buffer in .data */
		if (line.Size() >= 6 && line[2].GetValue() == "[" && line[3].GetValue() == "]" &&
			line[4].GetValue() == "=" && line[5].GetType() == TokenT::STRING)
		{
			ehs::Str_8 value = line[5].GetLiteral();
			ehs::UInt_64 bytes = value.Size() + 1;
			ehs::UInt_8 padding = (8 - (dataSect->Size() % 8)) % 8;
			if (padding)
				dataSect->Push(zero, padding);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(bytes);
			symbol->SetValueType(ehs::Str_8("[]"));
			if (value.Size())
				dataSect->Push((ehs::Byte *)&value[0], value.Size());
			dataSect->Push(0);
			return;
		}

		/* Type name[] = { ... } — sized from the initializer list */
		if (line.Size() >= 6 && line[2].GetValue() == "[" && line[3].GetValue() == "]" &&
			line[4].GetValue() == "=" && line[5].GetValue() == "{")
		{
			ehs::Vector<ehs::UInt_64> inits;
			bool hasInits = false;
			if (!ParseOptionalArrayBraceInit(compiler, nullptr, line, 4, inits, hasInits) || !inits.Size())
			{
				LangErr("Invalid array initializer for " + line[1].GetValue() + ".");
				return;
			}

			ehs::UInt_8 elem = byteDepth ? byteDepth : 1;
			ehs::UInt_64 count = inits.Size();
			ehs::UInt_64 bytes = count * elem;
			ehs::UInt_8 align = elem > 1 ? elem : 8;
			ehs::UInt_8 padding = (align - (dataSect->Size() % align)) % align;
			if (padding)
				dataSect->Push(zero, padding);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(bytes);
			symbol->SetValueType(MakeArrayTypeName(lang, line[0].GetValue()));
			for (ehs::UInt_64 i = 0; i < count; ++i)
			{
				ehs::UInt_64 v = inits[i];
				dataSect->Push((ehs::Byte *)&v, elem);
			}
			return;
		}

		if (classType && !(line.Size() >= 2 && line[1].GetValue() == "*") &&
			!(line.Size() >= 3 && line[2].GetValue() == "["))
		{
			ehs::UInt_32 classBytes = (ehs::UInt_32)(classType->GetSize() ? classType->GetSize() : 8);
			ehs::UInt_8 padding = (8 - (dataSect->Size() % 8)) % 8;
			if (padding)
				dataSect->Push(zero, padding);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(classBytes);
			symbol->SetValueType(classType->GetName());
			ehs::UInt_64 classId = 0;
			dataSect->Push((ehs::Byte *)&classId, 8);
			for (ehs::UInt_32 z = 8; z < classBytes; ++z)
				dataSect->Push(0);
			return;
		}

		ehs::UInt_8 slot = byteDepth;
		if (line.Size() >= 2 && line[1].GetValue() == "*")
			slot = 8;

		ehs::UInt_8 padding = (slot - (dataSect->Size() % slot)) % slot;
		if (padding)
			dataSect->Push(zero, padding);

		symbol->SetAddress(dataSect->Size());
		symbol->SetSize(slot);

		if (line.Size() < 4 || GlobalRuntimeInit(lang, *symbol, lines).Size())
		{
			for (ehs::UInt_8 z = 0; z < slot; ++z)
				dataSect->Push(0);
			return;
		}

		if (line[3].GetType() == TokenT::NUMBER ||
			(line.Size() >= 5 && line[3].GetValue() == "-" && line[4].GetType() == TokenT::NUMBER))
		{
			bool neg = line[3].GetValue() == "-";
			const Token &num = neg ? line[4] : line[3];
			ehs::UInt_64 data = ConvertConstBits(lang, num, neg, line[0].GetValue());
			dataSect->Push((ehs::Byte *)&data, slot);
		}
		else if (line[3].GetType() == TokenT::BOOLEAN)
		{
			dataSect->Push(line[3].GetValue() == "True" ? 1 : 0);
			for (ehs::UInt_8 z = 1; z < slot; ++z)
				dataSect->Push(0);
		}
		else if (line[3].GetType() == TokenT::STRING)
		{
			ehs::Str_8 value = line[3].GetLiteral();
			dataSect->Push((ehs::Byte *)&value[0], value.Size());
			dataSect->Push(0);
		}
		else
		{
			for (ehs::UInt_8 z = 0; z < slot; ++z)
				dataSect->Push(0);
		}
	}
	else if (symbol->GetType() == SymbolType::CLASS)
	{
		Section *classMeta = compiler->GetSection(".class_meta");
		Section *dataSect = compiler->GetSection(".data");
		ehs::UInt_64 classId = symbol->GetId();
		ehs::Str_8 className = symbol->GetName();

		ehs::Array<ehs::UInt_64> chain;
		CollectInheritanceIds(compiler, symbol, chain);

		// Reflection record: id, size, parentCount, parentIds..., nameLen, name bytes
		auto writeReflect = [&](Section *sect)
		{
			sect->Push((ehs::Byte *)&classId, sizeof(classId));
			ehs::UInt_64 classSize = symbol->GetSize();
			sect->Push((ehs::Byte *)&classSize, sizeof(classSize));
			ehs::UInt_64 parentCount = chain.Size() ? chain.Size() - 1 : 0;
			sect->Push((ehs::Byte *)&parentCount, sizeof(parentCount));
			for (ehs::UInt_64 p = 1; p < chain.Size(); ++p)
				sect->Push((ehs::Byte *)&chain[p], sizeof(chain[p]));
			ehs::UInt_64 nameLen = className.Size();
			sect->Push((ehs::Byte *)&nameLen, sizeof(nameLen));
			if (className.Size())
				sect->Push((ehs::Byte *)&className[0], className.Size());
			ehs::UInt_8 padding = (ehs::UInt_8)(sect->Size() % 8);
			if (padding)
				sect->Push(zero, 8 - padding);
		};

		writeReflect(classMeta);
		writeReflect(dataSect);
	}
}

void CollectDebugMembers(Compiler *compiler, const Language *lang, Symbol *typeSym, DebugType &out, ehs::Array<ehs::UInt_64> &seen)
{
	if (!typeSym)
		return;
	for (ehs::UInt_64 i = 0; i < seen.Size(); ++i)
		if (seen[i] == typeSym->GetId())
			return;
	seen.Push(typeSym->GetId());

	if (typeSym->GetParentName().Size())
	{
		Symbol *parent = FindClassByName(compiler, typeSym->GetParentName());
		if (parent)
			CollectDebugMembers(compiler, lang, parent, out, seen);
	}

	ehs::Str_8 typeName = typeSym->GetName();
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 m = 0; m < symbols->Size(); ++m)
	{
		Symbol *member = &(*symbols)[m];
		if (member->GetType() != SymbolType::MEMBER)
			continue;
		if (!IsOwnMemberOf(member->GetName(), typeName))
			continue;
		DebugMember rec;
		rec.name = MemberShortName(member->GetName());
		rec.typeName = member->GetValueType().Size() ? member->GetValueType() : ehs::Str_8("UInt_64");
		const bool isPtr = MemberIsPointer(compiler, lang, member);
		if (isPtr)
		{
			bool hasStar = false;
			for (ehs::UInt_64 ti = 0; ti < rec.typeName.Size(); ++ti)
				if (rec.typeName[ti] == '*')
					hasStar = true;
			if (!hasStar)
				rec.typeName += "*";
		}
		if (member->IsArray())
			rec.typeName = StackArrayDebugType(rec.typeName,
				(ehs::UInt_32)(member->GetSize() / TypeAllocSize(compiler, lang, member->GetValueType())));
		rec.offset = (ehs::UInt_32)member->GetAddress();
		rec.size = (ehs::UInt_32)(member->GetSize() ? member->GetSize() : 8);
		out.members.Push((DebugMember &&)rec);
	}
}

void CollectDebugTypes(Compiler *compiler, const Language *lang)
{
	if (!compiler->IsDebugEnabled())
		return;
	compiler->GetDebugInfo().ClearTypes();
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *typeSym = &(*symbols)[i];
		if (typeSym->GetType() != SymbolType::CLASS && typeSym->GetType() != SymbolType::STRUCTURE)
			continue;
		if (typeSym->IsExternal())
			continue;
		DebugType rec;
		rec.name = typeSym->GetName();
		rec.size = (ehs::UInt_32)(typeSym->GetSize() ? typeSym->GetSize() : 8);
		rec.isStruct = true;
		ehs::Array<ehs::UInt_64> seen;
		CollectDebugMembers(compiler, lang, typeSym, rec, seen);
		compiler->GetDebugInfo().AddType((DebugType &&)rec);
	}
}

static void BlankLine(ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 at)
{
	if (at < lines.Size())
		lines[at] = ehs::Array<Token>();
}

static void CollectDeclaredHashTypes(const ehs::Vector<ehs::Array<Token>> &lines)
{
	while (g_hashIfTypes.Size())
		g_hashIfTypes.Pop();
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		for (ehs::UInt_64 t = 0; t + 1 < line.Size(); ++t)
		{
			if (line[t].GetType() != TokenT::KEYWORD)
				continue;
			const ehs::Str_8 &kw = line[t].GetValue();
			if (kw != "Class" && kw != "Struct" && kw != "Interface")
				continue;
			if (TokenIsName(line[t + 1]))
				g_hashIfTypes.Push(line[t + 1].GetValue());
		}
	}
}

static bool ClassHashBody(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 header, ehs::UInt_64 after,
	ehs::UInt_64 rangeEnd, BodyPos &open, BodyPos &close)
{
	if (!BodyOpenBrace(lines, header, after, rangeEnd, open))
	{
		LangErr("#If in a class needs a braced body.");
		return false;
	}
	close = MatchBrace(lines, open);
	if (close.line >= lines.Size())
	{
		LangErr("#If in a class needs a braced body.");
		return false;
	}
	return true;
}

static bool ResolveClassMembers(Compiler *compiler, const Language *lang, ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 from, ehs::UInt_64 to);

/* Marks the lines of one class-member #If chain, then blanks every line the taken branch does not keep. */
static bool ResolveClassHashChain(Compiler *compiler, const Language *lang, ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 header, ehs::UInt_64 rangeEnd, ehs::UInt_64 &chainEnd)
{
	const BodyPos chain = StatementEnd(lines, header, rangeEnd);
	chainEnd = chain.token >= (chain.line < lines.Size() ? lines[chain.line].Size() : 0) ? chain.line :
		(chain.token ? chain.line : (chain.line ? chain.line - 1 : 0));
	if (chain.line < lines.Size() && chain.token == 0 && chain.line > header)
		chainEnd = chain.line - 1;
	else
		chainEnd = chain.line;

	ehs::Vector<ehs::UInt_8> keep;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
		keep.Push(0);

	bool decided = false;
	ehs::UInt_64 at = header;
	ehs::UInt_64 token = 0;
	bool first = true;
	while (at < lines.Size())
	{
		const ehs::Array<Token> &line = lines[at];
		const bool conditional = first || HashElseIfAt(line, token);
		const bool otherwise = !first && HashKeywordAt(line, token, "Else") && !conditional;
		if (!first && !conditional && !otherwise)
			break;
		SetErrorLine(at);
		ehs::SInt_64 value = 0;
		if (conditional)
		{
			ehs::Array<Token> cond = ExtractCondTokens(
				token ? ehs::Array<Token>(&line[token], line.Size() - token) : line);
			g_hashIfLine = at;
			g_hashIfLineSet = true;
			if (!cond.Size() || !EvalCompileTime(compiler, lang, nullptr, cond, value))
			{
				g_hashIfLineSet = false;
				LangErr("#If needs a compile-time condition.");
				return false;
			}
			g_hashIfLineSet = false;
		}
		const ehs::UInt_64 after = conditional ? HeaderBodyToken(line, token) :
			token + 2;
		BodyPos open, close;
		if (!ClassHashBody(lines, at, after, rangeEnd, open, close))
			return false;
		const bool take = !decided && (otherwise || value);
		if (take)
			decided = true;
		if (take)
		{
			ehs::UInt_64 innerFrom = open.line;
			ehs::UInt_64 innerTo = close.line;
			if (open.line == close.line)
			{
				ehs::Vector<Token> mid;
				for (ehs::UInt_64 t = open.token + 1; t < close.token; ++t)
					mid.Push(lines[open.line][t]);
				lines[open.line] = mid.Size() ? ehs::Array<Token>(&mid[0], mid.Size()) : ehs::Array<Token>();
				keep[open.line] = 1;
			}
			else
			{
				if (open.token + 1 < lines[open.line].Size())
				{
					ehs::Array<Token> rest(&lines[open.line][open.token + 1],
						lines[open.line].Size() - open.token - 1);
					lines[open.line] = rest;
					keep[open.line] = 1;
					innerFrom = open.line;
				}
				else
					innerFrom = open.line + 1;
				if (close.token > 0)
				{
					ehs::Array<Token> head(&lines[close.line][0], close.token);
					lines[close.line] = head;
					keep[close.line] = 1;
					innerTo = close.line;
				}
				else
					innerTo = close.line ? close.line - 1 : 0;
				for (ehs::UInt_64 i = innerFrom; i <= innerTo && i < lines.Size(); ++i)
					keep[i] = 1;
			}
			if (!ResolveClassMembers(compiler, lang, lines, innerFrom, innerTo + 1))
				return false;
		}

		BodyPos end = {close.line, close.token + 1};
		BodyPos next;
		first = false;
		if (!HashNextBranch(lines, end, rangeEnd, next))
			break;
		at = next.line;
		token = next.token;
	}

	for (ehs::UInt_64 i = header; i <= chainEnd && i < lines.Size(); ++i)
		if (!keep[i])
			BlankLine(lines, i);
	return true;
}

static bool ResolveClassMembers(Compiler *compiler, const Language *lang, ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 from, ehs::UInt_64 to)
{
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = from; i < to && i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		if (!line.Size())
			continue;
		if (depth == 0 && line[0].GetValue() == "#")
		{
			if (!HashIfAt(line, 0))
			{
				SetErrorLine(i);
				if (HashKeywordAt(line, 0, "ElIf"))
					LangErr("#ElIf without #If.");
				else if (HashKeywordAt(line, 0, "Else"))
					LangErr("#Else without #If.");
				else
					LangErr("Unknown directive.");
				return false;
			}
			ehs::UInt_64 chainEnd = i;
			if (!ResolveClassHashChain(compiler, lang, lines, i, to, chainEnd))
				return false;
			i = chainEnd;
			continue;
		}
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (line[t].GetType() != TokenT::ENCAPSULATOR)
				continue;
			if (line[t].GetValue() == "{")
				++depth;
			else if (line[t].GetValue() == "}" && depth)
				--depth;
		}
	}
	return true;
}

static bool TypeBodyHead(const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
	{
		if (line[t].GetType() != TokenT::KEYWORD)
			continue;
		const ehs::Str_8 &kw = line[t].GetValue();
		if (kw == "Class" || kw == "Struct" || kw == "Interface")
			return true;
	}
	return false;
}

static bool HashLineIsStatic(const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		if (line[t].GetType() == TokenT::KEYWORD && line[t].GetValue() == "Static")
			return true;
	return false;
}

static bool HashLineHasParen(const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		if (line[t].GetValue() == "(")
			return true;
	return false;
}

static bool HashFindType(const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &typeName,
	ehs::UInt_64 &header, bool &isClass, ehs::Str_8 &parent)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		for (ehs::UInt_64 t = 0; t + 1 < line.Size(); ++t)
		{
			if (line[t].GetType() != TokenT::KEYWORD)
				continue;
			const ehs::Str_8 &kw = line[t].GetValue();
			if (kw != "Class" && kw != "Struct" && kw != "Interface")
				continue;
			if (!TokenIsName(line[t + 1]) || line[t + 1].GetValue() != typeName)
				continue;
			header = i;
			isClass = kw != "Struct";
			parent = {};
			if (t + 3 < line.Size() && line[t + 2].GetValue() == ":" && TokenIsName(line[t + 3]))
				parent = line[t + 3].GetValue();
			return true;
		}
	}
	return false;
}

static bool HashWalkMembers(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 from, ehs::UInt_64 to, ehs::UInt_64 stopLine, bool stop, ehs::UInt_64 &offset);

static void HashAddField(Compiler *compiler, const Language *lang, const ehs::Array<Token> &raw, ehs::UInt_64 &offset)
{
	if (HashLineIsStatic(raw) || HashLineHasParen(raw))
		return;
	const ehs::Array<Token> line = StripDeclMods(raw);
	if (line.Size() < 2 || (line[0].GetType() != TokenT::TYPE && line[0].GetType() != TokenT::IDENTIFIER))
		return;
	if (line[0].GetType() == TokenT::KEYWORD)
		return;

	ehs::UInt_64 size = 1;
	if (line[1].GetValue() == "*")
		size = 8;
	else
	{
		ehs::UInt_32 nested = 0;
		if (HashDeclaredTypeSize(compiler, lang, line[0].GetValue(), nested))
			size = nested;
		else
		{
			Symbol *memberClass = FindClassByName(compiler, line[0].GetValue());
			if (memberClass)
				size = memberClass->GetSize() ? memberClass->GetSize() : 1;
			else if (line[0].GetType() == TokenT::TYPE)
				size = PrimitiveSize(lang, line[0].GetValue());
		}
	}
	if (!size)
		size = 1;
	if (size > 1)
	{
		ehs::UInt_64 rem = offset % size;
		if (rem)
			offset += size - rem;
	}
	if (line.Size() > 2 && line[2].GetValue() == "[")
	{
		const ehs::UInt_64 count = MemberArrayCount(compiler, line);
		size *= count ? count : 1;
	}
	offset += size;
}

static bool HashTakeChain(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 header, ehs::UInt_64 rangeEnd, ehs::UInt_64 stopLine, bool stop, ehs::UInt_64 &offset,
	ehs::UInt_64 &chainEnd)
{
	const BodyPos chain = StatementEnd(lines, header, rangeEnd);
	if (chain.line < lines.Size() && chain.token == 0 && chain.line > header)
		chainEnd = chain.line - 1;
	else
		chainEnd = chain.line;

	bool decided = false;
	ehs::UInt_64 at = header;
	ehs::UInt_64 token = 0;
	bool first = true;
	while (at < lines.Size())
	{
		const ehs::Array<Token> &line = lines[at];
		const bool conditional = first || HashElseIfAt(line, token);
		const bool otherwise = !first && HashKeywordAt(line, token, "Else") && !conditional;
		if (!first && !conditional && !otherwise)
			break;
		ehs::SInt_64 value = 0;
		if (conditional)
		{
			ehs::Array<Token> cond = ExtractCondTokens(
				token ? ehs::Array<Token>(&line[token], line.Size() - token) : line);
			const ehs::UInt_64 savedLine = g_hashIfLine;
			const bool savedSet = g_hashIfLineSet;
			g_hashIfLine = at;
			g_hashIfLineSet = true;
			const bool ok = cond.Size() && EvalCompileTime(compiler, lang, nullptr, cond, value);
			g_hashIfLine = savedLine;
			g_hashIfLineSet = savedSet;
			if (!ok)
				return false;
		}
		const ehs::UInt_64 after = conditional ? HeaderBodyToken(line, token) : token + 2;
		BodyPos open, close;
		if (!ClassHashBody(lines, at, after, rangeEnd, open, close))
			return false;
		const bool take = !decided && (otherwise || value);
		if (take)
		{
			decided = true;
			ehs::UInt_64 innerFrom = open.line;
			ehs::UInt_64 innerTo = close.line;
			if (open.line != close.line)
			{
				if (open.token + 1 >= lines[open.line].Size())
					innerFrom = open.line + 1;
				if (close.token == 0 && close.line)
					innerTo = close.line - 1;
			}
			if (!HashWalkMembers(compiler, lang, lines, innerFrom, innerTo + 1, stopLine, stop, offset))
				return false;
		}
		BodyPos end = {close.line, close.token + 1};
		BodyPos next;
		first = false;
		if (!HashNextBranch(lines, end, rangeEnd, next))
			break;
		at = next.line;
		token = next.token;
	}
	return true;
}

static bool HashWalkMembers(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::UInt_64 from, ehs::UInt_64 to, ehs::UInt_64 stopLine, bool stop, ehs::UInt_64 &offset)
{
	ehs::SInt_64 depth = 0;
	for (ehs::UInt_64 i = from; i < to && i < lines.Size(); ++i)
	{
		if (stop && i >= stopLine)
			return true;
		const ehs::Array<Token> &line = lines[i];
		if (!line.Size())
			continue;
		if (depth == 0 && line[0].GetValue() == "#")
		{
			if (!HashIfAt(line, 0))
				continue;
			ehs::UInt_64 chainEnd = i;
			if (!HashTakeChain(compiler, lang, lines, i, to, stopLine, stop, offset, chainEnd))
				return false;
			i = chainEnd;
			continue;
		}
		if (depth == 0)
		{
			bool nested = false;
			for (ehs::UInt_64 t = 0; t + 1 < line.Size(); ++t)
			{
				if (line[t].GetType() != TokenT::KEYWORD)
					continue;
				const ehs::Str_8 &kw = line[t].GetValue();
				if (kw == "Class" || kw == "Struct" || kw == "Interface")
					nested = true;
			}
			if (nested)
			{
				const ehs::UInt_64 bodyEnd = FindBodyEnd(lines, i);
				if (bodyEnd < lines.Size() && bodyEnd >= i)
					i = bodyEnd;
				continue;
			}
			if (HashLineHasParen(line))
			{
				bool opens = false;
				for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
					if (line[t].GetValue() == "{")
						opens = true;
				ehs::UInt_64 bodyStart = i;
				if (!opens && i + 1 < lines.Size() && lines[i + 1].Size() && lines[i + 1][0].GetValue() == "{")
					bodyStart = i + 1;
				if (opens || bodyStart != i)
				{
					const ehs::UInt_64 bodyEnd = FindBodyEnd(lines, bodyStart);
					if (bodyEnd < lines.Size() && bodyEnd >= i)
						i = bodyEnd;
				}
				continue;
			}
			HashAddField(compiler, lang, line, offset);
		}
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (line[t].GetType() != TokenT::ENCAPSULATOR)
				continue;
			if (line[t].GetValue() == "{")
				++depth;
			else if (line[t].GetValue() == "}" && depth)
				--depth;
		}
	}
	return true;
}

static bool HashDeclaredTypeSize(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName,
	ehs::UInt_32 &size)
{
	size = 0;
	if (!g_hashIfLines)
		return false;
	Symbol *classSym = compiler ? FindClassByName(compiler, typeName) : nullptr;
	if (classSym && classSym->GetSize())
	{
		size = (ehs::UInt_32)classSym->GetSize();
		return true;
	}

	ehs::UInt_64 header = 0;
	bool isClass = true;
	ehs::Str_8 parent;
	if (!HashFindType(*g_hashIfLines, typeName, header, isClass, parent))
		return false;

	for (ehs::UInt_64 b = 0; b < g_hashSizeBusy.Size(); ++b)
		if (g_hashSizeBusy[b] == typeName)
		{
			size = isClass ? 8 : 1;
			return true;
		}

	const ehs::UInt_64 bodyEnd = FindBodyEnd(*g_hashIfLines, header);
	if (bodyEnd >= g_hashIfLines->Size() || bodyEnd <= header)
		return false;

	g_hashSizeBusy.Push(typeName);
	const bool stop = g_hashIfLineSet && g_hashIfLine > header && g_hashIfLine < bodyEnd;
	ehs::UInt_64 offset = isClass ? 8 : 0;
	if (parent.Size())
	{
		ehs::UInt_32 parentSize = 0;
		if (HashDeclaredTypeSize(compiler, lang, parent, parentSize) && parentSize)
			offset = parentSize;
	}

	ehs::UInt_64 from = header;
	bool opened = false;
	for (; from < bodyEnd && !opened; ++from)
	{
		for (ehs::UInt_64 t = 0; t < (*g_hashIfLines)[from].Size(); ++t)
			if (BraceAt((*g_hashIfLines)[from], t, "{"))
				opened = true;
	}
	bool ok = true;
	if (opened)
		ok = HashWalkMembers(compiler, lang, *g_hashIfLines, from, bodyEnd, g_hashIfLine, stop, offset);
	g_hashSizeBusy.Pop();
	if (!ok)
		return false;

	size = (ehs::UInt_32)(offset ? offset : (isClass ? 8 : 1));
	return true;
}

static bool ResolveClassHashIf(Compiler *compiler, const Language *lang, ehs::Vector<ehs::Array<Token>> &lines)
{
	CollectDeclaredHashTypes(lines);
	g_hashIfLines = &lines;
	bool ok = true;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		if (!lines[i].Size() || !TypeBodyHead(lines[i]))
			continue;
		const ehs::UInt_64 bodyEnd = FindBodyEnd(lines, i);
		if (bodyEnd >= lines.Size() || bodyEnd <= i)
			continue;
		ehs::UInt_64 from = i;
		bool opened = false;
		for (; from < bodyEnd && !opened; ++from)
		{
			for (ehs::UInt_64 t = 0; t < lines[from].Size(); ++t)
				if (BraceAt(lines[from], t, "{"))
					opened = true;
		}
		if (opened && !ResolveClassMembers(compiler, lang, lines, from, bodyEnd))
			ok = false;
		i = bodyEnd;
	}
	while (g_hashIfTypes.Size())
		g_hashIfTypes.Pop();
	g_hashIfLines = nullptr;
	g_hashIfLineSet = false;
	return ok;
}

ehs::Vector<ehs::Byte> CompileIntoMachineCode(Compiler *compiler, const Language *lang, const Architecture *arch, const ehs::Vector<Token> &tokens)
{
	SetEmitArchitecture(arch);
	SetErrorCompiler(compiler);

	const ehs::Vector<ehs::Array<Token>> parsed = SplitLines(tokens);
	ehs::Vector<ehs::Array<Token>> lines = parsed;
	ehs::Vector<EnumType> enums;
	if (!ExpandTemplates(compiler, lang, parsed, lines, enums))
	{
		compiler->SetFailed();
		return {};
	}

	/* An enum is a type of its own with the size and sign of its values. The language is shared by every
	   compile, so this one adds its enums to a copy. */
	static Language typed;
	typed = *lang;
	for (ehs::UInt_64 i = 0; i < enums.Size(); ++i)
	{
		const Primitive *base = lang->GetPrimitive(enums[i].base);
		const ehs::UInt_8 size = base ? base->GetByteDepth() : 8;
		const Signedness sign = base ? base->GetSignedness() : Signedness::UNSIGNED;
		typed.AddPrimitive({enums[i].name, size, sign});
		compiler->GetDebugInfo().AddEnum(enums[i].name, size, sign == Signedness::SIGNED);
	}
	lang = &typed;

	if (!ResolveClassHashIf(compiler, lang, lines))
		return {};

	ehs::Console::Write_8("  Resolving symbols...");
	g_pathLang = lang;
	ParseGlobalSymbols(compiler, lang, lines);
	/* Operators and conversions too, so that a library says how to call them. */
	for (ehs::UInt_64 i = 0; i < compiler->GetSymbols()->Size(); ++i)
	{
		Symbol &sym = (*compiler->GetSymbols())[i];
		if (sym.IsExternal() || sym.GetReturnKind() != ReturnKind::UNKNOWN ||
			(sym.GetType() != SymbolType::FUNCTION && sym.GetType() != SymbolType::METHOD))
			continue;
		const FnRetInfo *info = FindFnRet(sym.GetName());
		const bool known = info && info->rets.Size();
		sym.SetReturnKind(known && info->rets[0].pointer ? ReturnKind::POINTER :
			known && info->rets[0].reference ? ReturnKind::REFERENCE : ReturnKind::VALUE);
		if (known && !sym.GetReturns().Size())
		{
			for (ehs::UInt_64 ri = 0; ri < info->rets.Size(); ++ri)
			{
				SymbolParam slot;
				slot.typeName = info->rets[ri].typeName;
				slot.pointer = info->rets[ri].pointer;
				slot.reference = info->rets[ri].reference;
				sym.AddReturn((SymbolParam &&)slot);
			}
		}
	}
	ValidateExtraParents(compiler);
	ValidateRegisteredTypes(compiler, lang);
	ValidateTypeContainment(compiler, lines);
	if (g_declParseFailed)
	{
		ClearErrorLine();
		LangErr("Declaration parsing failed.");
		return {};
	}
	LayoutTypes(compiler, lang, lines);
	CollectMixedOverloads(compiler);
	GenerateImplicitDestructors(compiler, lang, lines);
	GenerateImplicitConstructors(compiler);
	GenerateImplicitCopies(compiler, lang);
	BuildClassVTables(compiler);

	compiler->AddSection({".data", 8});
	compiler->AddSection({".class_names", 8});
	compiler->AddSection({".class_meta", 8});
	compiler->AddSection({".text", 16});

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	ehs::Console::Write_8("  Emitting globals...");
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		if ((*symbols)[i].IsExternal())
			continue;
		CompileGlobalSymbol(compiler, lang, arch, symbols, i, lines);
	}
	EmitClassVTableData(compiler);

	/* An archive leaves the archives it uses to the program that links them all. */
	ehs::Array<ehs::Str_8> libraryInits;
	if (compiler->GetMode() != CompileMode::Library)
		libraryInits = ImportedLibraryInits(compiler);
	bool libraryInit = false;
	if (compiler->GetMode() != CompileMode::Executable)
	{
		libraryInit = libraryInits.Size() > 0;
		for (ehs::UInt_64 i = 0; !libraryInit && i < compiler->GetSymbols()->Size(); ++i)
		{
			Symbol *global = &(*compiler->GetSymbols())[i];
			libraryInit = !global->IsExternal() &&
				(GlobalIsClassObject(compiler, global) || GlobalIsClassArray(compiler, global) ||
				GlobalRuntimeInit(lang, *global, lines).Size());
		}
		if (libraryInit)
			EmitLibraryReadyData(compiler);
	}

	Section *text = compiler->GetSection(".text");
	ehs::UInt_64 startCallAt = 0;
	ehs::UInt_64 initCallAt = 0;
	ehs::UInt_64 exitCallAt = 0;
	const bool executable = compiler->GetMode() == CompileMode::Executable;
	const TargetOS targetOs = compiler->GetTargetOS();

	if (executable && targetOs == TargetOS::Windows)
	{
		auto addKernel32 = [&](const char *name)
		{
			if (compiler->GetSymbol(SymbolType::FUNCTION, name))
				return;
			Symbol sym(SymbolType::FUNCTION, ehs::Str_8(name), 0);
			sym.SetExternal(true);
			sym.SetParentName(ehs::Str_8("kernel32.dll"));
			compiler->AddSymbol((Symbol &&)sym);
		};
		addKernel32("ExitProcess");

		EmitSubRspImm32(text, 0x28);
		initCallAt = text->Size();
		EmitCallRel32(text, 0);
		startCallAt = text->Size();
		EmitCallRel32(text, 0);
		if (EmitIsAArch64())
			A64_EmitMovXnXm(text, 0, 0); // ExitProcess(code) already in x0
		else
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax
		}
		exitCallAt = text->Size();
		EmitCallRel32(text, 0);
		compiler->AddReloc({EmitCallRelocOffset(exitCallAt), ehs::Str_8("ExitProcess"), RelocType::CALL_REL32});
	}
	else if (executable && targetOs == TargetOS::MacOS)
	{
		Symbol *exitProc = compiler->GetSymbol(SymbolType::FUNCTION, "exit");
		if (!exitProc)
		{
			Symbol exitSym(SymbolType::FUNCTION, ehs::Str_8("exit"), 0);
			exitSym.SetExternal(true);
			exitSym.SetParentName(ehs::Str_8("/usr/lib/libSystem.B.dylib"));
			compiler->AddSymbol((Symbol &&)exitSym);
		}

		EmitXorEdi(text);
		initCallAt = text->Size();
		EmitCallRel32(text, 0);
		startCallAt = text->Size();
		EmitCallRel32(text, 0);
		if (EmitIsAArch64())
			A64_EmitMovXnXm(text, 0, 0);
		else
			EmitMovRdiRax(text);
		exitCallAt = text->Size();
		EmitCallRel32(text, 0);
		compiler->AddReloc({EmitCallRelocOffset(exitCallAt), ehs::Str_8("exit"), RelocType::CALL_REL32});
	}
	else if (executable)
	{
		EmitXorEdi(text);
		initCallAt = text->Size();
		EmitCallRel32(text, 0);
		startCallAt = text->Size();
		EmitCallRel32(text, 0);
		EmitMovRdiRax(text);
		if (EmitIsAArch64())
		{
			A64_EmitMovXImm64(text, 8, 93); // exit
			EmitSyscall(text);
		}
		else
		{
			EmitMovEaxImm32(text, 60);
			EmitSyscall(text);
		}
	}

	/* Snapshot count: body codegen appends $lit.* symbols; indices of existing fns stay stable. */
	symbols = compiler->GetSymbols();
	const ehs::UInt_64 symCount = symbols->Size();

	{
		ehs::Str_8 entry = compiler->GetEntryPointName();
		for (ehs::UInt_64 i = 0; i < g_fnRets.Size(); ++i)
		{
			if (g_fnRets[i].name == entry)
				g_fnRets[i].platformAbi = true;
		}
		for (ehs::UInt_64 li = 0; li < lines.Size(); ++li)
		{
			const ehs::Array<Token> &ln = lines[li];
			for (ehs::UInt_64 t = 0; t + 2 < ln.Size(); ++t)
			{
				if (ln[t].GetType() != TokenT::KEYWORD || ln[t].GetValue() != "FnAddr")
					continue;
				if (ln[t + 1].GetValue() != "(" || ln[t + 2].GetType() != TokenT::IDENTIFIER)
					continue;
				FnRetInfo *info = FindFnRetMatch(ln[t + 2].GetValue());
				if (info)
					info->platformAbi = true;
			}
		}
	}

	ehs::Console::Write_8("  Compiling constructors...");
	// Constructors before functions so call sites can resolve addresses
	for (ehs::UInt_64 i = 0; i < symCount; ++i)
	{
		Symbol *sym = &(*compiler->GetSymbols())[i];
		if (sym->IsExternal() || sym->GetType() != SymbolType::CONSTRUCTOR)
			continue;
		CompileFunction(compiler, lang, i, lines);
	}

	ehs::UInt_64 initAddr = text->Size();
	EmitPrologue(text);
	ehs::UInt_64 initSubRspAt = text->Size();
	EmitSubRspImm32(text, 0);
	const ehs::UInt_64 initTempsAt = BeginTempFlags(text);
	{
		ehs::Vector<LocalVar> initLocals;
		ehs::UInt_32 initStackSize = 0;
		ehs::UInt_32 *prevStack = g_fnStackSizePtr;
		const ehs::Vector<ehs::Array<Token>> *prevLines = g_compileLines;
		g_fnStackSizePtr = &initStackSize;
		g_compileLines = &lines;
		if (libraryInit)
		{
			/* Two images may link this one. Its objects are still constructed once. */
			Symbol init(SymbolType::FUNCTION, ehs::Str_8(g_libraryInitPrefix) + compiler->GetLibraryName(), 0);
			init.SetAddress(initAddr);
			compiler->AddSymbol((Symbol &&)init);
			Symbol *ready = compiler->GetSymbol(SymbolType::VARIABLE, ehs::Str_8(g_initDoneName));
			EmitLoadGlobalToRax(compiler, text, ready);
			EmitCmpRaxImm64(text, 0);
			ehs::UInt_64 firstAt = text->Size();
			EmitJeRel32(text, 0);
			EmitEpilogue(text);
			PatchCondBrRel(text, firstAt, text->Size());
			EmitMovRaxImm64(text, 1);
			EmitStoreRaxToGlobal(compiler, text, ready);
		}
		for (ehs::UInt_64 i = 0; i < libraryInits.Size(); ++i)
		{
			const bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
			if (!sysv)
				EmitSubRspImm32(text, 0x28);
			ehs::UInt_64 callAt = text->Size();
			EmitCallRel32(text, 0);
			if (!sysv)
				EmitAddRspImm32(text, 0x28);
			compiler->AddReloc({EmitCallRelocOffset(callAt), ehs::Str_8(libraryInits[i]), RelocType::CALL_REL32});
		}
		EmitCallVTableInit(compiler, text);
		ehs::UInt_64 initCount = compiler->GetSymbols() ? compiler->GetSymbols()->Size() : 0;
		ehs::Vector<ehs::UInt_64> initOrder;
		ehs::Vector<ehs::UInt_8> initDone;
		for (ehs::UInt_64 i = 0; i < initCount; ++i)
		{
			Symbol *global = &(*compiler->GetSymbols())[i];
			const bool needed = global->GetName().Size() && global->GetName()[0] != '$' && !global->IsExternal() &&
				(GlobalIsClassArray(compiler, global) || GlobalRuntimeInit(lang, *global, lines).Size() ||
					GlobalIsClassObject(compiler, global));
			initDone.Push(needed ? 0 : 1);
			if (needed)
				initOrder.Push(i);
		}
		for (ehs::UInt_64 a = 0; a < initOrder.Size(); ++a)
			for (ehs::UInt_64 b = a + 1; b < initOrder.Size(); ++b)
				if ((*compiler->GetSymbols())[initOrder[b]].GetLine() < (*compiler->GetSymbols())[initOrder[a]].GetLine())
				{
					ehs::UInt_64 swap = initOrder[a];
					initOrder[a] = initOrder[b];
					initOrder[b] = swap;
				}
		ehs::Vector<ehs::UInt_64> ready;
		while (ready.Size() < initOrder.Size())
		{
			bool progressed = false;
			for (ehs::UInt_64 oi = 0; oi < initOrder.Size(); ++oi)
			{
				const ehs::UInt_64 i = initOrder[oi];
				if (initDone[i])
					continue;
				Symbol *global = &(*compiler->GetSymbols())[i];
				bool blocked = false;
				if (global->GetLine() < lines.Size())
				{
					const ehs::Array<Token> decl = StripDeclMods(lines[global->GetLine()]);
					for (ehs::UInt_64 t = 0; t < decl.Size() && !blocked; ++t)
					{
						if (decl[t].GetType() != TokenT::IDENTIFIER)
							continue;
						Symbol *dep = FindGlobalVariable(compiler, decl[t].GetValue());
						if (!dep || dep == global)
							continue;
						for (ehs::UInt_64 di = 0; di < initCount; ++di)
							if (&(*compiler->GetSymbols())[di] == dep && !initDone[di])
								blocked = true;
					}
				}
				if (blocked)
					continue;
				initDone[i] = 1;
				ready.Push(i);
				progressed = true;
			}
			if (!progressed)
			{
				for (ehs::UInt_64 oi = 0; oi < initOrder.Size(); ++oi)
					if (!initDone[initOrder[oi]])
					{
						initDone[initOrder[oi]] = 1;
						ready.Push(initOrder[oi]);
						break;
					}
			}
		}
		for (ehs::UInt_64 oi = 0; oi < ready.Size(); ++oi)
		{
			const ehs::UInt_64 i = ready[oi];
			Symbol *global = &(*compiler->GetSymbols())[i];
			const ehs::UInt_64 mark = initLocals.Size();
			/* A Static of a constructor is constructed when control reaches it. */
			if (global->GetName().Size() && global->GetName()[0] == '$')
				continue;
			if (!global->IsExternal() && GlobalIsClassArray(compiler, global))
			{
				SetErrorLine(global->GetLine());
				if (!EmitConstructGlobalArray(compiler, text, lang, initLocals, global))
					g_codegenFailed = true;
				continue;
			}
			const ehs::Array<Token> runtimeInit = GlobalRuntimeInit(lang, *global, lines);
			if (runtimeInit.Size())
			{
				SetErrorLine(global->GetLine());
				if (!EmitGlobalRuntimeInit(compiler, text, lang, initLocals, initStackSize, i, runtimeInit))
					g_codegenFailed = true;
				continue;
			}
			if (global->IsExternal() || !GlobalIsClassObject(compiler, global))
				continue;
			ehs::Str_8 globalName = global->GetName();
			ehs::Str_8 className = global->GetValueType();
			if (!CheckConcreteClass(compiler, className))
			{
				g_codegenFailed = true;
				continue;
			}
			ehs::UInt_64 globalLine = global->GetLine();
			ehs::Vector<ehs::Vector<Token>> userArgs;
			if (globalLine < lines.Size())
			{
				ehs::Array<Token> decl = StripDeclMods(lines[globalLine]);
				if (decl.Size() > 3 && decl[2].GetValue() == "=")
				{
					SetErrorLine(globalLine);
					if (!EmitGlobalObjectInit(compiler, text, lang, initLocals, globalName, className,
						ehs::Array<Token>(&decl[3], decl.Size() - 3)))
						g_codegenFailed = true;
					continue;
				}
				ehs::UInt_64 ctorOpen = 0, ctorClose = 0;
				for (ehs::UInt_64 t = 0; t < decl.Size(); ++t)
				{
					if (decl[t].GetValue() == "(")
					{
						ctorOpen = t;
						break;
					}
				}
				if (ctorOpen)
				{
					if (!MatchCallParens(decl, ctorOpen, ctorClose) || ctorClose + 1 != decl.Size())
					{
						LangErr("Invalid constructor arguments for " + globalName + ".");
						g_codegenFailed = true;
						continue;
					}
					CollectCallArgs(decl, ctorOpen, ctorClose, userArgs);
				}
			}
			if (!EmitConstructGlobalObject(compiler, text, lang, initLocals, globalName, className, userArgs) ||
				!EmitDestroyClassLocals(compiler, text, initLocals, mark))
				g_codegenFailed = true;
			while (initLocals.Size() > mark)
				initLocals.Pop();
		}
		g_fnStackSizePtr = prevStack;
		g_compileLines = prevLines;
		ehs::UInt_32 frame = initStackSize;
		if (frame % 16)
			frame += 16 - (frame % 16);
		if (frame < 48)
			frame = 48;
		PatchFrameSub(text, initSubRspAt, frame);
	}
	EmitEpilogue(text);
	EndTempFlags(text, initTempsAt);
	if (executable && initCallAt)
		PatchCallRel(text, initCallAt, initAddr);

	ehs::Console::Write_8("  Compiling destructors...");
	for (ehs::UInt_64 i = 0; i < symCount; ++i)
	{
		Symbol *sym = &(*compiler->GetSymbols())[i];
		if (sym->IsExternal() || sym->GetType() != SymbolType::DESTRUCTOR)
			continue;
		CompileFunction(compiler, lang, i, lines);
	}

	ehs::Console::Write_8("  Compiling functions...");
	ehs::UInt_64 mainSymIndex = symCount; /* invalid */
	for (ehs::UInt_64 i = 0; i < symCount; ++i)
	{
		Symbol *sym = &(*compiler->GetSymbols())[i];
		if (sym->IsExternal() || (sym->GetType() != SymbolType::FUNCTION && sym->GetType() != SymbolType::METHOD))
			continue;
		if (sym->IsPure())
			continue;

		ehs::Str_8 name = sym->GetName();
		CompileFunction(compiler, lang, i, lines);

		// Entry must be global (outside any namespace / scope). Identifier comes from the compiler.
		if (name == compiler->GetEntryPointName())
			mainSymIndex = i;
	}

	if (executable)
	{
		if (mainSymIndex >= compiler->GetSymbols()->Size())
		{
			LangErr("No global entry function found. The entry must be declared outside any namespace.");
			return {};
		}

		PatchCallRel(text, startCallAt, (*compiler->GetSymbols())[mainSymIndex].GetAddress());
	}

	/* Last, because the code above decides which imported classes need a table. */
	EmitVTableInitFunction(compiler, text);

	if (g_codegenFailed || compiler->HasFailed())
	{
		ClearErrorLine();
		LangErr("Code generation failed.");
		return {};
	}

	if (!text->Size())
	{
		if (compiler->GetMode() == CompileMode::Library && compiler->GetTemplateSource().Size())
			return {};
		LangErr("No machine code produced.");
		return {};
	}

	CollectDebugTypes(compiler, lang);

	ehs::Vector<ehs::Byte> machineCode;
	machineCode.Push(&(*text)[0], text->Size());
	return machineCode;
}