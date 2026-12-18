#include "arctyxLang/ArctyxCompiler.h"
#include "arctyxLang/EmitArch.h"

#include "arctyx/compiler/Target.h"

#include <ehs/io/Console.h>
#include <ehs/io/File.h>

#include "arctyx/compiler/Scope.h"
#include "arctyx/linker/ArctyxLib.h"

#include <cstdlib>
#include <cstring>

ehs::UInt_64 ParseLiteral(const Token &token, bool &ok);
ehs::UInt_64 FindBodyEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 startLine);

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

bool HasArcExtension(const ehs::Str_8 &path)
{
	if (path.Size() < 4)
		return false;

	ehs::Str_8 tail(&path[path.Size() - 4], 4);
	return tail.GetLower() == ".arc";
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
	if (!HasArcExtension(path))
		path += ".arc";

	if (path.Size() && path[0] == '/')
		return path;

	ehs::Str_8 dir = DirectoryOf(fromFile);
	return dir + path;
}

ehs::Str_8 ResolveLibraryPath(const ehs::Str_8 &fromFile, const ehs::Str_8 &libraryPath)
{
	ehs::Str_8 path = libraryPath;
	if (!HasArclibExtension(path))
		path += ".arclib";

	if (path.Size() && path[0] == '/')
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
	const ehs::Str_8 &filePath, ehs::Str_8 &outPath)
{
	ehs::UInt_64 q0 = trim + directive.Size();
	while (q0 < line.Size() && (line[q0] == ' ' || line[q0] == '\t'))
		++q0;

	if (q0 >= line.Size() || line[q0] != '"')
	{
		EHS_LOG(ehs::LogType::ERR, 0, "Invalid " + directive + " in \"" + filePath + "\".");
		return false;
	}

	++q0;
	ehs::UInt_64 q1 = q0;
	while (q1 < line.Size() && line[q1] != '"')
		++q1;

	if (q1 >= line.Size())
	{
		EHS_LOG(ehs::LogType::ERR, 0, "Unterminated " + directive + " path in \"" + filePath + "\".");
		return false;
	}

	outPath = ehs::Str_8(&line[q0], q1 - q0);
	return true;
}

/* Expand #include/#library into out. Maps each emitted line to filePath:origLine for DWARF. */
bool AppendIncludes(Compiler *compiler, const ehs::Str_8 &filePath, const ehs::Str_8 &code, ehs::Str_8 &out)
{
	if (!compiler->AddIncluded(filePath))
		return true;

	const ehs::UInt_32 fileIndex = compiler->IsDebugEnabled()
		? compiler->GetDebugInfo().AddFile(filePath)
		: 1;
	ehs::UInt_32 origLine = 0;
	ehs::UInt_64 lineStart = 0;

	for (ehs::UInt_64 i = 0; i <= code.Size(); ++i)
	{
		if (i < code.Size() && code[i] != '\n')
			continue;

		ehs::Str_8 line(&code[lineStart], i - lineStart);

		ehs::UInt_64 trim = 0;
		while (trim < line.Size() && (line[trim] == ' ' || line[trim] == '\t'))
			++trim;

		const ehs::Str_8 includeDir = "#include";
		const ehs::Str_8 libraryDir = "#library";

		if (MatchDirective(line, trim, libraryDir))
		{
			ehs::Str_8 libraryName;
			if (!ParseDirectivePath(line, trim, libraryDir, filePath, libraryName))
				return false;

			ehs::Str_8 libraryPath = ResolveLibraryPath(filePath, libraryName);
			TargetOS libOs = Target::DetectFromPath(libraryPath);
			if (!Target::RequireTargetMatch(libOs, compiler->GetTargetOS(), libraryPath))
				return false;

			if (!compiler->HasIncluded(libraryPath))
			{
				compiler->AddIncluded(libraryPath);

				ArctyxLib lib;
				if (!lib.ReadFile(libraryPath))
				{
					EHS_LOG(ehs::LogType::ERR, 0, "Could not open library \"" + libraryPath + "\".");
					return false;
				}

				compiler->AddLibrary((ArctyxLib &&)lib);
			}
		}
		else if (MatchDirective(line, trim, includeDir))
		{
			ehs::Str_8 includeName;
			if (!ParseDirectivePath(line, trim, includeDir, filePath, includeName))
				return false;

			ehs::Str_8 includePath = ResolveIncludePath(filePath, includeName);
			TargetOS incOs = Target::DetectFromPath(includePath);
			if (!Target::RequireTargetMatch(incOs, compiler->GetTargetOS(), includePath))
				return false;

			if (!compiler->HasIncluded(includePath))
			{
				ehs::File includeFile(includePath, ehs::Mode::READ, ehs::Disposition::OPEN);
				if (!includeFile.Size())
				{
					includeFile.Release();
					EHS_LOG(ehs::LogType::ERR, 0, "Could not open include \"" + includePath + "\".");
					return false;
				}

				ehs::Str_8 includeCode = includeFile.ReadStr_8(includeFile.Size());
				includeFile.Release();

				if (!AppendIncludes(compiler, includePath, includeCode, out))
					return false;
			}
		}
		else
		{
			++origLine;
			/* Tokenizer collapses consecutive EOLs (blank lines and //–only
			   lines become a single EOL). Mirror that in sourceMap or Main.arc
			   line numbers shift and the editor highlights the wrong line. */
			ehs::UInt_64 wt = 0;
			while (wt < line.Size() && (line[wt] == ' ' || line[wt] == '\t' || line[wt] == '\r'))
				++wt;
			bool skipMap = wt >= line.Size();
			if (!skipMap && wt + 1 < line.Size() && line[wt] == '/' && line[wt + 1] == '/')
				skipMap = true;
			if (!skipMap && compiler->IsDebugEnabled())
				compiler->GetDebugInfo().MapConcatLine(fileIndex, origLine);
			out += line;
			out += "\n";
		}

		lineStart = i + 1;
	}

	return true;
}

ehs::Str_8 ProcessIncludes(Compiler *compiler, const ehs::Str_8 &filePath, const ehs::Str_8 &code)
{
	ehs::Str_8 result;
	if (!AppendIncludes(compiler, filePath, code, result))
		return {};
	return result;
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
        || *c == '+' || (*c >= '-' && *c <= '/') || (*c >= '#' && *c <= '&') || (*c >= '<' && *c <= '@'))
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
	const ehs::Str_8 loweredVal = value.GetLower();

	for (ehs::UInt_64 i = 0; i < keywords.Size(); ++i)
		if (loweredVal == keywords[i])
			return true;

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

bool IsNumberOrFloatChar(const ehs::Char_8 *c, const ehs::Char_8 *start)
{
	if (*c >= '0' && *c <= '9')
		return true;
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

void ParseOperator(ehs::Vector<Token>& tokens, const ehs::Array<ehs::Char_8> &eols, ehs::Char_8 **start, ehs::Char_8 **i,
	ehs::SInt_64 parenDepth)
{
	const bool isBreak = IsLineBreakEOL(eols, *i, parenDepth);
	const bool isSemiInside = IsEOL(eols, *i) && **i == ';' && parenDepth > 0;
    if (const bool isSpace = **i == ' ', isEnd = *i != *start && !IsOperator(*i); isBreak || isSemiInside || isSpace || isEnd)
    {
        if (*i - *start > 1)
            tokens.Push({TokenT::COMPOUND_OPERATOR, ehs::Str_8(*start, *i - *start)});
        else
            tokens.Push({TokenT::UNARY_OPERATOR, ehs::Str_8(*start, *i - *start)});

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
        else if (text.GetLower() == "true" || text.GetLower() == "false")
            tokens.Push({TokenT::BOOLEAN, text});
        else if (tokens.Size())
        {
        	if (tokens[tokens.End()].GetType() == TokenT::IDENTIFIER)
        		tokens[tokens.End()].SetType(TokenT::TYPE);

	        tokens.Push({TokenT::IDENTIFIER, text});
        }
        else
    	{
    		ehs::Console::Write_8("Error Line " + ehs::Str_8::FromNum(line) + ": " + text);

        	return false;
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

bool LoadHeapUnit(Compiler *compiler, const ehs::Str_8 &sourcePath, ehs::Str_8 &outCode)
{
	ehs::Str_8 heapName = compiler->GetHeapPath();
	if (!heapName.Size())
		heapName = Target::DefaultHeapPath(compiler->GetTargetOS());

	ehs::Str_8 heapPath = ResolveIncludePath(sourcePath, heapName);
	TargetOS heapOs = Target::DetectFromPath(heapPath);
	if (!Target::RequireTargetMatch(heapOs, compiler->GetTargetOS(), heapPath))
		return false;

	if (compiler->HasIncluded(heapPath))
	{
		outCode = {};
		return true;
	}

	ehs::File heapFile(heapPath, ehs::Mode::READ, ehs::Disposition::OPEN);
	if (!heapFile.Size())
	{
		heapFile.Release();
		EHS_LOG(ehs::LogType::ERR, 0, "Could not open heap unit \"" + heapPath + "\".");
		return false;
	}

	ehs::Str_8 heapCode = heapFile.ReadStr_8(heapFile.Size());
	heapFile.Release();
	outCode = ProcessIncludes(compiler, heapPath, heapCode);
	return true;
}

ehs::Vector<Token> CompileIntoTokens(Compiler *compiler, const Language *lang, const ehs::Str_8 &code)
{
	ehs::UInt_64 line = 0;

    ehs::Vector<Token> tokens;

	ehs::Str_8 sourcePath = compiler->GetSourcePath();
	if (!sourcePath.Size())
		sourcePath = "<input>";

	ehs::Str_8 processed;
	if (compiler->GetMode() == CompileMode::Executable)
	{
		ehs::Str_8 heapUnit;
		if (!LoadHeapUnit(compiler, sourcePath, heapUnit))
			return {};
		processed += heapUnit;
		/* Do not append an extra blank line — it desyncs DWARF sourceMap vs SplitLines. */
	}

	ehs::Str_8 mainUnit = ProcessIncludes(compiler, sourcePath, code);
	if (!mainUnit.Size() && code.Size())
	{
		EHS_LOG(ehs::LogType::ERR, 0, "Include processing failed.");
		return {};
	}
	processed += mainUnit;

    const ehs::Array<ehs::Char_8> eols = lang->GetEOLs();
    const ehs::Array<Primitive> primitives = lang->GetPrimitives();
    const ehs::Array<ehs::Str_8> keywords = lang->GetKeywords();
    const ehs::Array<Operator> operators = lang->GetOperators();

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
				EHS_LOG(ehs::LogType::ERR, 0, "Unterminated string literal.");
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
				EHS_LOG(ehs::LogType::ERR, 0, "Unterminated character literal.");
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
				EHS_LOG(ehs::LogType::ERR, 0, "Characters cannot extend to more than one.");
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
            }

            start = ++i;
        }
        else
            start = ++i;
    }

    EHS_LOG_SUCCESS();

    return tokens;
}

ehs::Vector<ehs::Array<Token>> SplitLines(const ehs::Vector<Token>& tokens)
{
    ehs::Vector<ehs::Array<Token>> result;

    for (ehs::UInt_64 i = 0, start = 0; i < tokens.Size(); ++i)
    {
        if (tokens[i].GetType() != TokenT::EOL)
            continue;

        result.Push(ehs::Array<Token>(&tokens[start], i - start));

        start = i + 1;
    }

    return result;
}

bool IsFunction(const ehs::Array<Token>& line)
{
	if (!line.Size())
		return true;

    for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
        if ((line[i].GetType() == TokenT::SEPARATOR && line[i].GetValue() == ",") ||
            (i + 1 < line.Size() && line[i].GetType() == TokenT::TYPE && line[i + 1].GetType() == TokenT::IDENTIFIER) ||
            (i + 2 < line.Size() && line[i].GetType() == TokenT::TYPE && line[i + 1].GetType() == TokenT::UNARY_OPERATOR) && line[i + 2].GetType() == TokenT::IDENTIFIER)
            return true;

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

void FillFunctionSignature(Symbol &symbol, const ehs::Array<Token> &line)
{
	if (line.Size() && line[0].GetType() == TokenT::TYPE)
		symbol.SetValueType(line[0].GetValue());
	else if (symbol.GetType() == SymbolType::CONSTRUCTOR)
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
		if (line[i].GetType() != TokenT::TYPE)
			continue;

		ehs::Str_8 typeName = line[i].GetValue();
		bool isPtr = false;
		ehs::UInt_64 j = i + 1;
		if (j < close && line[j].GetValue() == "*")
		{
			isPtr = true;
			++j;
		}

		if (j >= close || line[j].GetType() != TokenT::IDENTIFIER)
			continue;

		symbol.AddParam({(ehs::Str_8 &&)typeName, line[j].GetValue(), isPtr});
		i = j;
	}
}

void ParseGlobalSymbols(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines)
{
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

	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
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

		if (line.Size() < 2)
			continue;

		// Extern "dll" Type Name(...)  /  Extern Type Name(...)
		if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "extern")
		{
			ehs::UInt_64 at = 1;
			ehs::Str_8 dll;
			if (at < line.Size() && line[at].GetType() == TokenT::STRING)
			{
				dll = line[at].GetValue();
				++at;
			}

			/* Extern Type Name(...)  or  Extern Type *Name(...) */
			ehs::UInt_64 nameAt = 0;
			ehs::UInt_64 typeAt = at;
			if (at + 2 < line.Size() && line[at].GetType() == TokenT::TYPE &&
				line[at + 1].GetType() == TokenT::IDENTIFIER && line[at + 2].GetValue() == "(")
			{
				nameAt = at + 1;
			}
			else if (at + 3 < line.Size() && line[at].GetType() == TokenT::TYPE &&
				line[at + 1].GetValue() == "*" && line[at + 2].GetType() == TokenT::IDENTIFIER &&
				line[at + 3].GetValue() == "(")
			{
				nameAt = at + 2;
			}
			if (nameAt)
			{
				ehs::Str_8 name = line[nameAt].GetValue();
				Symbol fn(SymbolType::FUNCTION, (ehs::Str_8 &&)name, i);
				FillFunctionSignature(fn, ehs::Array<Token>(&line[typeAt], line.Size() - typeAt));
				fn.SetExternal(true);
				if (dll.Size())
					fn.SetParentName((ehs::Str_8 &&)dll);
				compiler->AddSymbol((Symbol &&)fn);
			}
			continue;
		}

		/* Const Type name = number → immediate (like enum members). */
		if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "const" &&
			line.Size() >= 5 && line[1].GetType() == TokenT::TYPE && line[2].GetType() == TokenT::IDENTIFIER &&
			line[3].GetValue() == "=" && line[4].GetType() == TokenT::NUMBER)
		{
			if (currentScope->IsValid() && currentScope->GetType() != ScopeType::FUNCTION &&
				currentScope->GetType() != ScopeType::METHOD && currentScope->GetType() != ScopeType::CONSTRUCTOR)
			{
				bool ok = false;
				ehs::UInt_64 val = ParseLiteral(line[4], ok);
				if (ok)
				{
					ehs::Str_8 name = currentScope->ToStr() + line[2].GetValue();
					Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)name, i);
					var.SetValueType(line[1].GetValue());
					var.SetSize(val);
					var.SetAddress(18446744073709551615ull);
					compiler->AddSymbol((Symbol &&)var);
				}
			}
			else if (!currentScope->IsValid())
			{
				bool ok = false;
				ehs::UInt_64 val = ParseLiteral(line[4], ok);
				if (ok)
				{
					Symbol var(SymbolType::VARIABLE, line[2].GetValue(), i);
					var.SetValueType(line[1].GetValue());
					var.SetSize(val);
					var.SetAddress(18446744073709551615ull);
					compiler->AddSymbol((Symbol &&)var);
				}
			}
		}
		else if (line[0].GetType() == TokenT::TYPE)
		{
			/* Type Name(...)  or  Type *Name(...) */
			ehs::UInt_64 nameAt = 0;
			ehs::UInt_64 openAt = 0;
			if (line.Size() >= 3 && line[1].GetType() == TokenT::IDENTIFIER && line[2].GetValue() == "(")
			{
				nameAt = 1;
				openAt = 2;
			}
			else if (line.Size() >= 4 && line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER &&
				line[3].GetValue() == "(")
			{
				nameAt = 2;
				openAt = 3;
			}

			if (nameAt && openAt &&
				line[line.End()].GetType() == TokenT::ENCAPSULATOR && line[line.End()].GetValue() == ")" &&
				IsFunction({&line[openAt + 1], line.Size() - openAt - 2}))
			{
				ehs::Str_8 bare = line[nameAt].GetValue();
				ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + bare : bare;
				Symbol fn(SymbolType::FUNCTION, (ehs::Str_8 &&)name, i);
				FillFunctionSignature(fn, line);
				compiler->AddSymbol((Symbol &&)fn);

				if (!rootScope.IsValid())
				{
					rootScope = Scope(bare, ScopeType::FUNCTION);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(bare, ScopeType::FUNCTION);
					pushDeclScope();
				}
			}
			else if (line[1].GetType() == TokenT::IDENTIFIER)
			{
				ehs::Str_8 typeName = line[0].GetValue();
				if (currentScope->IsValid())
				{
					if (currentScope->GetType() == ScopeType::CLASS || currentScope->GetType() == ScopeType::STRUCTURE)
					{
						Symbol member(SymbolType::MEMBER, currentScope->ToStr() + line[1].GetValue(), i);
						member.SetValueType((ehs::Str_8 &&)typeName);
						compiler->AddSymbol((Symbol &&)member);
					}
					else if (currentScope->GetType() != ScopeType::FUNCTION && currentScope->GetType() != ScopeType::METHOD &&
						currentScope->GetType() != ScopeType::CONSTRUCTOR)
					{
						Symbol var(SymbolType::VARIABLE, currentScope->ToStr() + line[1].GetValue(), i);
						var.SetValueType((ehs::Str_8 &&)typeName);
						compiler->AddSymbol((Symbol &&)var);
					}
				}
				else
				{
					Symbol var(SymbolType::VARIABLE, line[1].GetValue(), i);
					var.SetValueType((ehs::Str_8 &&)typeName);
					compiler->AddSymbol((Symbol &&)var);
				}
			}
		}
		else if (line[0].GetType() == TokenT::KEYWORD && line.Size() >= 2 && line[1].GetType() == TokenT::IDENTIFIER)
		{
			ehs::Str_8 kw = line[0].GetValue().GetLower();
			if (kw == "namespace")
			{
				if (!rootScope.IsValid())
				{
					rootScope = Scope(line[1].GetValue(), ScopeType::NAMESPACE);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(line[1].GetValue(), ScopeType::NAMESPACE);
					pushDeclScope();
				}
			}
			else if (kw == "class")
			{
				ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + line[1].GetValue() : line[1].GetValue();
				Symbol cls(SymbolType::CLASS, (ehs::Str_8 &&)name, i);

				// Class Name : Parent
				if (line.Size() >= 4 && line[2].GetValue() == ":" &&
					(line[3].GetType() == TokenT::IDENTIFIER || line[3].GetType() == TokenT::TYPE))
				{
					ehs::Str_8 parent = line[3].GetValue();
					if (currentScope->IsValid() && !parent.Contains("::") && !parent.Contains("."))
						parent = currentScope->ToStr() + parent;
					cls.SetParentName((ehs::Str_8 &&)parent);
				}

				compiler->AddSymbol((Symbol &&)cls);

				if (!rootScope.IsValid())
				{
					rootScope = Scope(line[1].GetValue(), ScopeType::CLASS);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(line[1].GetValue(), ScopeType::CLASS);
					pushDeclScope();
				}
			}
			else if (kw == "struct")
			{
				if (currentScope->IsValid())
					compiler->AddSymbol({SymbolType::STRUCTURE, currentScope->ToStr() + line[1].GetValue(), i});
				else
					compiler->AddSymbol({SymbolType::STRUCTURE, line[1].GetValue(), i});

				if (!rootScope.IsValid())
				{
					rootScope = Scope(line[1].GetValue(), ScopeType::STRUCTURE);
					pushDeclScope();
				}
				else
				{
					currentScope = currentScope->AddChild(line[1].GetValue(), ScopeType::STRUCTURE);
					pushDeclScope();
				}
			}
			else if (kw == "enum")
			{
				/* Enum Name { A  B = 5  C } → UInt_64 constants in .data */
				ehs::Str_8 enumName = currentScope->IsValid() ? currentScope->ToStr() + line[1].GetValue()
					: line[1].GetValue();
				ehs::UInt_64 bodyStart = i;
				bool opens = false;
				for (ehs::UInt_64 t = 2; t < line.Size(); ++t)
					if (line[t].GetValue() == "{")
						opens = true;
				if (!opens && i + 1 < lines.Size() && lines[i + 1].Size() && lines[i + 1][0].GetValue() == "{")
					bodyStart = i + 1;
				ehs::UInt_64 bodyEnd = FindBodyEnd(lines, bodyStart);
				ehs::UInt_64 nextVal = 0;
				for (ehs::UInt_64 bi = bodyStart + 1; bi < bodyEnd; ++bi)
				{
					const ehs::Array<Token> &bl = lines[bi];
					if (!bl.Size() || bl[0].GetType() != TokenT::IDENTIFIER)
						continue;
					ehs::Str_8 memName = enumName + "::" + bl[0].GetValue();
					ehs::UInt_64 val = nextVal;
					if (bl.Size() >= 3 && bl[1].GetValue() == "=" && bl[2].GetType() == TokenT::NUMBER)
					{
						bool ok = false;
						val = ParseLiteral(bl[2], ok);
						if (!ok)
							val = nextVal;
					}
					nextVal = val + 1;
					Symbol var(SymbolType::VARIABLE, (ehs::Str_8 &&)memName, bi);
					var.SetValueType(ehs::Str_8("UInt_64"));
					/* Stash enum value in size until CompileGlobalSymbol; address set later. */
					var.SetSize(val);
					var.SetAddress(18446744073709551615ull); /* mark as enum const */
					compiler->AddSymbol((Symbol &&)var);
				}
				i = bodyEnd;
			}
		}
		else if (currentScope->GetType() == ScopeType::CLASS && line[0].GetType() == TokenT::IDENTIFIER && IsFunction({&line[1], line.Size() - 1}))
		{
			ehs::Str_8 name = currentScope->IsValid() ? currentScope->ToStr() + line[0].GetValue() : line[0].GetValue();
			Symbol ctor(SymbolType::CONSTRUCTOR, (ehs::Str_8 &&)name, i);
			FillFunctionSignature(ctor, line);
			compiler->AddSymbol((Symbol &&)ctor);

			if (!rootScope.IsValid())
			{
				rootScope = Scope(line[0].GetValue(), ScopeType::CONSTRUCTOR);
				pushDeclScope();
			}
			else
			{
				currentScope = currentScope->AddChild(line[0].GetValue(), ScopeType::CONSTRUCTOR);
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
};

LocalVar *FindLocal(ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	/* Most recent declaration wins (block shadowing). Braced scopes pop locals on exit. */
	for (ehs::UInt_64 i = locals.Size(); i > 0; --i)
		if (locals[i - 1].name == name)
			return &locals[i - 1];

	return nullptr;
}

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

/* Match short name to mangled symbol: exact, or final "::name" / ".name" component only. */
bool SymbolNameMatches(const ehs::Str_8 &full, const ehs::Str_8 &name)
{
	if (full == name)
		return true;
	if (NameEndsWith(full, ehs::Str_8("::") + name) || NameEndsWith(full, ehs::Str_8(".") + name))
		return true;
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

Symbol *FindClassByName(Compiler *compiler, const ehs::Str_8 &typeName)
{
	Symbol *exact = compiler->GetSymbol(SymbolType::CLASS, typeName);
	if (exact)
		return exact;

	exact = compiler->GetSymbol(SymbolType::STRUCTURE, typeName);
	if (exact)
		return exact;

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::CLASS && sym->GetType() != SymbolType::STRUCTURE)
			continue;

		ehs::Str_8 name = sym->GetName();
		if (name == typeName || NameEndsWith(name, "::" + typeName) || NameEndsWith(name, "." + typeName))
			return sym;
	}

	return nullptr;
}

Symbol *FindMemberInTypeOnly(Compiler *compiler, const ehs::Str_8 &typeName, const ehs::Str_8 &memberName)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::MEMBER)
			continue;

		if (!sym->GetName().Contains(typeName))
			continue;

		// Prefer exact class scope: Type.member or Type::... ending with .member
		ehs::Str_8 shortName = MemberShortName(sym->GetName());
		if (shortName != memberName)
			continue;

		ehs::Str_8 prefix = typeName + ".";
		if (sym->GetName() == typeName + "." + memberName || NameEndsWith(sym->GetName(), prefix + memberName) ||
			sym->GetName().Contains(typeName))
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
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::CONSTRUCTOR)
			continue;

		if (sym->GetName().Contains(className))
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

bool IsOwnMemberOf(const ehs::Str_8 &memberFullName, const ehs::Str_8 &typeName)
{
	ehs::Str_8 exact = typeName + "." + MemberShortName(memberFullName);
	if (memberFullName == exact)
		return true;

	// ehs::test::Bar.enabled — typeName may be ehs::test::Bar
	if (NameEndsWith(memberFullName, ehs::Str_8(".") + MemberShortName(memberFullName)))
	{
		ehs::UInt_64 cut = 0;
		for (ehs::UInt_64 i = 0; i < memberFullName.Size(); ++i)
			if (memberFullName[i] == '.')
				cut = i;
		ehs::Str_8 owner(&memberFullName[0], cut);
		return owner == typeName || NameEndsWith(owner, typeName) || NameEndsWith(typeName, owner);
	}

	return false;
}

void LayoutTypeMembers(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	Symbol *typeSym, ehs::Array<ehs::UInt_64> &laidOut)
{
	for (ehs::UInt_64 i = 0; i < laidOut.Size(); ++i)
		if (laidOut[i] == typeSym->GetId())
			return;

	if (typeSym->GetParentName().Size())
	{
		Symbol *parent = FindClassByName(compiler, typeSym->GetParentName());
		if (parent)
			LayoutTypeMembers(compiler, lang, lines, parent, laidOut);
	}

	laidOut.Push(typeSym->GetId());

	ehs::UInt_64 offset = 0;
	const bool isClass = typeSym->GetType() == SymbolType::CLASS;

	// Classes reserve a leading type-id word for reflection / polymorphism.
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

		ehs::Array<Token> line = lines[member->GetLine()];
		ehs::UInt_8 size = 1;
		if (line.Size() && line[0].GetType() == TokenT::TYPE)
			size = PrimitiveSize(lang, line[0].GetValue());

		if (size > 1)
		{
			ehs::UInt_64 rem = offset % size;
			if (rem)
				offset += size - rem;
		}

		member->SetAddress(offset);
		member->SetSize(size);
		offset += size;
	}

	typeSym->SetSize(offset ? offset : (isClass ? 8 : 1));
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

		LayoutTypeMembers(compiler, lang, lines, typeSym, laidOut);
	}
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

// movabs rdx, imm64; mov [rax], rdx
void EmitStoreTypeIdAtRax(Section *sect, ehs::UInt_64 typeId)
{
	if (EmitIsAArch64()) { A64_EmitStoreTypeIdAtX0(sect, typeId); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0xBA);
	EmitU64(sect, typeId);
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x89);
	EmitU8(sect, 0x10); // mov [rax], rdx
}

// mov rax, [rax]  (load type id from object)
void EmitLoadTypeIdFromRax(Section *sect)
{
	if (EmitIsAArch64()) { A64_EmitLoadTypeIdFromX0(sect); return; }
	EmitU8(sect, 0x48);
	EmitU8(sect, 0x8B);
	EmitU8(sect, 0x00);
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
		return v.ToDecimal<ehs::UInt_64>();
	}

	if (token.GetType() == TokenT::BOOLEAN)
		return token.GetValue().GetLower() == "true" ? 1 : 0;

	ok = false;
	return 0;
}

ehs::UInt_8 PrimitiveSize(const Language *lang, const ehs::Str_8 &typeName)
{
	const Primitive *primitive = lang->GetPrimitive(typeName);
	if (!primitive)
		return 1;

	ehs::UInt_8 depth = primitive->GetByteDepth();
	return depth ? depth : 1;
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

ehs::UInt_8 PointeeSize(const Language *lang, const LocalVar *local)
{
	if (!local)
		return 1;

	if (local->typeName == "*" || local->typeName == "*[]" || local->typeName == "[]")
		return 1;

	if (local->typeName.Size())
	{
		ehs::UInt_8 prim = PrimitiveSize(lang, local->typeName);
		if (prim && local->size == 8)
			return prim;
	}

	if (local->size > 1 && !local->typeName.Size())
		return 1; // stack byte buffer

	return 1;
}

bool LocalIsPointerLike(const LocalVar *local)
{
	if (!local)
		return false;
	/* Stack buffers use typeName "[]" — never treat as pointer (len==8 LEA trap). */
	if (local->typeName == "[]")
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

bool EmitLoadDerefToRax(Section *text, const Language *lang, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &name)
{
	LocalVar *local = FindLocal(locals, name);
	if (!local || !LocalIsPointerLike(local))
		return false;

	EmitLoadLocalRax64(text, local->offset);
	ehs::UInt_8 elem = PointeeSize(lang, local);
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
Symbol *FindGlobalVariable(Compiler *compiler, const ehs::Str_8 &name);
bool EmitLoadGlobalToRax(Compiler *compiler, Section *text, Symbol *global);
bool EmitLoadGlobalAddrToRax(Compiler *compiler, Section *text, Symbol *global);
bool GlobalIsByteArray(Symbol *global);
bool EmitStoreRaxToGlobal(Compiler *compiler, Section *text, Symbol *global);
bool CollectCallArgs(const ehs::Array<Token> &line, ehs::UInt_64 open, ehs::UInt_64 close,
	ehs::Vector<ehs::Vector<Token>> &outArgs);
bool EmitFunctionCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	Symbol *fn, const ehs::Vector<ehs::Vector<Token>> &args);
bool EmitArgExprToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Vector<Token> &arg);
bool CompileExpressionToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr);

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

	ehs::UInt_8 elem = 1;
	if (local)
	{
		elem = PointeeSize(lang, local);
		if (LocalIsPointerLike(local))
		{
			EmitLoadLocalRax64(text, local->offset);
		}
		else if (local->typeName == "[]" || (local->size >= 1 && !local->typeName.Size()))
		{
			/* Stack buffer (incl. Char_8 name[] = "..." and empty ""). */
			EmitU8(text, 0x48); EmitU8(text, 0x8D);
			EmitRbpDisp(text, 0, local->offset);
			elem = 1;
		}
		else
			return false;
	}
	else if (GlobalIsByteArray(global))
	{
		if (!EmitLoadGlobalAddrToRax(compiler, text, global))
			return false;
		elem = 1;
	}
	else
		return false;

	if (ok)
	{
		ehs::UInt_64 byteOff = indexLit * elem;
		if (byteOff)
		{
			EmitU8(text, 0x48); EmitU8(text, 0x05); EmitU32(text, (ehs::UInt_32)byteOff); // add rax, imm32
		}
	}
	else
	{
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax (base)
		if (indexLocal)
			EmitLoadLocalZx(text, indexLocal->offset, (ehs::UInt_8)indexLocal->size);
		else if (!EmitLoadGlobalToRax(compiler, text, indexGlobal))
			return false;
		if (elem > 1)
		{
			EmitU8(text, 0x69); EmitU8(text, 0xC0); EmitU32(text, elem); // imul eax, eax, elem
		}
		EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC1); // add rcx, rax
		EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC8); // mov rax, rcx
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

	ehs::UInt_8 elem = 1;
	if (local)
	{
		elem = PointeeSize(lang, local);
		if (local->typeName == "[]" || (local->size >= 1 && !local->typeName.Size()))
			elem = 1;
	}
	else if (GlobalIsByteArray(global))
		elem = 1;
	else
		return false;

	/* Evaluate index into rax, spill to rcx. */
	if (!CompileExpressionToRax(compiler, text, lang, locals, indexExpr))
		return false;
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax (index)

	if (local && LocalIsPointerLike(local))
		EmitLoadLocalRax64(text, local->offset);
	else if (local && (local->typeName == "[]" || (local->size >= 1 && !local->typeName.Size())))
	{
		EmitU8(text, 0x48); EmitU8(text, 0x8D);
		EmitRbpDisp(text, 0, local->offset);
	}
	else if (global && GlobalIsByteArray(global))
	{
		if (!EmitLoadGlobalAddrToRax(compiler, text, global))
			return false;
	}
	else
		return false;

	if (elem > 1)
	{
		EmitU8(text, 0x48); EmitU8(text, 0x69); EmitU8(text, 0xC9); EmitU32(text, elem); // imul rcx, rcx, elem
	}
	EmitU8(text, 0x48); EmitU8(text, 0x01); EmitU8(text, 0xC8); // add rax, rcx
	return true;
}

bool EmitLoadIndexToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Str_8 &name, const Token &indexTok)
{
	LocalVar *local = FindLocal(locals, name);
	Symbol *global = local ? nullptr : FindGlobalVariable(compiler, name);
	if (!local && !global)
		return false;

	ehs::UInt_8 elem = 1;
	if (local)
	{
		elem = PointeeSize(lang, local);
		if (local->typeName == "[]" || (!LocalIsPointerLike(local) && local->size >= 1 && !local->typeName.Size()))
			elem = 1;
	}
	else if (!GlobalIsByteArray(global))
		return false;

	if (!EmitEffectiveAddressToRax(compiler, text, lang, locals, name, indexTok))
		return false;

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
static bool g_fnCompileFailed = false;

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

bool CompileExpressionToRax(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &expr)
{
	if (!expr.Size())
		return false;

	// C-style cast: (Type)expr  /  (Type *)expr
	if (expr.Size() >= 4 && expr[0].GetValue() == "(")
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
			ehs::UInt_64 inner = (ehs::UInt_64)close - 1;
			bool ptrCast = false;
			bool valueCast = false;
			ehs::Str_8 castType;

			if (inner == 1 &&
				(expr[1].GetType() == TokenT::TYPE || expr[1].GetType() == TokenT::IDENTIFIER))
			{
				castType = expr[1].GetValue();
				valueCast = lang && lang->GetPrimitive(castType);
			}
			else if (inner == 2 &&
				(expr[1].GetType() == TokenT::TYPE || expr[1].GetType() == TokenT::IDENTIFIER) &&
				expr[2].GetValue() == "*")
			{
				castType = expr[1].GetValue();
				ptrCast = true;
			}

			if ((ptrCast || valueCast) && (ehs::UInt_64)close + 1 < expr.Size())
			{
				ehs::Array<Token> operand(&expr[(ehs::UInt_64)close + 1],
					expr.Size() - (ehs::UInt_64)close - 1);
				if (!CompileExpressionToRax(compiler, text, lang, locals, operand))
					return false;

				if (valueCast)
				{
					ehs::UInt_8 size = PrimitiveSize(lang, castType);
					if (size == 1)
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

	// *ptr
	if (expr.Size() == 2 && expr[0].GetValue() == "*" && expr[1].GetType() == TokenT::IDENTIFIER)
	{
		if (!lang)
			return false;
		return EmitLoadDerefToRax(text, lang, locals, expr[1].GetValue());
	}

	// &local — address of a stack local (out-params, etc.)
	if (expr.Size() == 2 && expr[0].GetValue() == "&" && expr[1].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, expr[1].GetValue());
		if (!local)
		{
			EHS_LOG(ehs::LogType::ERR, 0, "Unknown local in &expr: " + expr[1].GetValue());
			return false;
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

	/* Qualified global / enum: Ns::Name, Ns.Name, or Enum::Member */
	if (expr.Size() == 3 && expr[0].GetType() == TokenT::IDENTIFIER &&
		(expr[1].GetValue() == "::" || expr[1].GetValue() == ":" || expr[1].GetValue() == ".") &&
		expr[2].GetType() == TokenT::IDENTIFIER)
	{
		/* Prefer call only when this form is a call site (handled later). Here it's a value. */
		ehs::Str_8 q = expr[0].GetValue() + "::" + expr[2].GetValue();
		Symbol *global = FindGlobalVariable(compiler, q);
		if (!global)
			global = FindGlobalVariable(compiler, expr[2].GetValue());
		if (global)
			return EmitLoadGlobalToRax(compiler, text, global);
		/* Not a known global — fall through (may be Ns.Func without '()' yet). */
	}
	/* Color: : : Green tokenized as four tokens if :: is two ':' */
	if (expr.Size() == 4 && expr[0].GetType() == TokenT::IDENTIFIER &&
		expr[1].GetValue() == ":" && expr[2].GetValue() == ":" &&
		expr[3].GetType() == TokenT::IDENTIFIER)
	{
		ehs::Str_8 q = expr[0].GetValue() + "::" + expr[3].GetValue();
		Symbol *global = FindGlobalVariable(compiler, q);
		if (global)
			return EmitLoadGlobalToRax(compiler, text, global);
		return false;
	}

	// ptr[index] / buf[index] — index may be a full expression
	if (expr.Size() >= 4 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "[" &&
		expr[expr.Size() - 1].GetValue() == "]")
	{
		if (!lang)
			return false;
		if (expr.Size() == 4)
			return EmitLoadIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), expr[2]);
		ehs::Array<Token> indexExpr(&expr[2], expr.Size() - 3);
		LocalVar *local = FindLocal(locals, expr[0].GetValue());
		Symbol *global = local ? nullptr : FindGlobalVariable(compiler, expr[0].GetValue());
		if (!local && !global)
			return false;
		ehs::UInt_8 elem = 1;
		if (local)
		{
			elem = PointeeSize(lang, local);
			if (local->typeName == "[]" || (local->size >= 1 && !local->typeName.Size()))
				elem = 1;
		}
		else if (!GlobalIsByteArray(global))
			return false;
		if (!EmitEffectiveAddressExprIndexToRax(compiler, text, lang, locals, expr[0].GetValue(), indexExpr))
			return false;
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
		bool ok = false;
		ehs::UInt_64 lit = ParseLiteral(expr[0], ok);
		if (ok)
		{
			if (lit > 0xFFFFFFFFull)
			{
				EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, lit);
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
				if (local->typeName == "[]")
				{
					EmitU8(text, 0x48); EmitU8(text, 0x8D);
					EmitRbpDisp(text, 0, local->offset);
					return true;
				}
				EmitLoadLocalZx(text, local->offset, local->size);
				return true;
			}

			Symbol *global = FindGlobalVariable(compiler, expr[0].GetValue());
			if (!global)
				return false;
			return EmitLoadGlobalToRax(compiler, text, global);
		}

		return false;
	}

	// Call expression: Func(...) / Ns.Func(...) — enables `x = Window.PumpWait(16)` etc.
	{
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0, nameEnd = 0;
		if (expr.Size() >= 4 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "." &&
			expr[3].GetValue() == "(")
		{
			callName = expr[0].GetValue() + "::" + expr[2].GetValue();
			nameEnd = 3;
		}
		else if (expr.Size() >= 2 && expr[0].GetType() == TokenT::IDENTIFIER && expr[1].GetValue() == "(")
		{
			callName = expr[0].GetValue();
			nameEnd = 1;
		}

		if (callName.Size() && nameEnd < expr.Size() && expr[nameEnd].GetValue() == "(")
		{
			open = nameEnd;
			if (MatchCallParens(expr, open, close))
			{
				/* Only treat as a pure call when ')' ends the expression.
				 * Otherwise `Foo() != 9` must fall through to binary-op split. */
				if (close + 1 == expr.Size())
				{
					Symbol *fn = FindFunctionByCallName(compiler, callName);
					if (!fn && callName.Contains("::"))
					{
						ehs::UInt_64 cut = 0;
						for (ehs::UInt_64 i = 0; i < callName.Size(); ++i)
							if (callName[i] == ':' && i + 1 < callName.Size() && callName[i + 1] == ':')
								cut = i + 2;
						fn = FindFunctionByCallName(compiler, ehs::Str_8(&callName[cut], callName.Size() - cut));
					}
					if (!fn)
						fn = FindFunctionByCallName(compiler, expr.Size() >= 3 ? expr[2].GetValue() : expr[0].GetValue());
					if (fn)
					{
						ehs::Vector<ehs::Vector<Token>> args;
						CollectCallArgs(expr, open, close, args);
						return EmitFunctionCall(compiler, text, lang, locals, fn, args);
					}
				}
			}
		}
	}

	auto opPrec = [](const ehs::Str_8 &op) -> ehs::SInt_32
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
	};

	// Split on rightmost lowest-precedence binary op (left-associative).
	ehs::SInt_32 bestPrec = 100;
	ehs::SInt_64 bestIdx = -1;
	ehs::SInt_32 depth = 0;
	for (ehs::UInt_64 i = 0; i < expr.Size(); ++i)
	{
		ehs::Str_8 v = expr[i].GetValue();
		if (v == "(" || v == "[")
			++depth;
		else if (v == ")" || v == "]")
			--depth;
		else if (depth == 0 && (expr[i].GetType() == TokenT::UNARY_OPERATOR || expr[i].GetType() == TokenT::COMPOUND_OPERATOR))
		{
			ehs::SInt_32 p = opPrec(v);
			if (p > 0 && p <= bestPrec)
			{
				bestPrec = p;
				bestIdx = (ehs::SInt_64)i;
			}
		}
	}

	if (bestIdx > 0 && (ehs::UInt_64)bestIdx + 1 < expr.Size())
	{
		ehs::Array<Token> lhs(&expr[0], (ehs::UInt_64)bestIdx);
		ehs::Array<Token> rhs(&expr[(ehs::UInt_64)bestIdx + 1], expr.Size() - (ehs::UInt_64)bestIdx - 1);
		ehs::Str_8 op = expr[(ehs::UInt_64)bestIdx].GetValue();

		bool wide = false;
		auto markWide = [&](const ehs::Array<Token> &side)
		{
			if (side.Size() == 1 && side[0].GetType() == TokenT::IDENTIFIER)
			{
				LocalVar *l = FindLocal(locals, side[0].GetValue());
				if (l && l->size == 8)
					wide = true;
			}
		};
		markWide(lhs);
		markWide(rhs);

		if (op == "&&")
		{
			if (!CompileExpressionToRax(compiler, text, lang, locals, lhs))
				return false;
			if (EmitIsAArch64()) A64_EmitTestX0(text); else { EmitU8(text, 0x85); EmitU8(text, 0xC0); }
			ehs::UInt_64 jzFalse = text->Size();
			EmitJzRel32(text, 0);

			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;
			if (EmitIsAArch64()) A64_EmitTestX0(text); else { EmitU8(text, 0x85); EmitU8(text, 0xC0); }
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
			if (EmitIsAArch64()) A64_EmitTestX0(text); else { EmitU8(text, 0x85); EmitU8(text, 0xC0); }
			ehs::UInt_64 jnzTrue = text->Size();
			EmitJnzRel32(text, 0);

			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;
			if (EmitIsAArch64()) A64_EmitTestX0(text); else { EmitU8(text, 0x85); EmitU8(text, 0xC0); }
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

		if (!CompileExpressionToRax(compiler, text, lang, locals, lhs))
			return false;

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

		auto sideIsFloat = [&](const ehs::Array<Token> &side) -> bool
		{
			if (side.Size() == 1 && side[0].GetType() == TokenT::NUMBER)
			{
				ehs::Str_8 v = side[0].GetValue();
				for (ehs::UInt_64 si = 0; si < v.Size(); ++si)
					if (v[si] == '.')
						return true;
			}
			if (side.Size() == 1 && side[0].GetType() == TokenT::IDENTIFIER)
			{
				LocalVar *fl = FindLocal(locals, side[0].GetValue());
				if (fl && (fl->typeName == "Float_32" || fl->typeName == "Float_64"))
					return true;
			}
			return false;
		};
		bool useFloat = sideIsFloat(lhs) || sideIsFloat(rhs);
		if (useFloat && (op == "+" || op == "-" || op == "*" || op == "/") && !EmitIsAArch64())
		{
			/* rax=lhs, rdx=rhs as Float_64 bit patterns → SSE2. */
			EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xC0); // movq xmm0, rax
			EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x6E); EmitU8(text, 0xCA); // movq xmm1, rdx
			if (op == "+") { EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x58); EmitU8(text, 0xC1); }
			else if (op == "-") { EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x5C); EmitU8(text, 0xC1); }
			else if (op == "*") { EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x59); EmitU8(text, 0xC1); }
			else { EmitU8(text, 0xF2); EmitU8(text, 0x0F); EmitU8(text, 0x5E); EmitU8(text, 0xC1); }
			EmitU8(text, 0x66); EmitU8(text, 0x48); EmitU8(text, 0x0F); EmitU8(text, 0x7E); EmitU8(text, 0xC0); // movq rax, xmm0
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
				EmitU8(text, 0x48); EmitU8(text, 0x31); EmitU8(text, 0xD2);
				EmitU8(text, 0x48); EmitU8(text, 0xF7); EmitU8(text, 0xF1);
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
			if (wide) { EmitU8(text, 0x48); EmitU8(text, 0xD3); EmitU8(text, 0xE8); }
			else { EmitU8(text, 0xD3); EmitU8(text, 0xE8); }
			return true;
		}

		if (wide) { EmitU8(text, 0x48); EmitU8(text, 0x39); EmitU8(text, 0xD0); }
		else { EmitU8(text, 0x39); EmitU8(text, 0xD0); }

		if (op == "==") { EmitSetccEax(text, 0x94); return true; }
		if (op == "!=") { EmitSetccEax(text, 0x95); return true; }
		if (op == "<")  { EmitSetccEax(text, 0x92); return true; }
		if (op == ">")  { EmitSetccEax(text, 0x97); return true; }
		if (op == "<=") { EmitSetccEax(text, 0x96); return true; }
		if (op == ">=") { EmitSetccEax(text, 0x93); return true; }
	}

	return false;
}

bool EmitBranchIfFalse(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	const ehs::Array<Token> &cond, ehs::UInt_64 &jzPatchAt)
{
	if (!CompileExpressionToRax(compiler, text, lang, locals, cond))
		return false;
	if (EmitIsAArch64())
		A64_EmitTestX0(text);
	else
	{
		EmitU8(text, 0x85); EmitU8(text, 0xC0); // test eax, eax
	}
	jzPatchAt = text->Size();
	EmitJzRel32(text, 0);
	return true;
}


void EmitMovRegImm32(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 imm)
{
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
	if (argIndex > 3)
		return;
	if (argIndex == 0) { EmitU8(sect, 0xB9); EmitU32(sect, imm); }
	else if (argIndex == 1) { EmitU8(sect, 0xBA); EmitU32(sect, imm); }
	else if (argIndex == 2) { EmitU8(sect, 0x41); EmitU8(sect, 0xB8); EmitU32(sect, imm); }
	else { EmitU8(sect, 0x41); EmitU8(sect, 0xB9); EmitU32(sect, imm); }
}

void EmitLeaArgLocal(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 offset)
{
	if (EmitIsAArch64()) { A64_EmitLeaArgLocal(sect, sysv, argIndex, offset); return; }
	// SysV: rdi,rsi,rdx,rcx,r8,r9 — Win64: rcx,rdx,r8,r9
	if (sysv)
	{
		if (argIndex <= 3)
		{
			static const ehs::UInt_8 regs[] = {7, 6, 2, 1};
			EmitU8(sect, 0x48); EmitU8(sect, 0x8D); EmitRbpDisp(sect, regs[argIndex], offset);
		}
		else if (argIndex <= 5)
		{
			static const ehs::UInt_8 regs[] = {0, 1}; // r8, r9 (REX.B)
			EmitU8(sect, 0x4C); EmitU8(sect, 0x8D); EmitRbpDisp(sect, regs[argIndex - 4], offset);
		}
		return;
	}

	if (argIndex > 3)
		return;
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
	if (EmitIsAArch64()) { A64_EmitLoadArgLocal64(sect, sysv, argIndex, offset); return; }
	if (sysv)
	{
		if (argIndex <= 3)
		{
			static const ehs::UInt_8 regs[] = {7, 6, 2, 1};
			EmitU8(sect, 0x48); EmitU8(sect, 0x8B); EmitRbpDisp(sect, regs[argIndex], offset);
		}
		else if (argIndex <= 5)
		{
			static const ehs::UInt_8 regs[] = {0, 1};
			EmitU8(sect, 0x4C); EmitU8(sect, 0x8B); EmitRbpDisp(sect, regs[argIndex - 4], offset);
		}
		return;
	}

	if (argIndex > 3)
		return;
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
struct LoopContext
{
	ehs::Vector<ehs::UInt_64> breaks;
	ehs::Vector<ehs::UInt_64> continues;
};
static LoopContext *g_activeLoop = nullptr;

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

Symbol *FindFunctionByCallName(Compiler *compiler, const ehs::Str_8 &name)
{
	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	Symbol *exact = nullptr;
	Symbol *scoped = nullptr;
	Symbol *suffix = nullptr;
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		Symbol *sym = &(*symbols)[i];
		if (sym->GetType() != SymbolType::FUNCTION)
			continue;

		ehs::Str_8 full = sym->GetName();
		if (full == name)
			exact = sym;
		else if (SymbolNameMatches(full, name))
		{
			if (NameInScope(full, g_activeFnScope))
				scoped = sym;
			else
				suffix = sym;
		}
	}
	if (exact)
		return exact;
	if (scoped)
		return scoped;
	return suffix;
}

Symbol *FindGlobalVariable(Compiler *compiler, const ehs::Str_8 &name)
{
	const ehs::Array<Symbol> *syms = compiler->GetSymbols();
	Symbol *exact = nullptr;
	Symbol *scoped = nullptr;
	Symbol *bestSuffix = nullptr;
	ehs::UInt_64 bestScore = 0;
	bool suffixAmbiguous = false;
	for (ehs::UInt_64 si = 0; si < syms->Size(); ++si)
	{
		if ((*syms)[si].GetType() != SymbolType::VARIABLE)
			continue;
		ehs::Str_8 full = (*syms)[si].GetName();
		if (full == name)
			exact = &(*syms)[si];
		else if (SymbolNameMatches(full, name))
		{
			/* Prefer the active function's namespace when bare names collide
			 * (e.g. Buffer::g_ready vs OutLog::g_ready). */
			if (NameInScope(full, g_activeFnScope))
				scoped = &(*syms)[si];
			else
			{
				ehs::UInt_64 score = ScopePrefixScore(full, g_activeFnScope);
				if (score > bestScore)
				{
					bestScore = score;
					bestSuffix = &(*syms)[si];
					suffixAmbiguous = false;
				}
				else if (score == bestScore && bestSuffix)
					suffixAmbiguous = true;
			}
		}
	}
	if (exact)
		return exact;
	if (scoped)
		return scoped;
	/* Ambiguous bare name across unrelated namespaces — require qualification. */
	if (suffixAmbiguous && bestScore == 0)
		return nullptr;
	return bestSuffix;
}

bool GlobalIsByteArray(Symbol *global)
{
	return global && global->GetValueType() == "[]";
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
		return true;
	}
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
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
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, val);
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
		A64_EmitLoadDerefX0(text, 8);
		return true;
	}
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
	EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x00); // mov rax, [rax]
	return true;
}

bool EmitStoreRaxToGlobal(Compiler *compiler, Section *text, Symbol *global)
{
	if (!global)
		return false;
	ehs::Str_8 globalName = global->GetName();
	if (EmitIsAArch64())
	{
		A64_EmitMovXnXm(text, 1, 0); // value -> x1
		ehs::UInt_64 immAt = text->Size();
		A64_EmitMovXImm64(text, 0, 0);
		compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
		A64_EmitInsn(text, 0xF9000001); // str x1, [x0]
		return true;
	}
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax
	ehs::UInt_64 immAt = text->Size() + 2;
	EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
	compiler->AddReloc({immAt, (ehs::Str_8 &&)globalName, RelocType::ABS64});
	EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x08); // mov [rax], rcx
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
		ehs::Str_8 str = arg.GetValue();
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
			// Char arrays / buffers marked "[]": pass address (not a loaded u64)
			if (local->typeName == "[]")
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
	if (arg.GetType() == TokenT::NUMBER || arg.GetType() == TokenT::BOOLEAN)
	{
		bool ok = false;
		ehs::UInt_64 lit = ParseLiteral(arg, ok);
		if (!ok)
			return false;
		if (lit > 0xFFFFFFFFull)
		{
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, lit);
		}
		else
			EmitMovEaxImm32(text, (ehs::UInt_32)lit);
		return true;
	}

	if (arg.GetType() == TokenT::STRING)
	{
		Section *data = compiler->GetSection(".data");
		ehs::Str_8 str = arg.GetValue();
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
		ehs::UInt_64 immAt = text->Size() + 2;
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		compiler->AddReloc({immAt, litName, RelocType::ABS64});
		return true;
	}

	if (arg.GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, arg.GetValue());
		if (local)
		{
			if (local->typeName == "[]")
			{
				EmitU8(text, 0x48); EmitU8(text, 0x8D);
				EmitRbpDisp(text, 0, local->offset);
				return true;
			}

			if (local->typeName == "*" || (local->size == 8 && local->typeName.Size()) || local->size == 8)
			{
				EmitLoadLocalRax64(text, local->offset);
				return true;
			}

			if (local->size > 1 && !local->typeName.Size())
			{
				EmitU8(text, 0x48); EmitU8(text, 0x8D);
				EmitRbpDisp(text, 0, local->offset);
				return true;
			}

			EmitLoadLocalZx(text, local->offset, (ehs::UInt_8)local->size);
			return true;
		}

		Symbol *global = FindGlobalVariable(compiler, arg.GetValue());
		if (!global)
			return false;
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
		EHS_LOG(ehs::LogType::ERR, 0, "Syscall is only available for --target linux or macos.");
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
		/* number -> x8; a0.. from spill[1..] */
		ehs::UInt_32 imm0 = 0;
		A64_EmitInsn(text, 0xF9400000u | (imm0 << 10) | (31u << 5) | 0); /* ldr x0, [sp] */
		A64_EmitMovXnXm(text, 8, 0);
		for (ehs::UInt_8 i = 1; i < args.Size(); ++i)
		{
			ehs::UInt_32 imm = ((ehs::UInt_32)(i * 8) / 8) & 0xFFF;
			A64_EmitInsn(text, 0xF9400000u | (imm << 10) | (31u << 5) | 0);
			EmitMovRaxToSyscallArg(text, (ehs::UInt_8)(i - 1));
		}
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
	if (arg.Size() == 1)
		return EmitSyscallArgValue(compiler, text, locals, arg[0]);
	ehs::Array<Token> expr(arg.Size() ? &arg[0] : nullptr, arg.Size());
	return CompileExpressionToRax(compiler, text, lang, locals, expr);
}

void EmitLoadRspDispToArg(Section *sect, bool sysv, ehs::UInt_8 argIndex, ehs::UInt_32 disp)
{
	if (EmitIsAArch64())
	{
		ehs::UInt_32 imm = (disp / 8) & 0xFFF;
		ehs::UInt_32 xd = 0;
		if (sysv)
		{
			static const ehs::UInt_8 map[] = {0, 1, 2, 3, 4, 5};
			xd = (argIndex < 6) ? map[argIndex] : 0;
		}
		else
		{
			static const ehs::UInt_8 map[] = {0, 1, 2, 3};
			xd = (argIndex < 4) ? map[argIndex] : 0;
		}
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

bool EmitFunctionCall(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	Symbol *fn, const ehs::Vector<ehs::Vector<Token>> &args)
{
	if (!fn)
		return false;
	/* Arg codegen (string literals) calls AddSymbol, and ehs::Array::Push
	 * reallocates on every insert — Symbol* into globalSymbols dangles after that. */
	ehs::Str_8 fnName = fn->GetName();
	fn = nullptr;

	bool sysv = Target::UsesSysVAbi(compiler->GetTargetOS());
	ehs::UInt_8 maxRegArgs = sysv ? 6 : 4;
	const ehs::UInt_64 n = args.Size();

	/* Evaluate every argument to a spill slot first so expression args cannot
	   clobber previously loaded argument registers. */
	ehs::UInt_32 spillBytes = (ehs::UInt_32)n * 8;
	if (spillBytes & 0xF)
		spillBytes += 8;
	if (!sysv)
	{
		/* Win64 needs 0x20 shadow; keep spill above it. */
		ehs::UInt_32 extra = 0;
		if (n > 4)
			extra = (ehs::UInt_32)(n - 4) * 8;
		ehs::UInt_32 winFrame = 0x20 + extra;
		if (winFrame & 0xF)
			winFrame += 8;
		if (spillBytes < winFrame)
			spillBytes = winFrame;
	}

	if (spillBytes)
		EmitSubRspImm32(text, spillBytes);

	for (ehs::UInt_64 i = 0; i < n; ++i)
	{
		if (!EmitArgExprToRax(compiler, text, lang, locals, args[i]))
			return false;
		EmitStoreRaxToRspDisp(text, (ehs::UInt_32)(i * 8));
	}

	for (ehs::UInt_8 i = 0; i < n && i < maxRegArgs; ++i)
		EmitLoadRspDispToArg(text, sysv, i, (ehs::UInt_32)(i * 8));

	if (!sysv)
	{
		for (ehs::UInt_8 i = 4; i < n; ++i)
		{
			/* Args already in spill; copy into Win64 stack-arg slots past shadow. */
			ehs::UInt_32 src = (ehs::UInt_32)(i * 8);
			ehs::UInt_32 dst = 0x20 + (ehs::UInt_32)(i - 4) * 8;
			if (src != dst)
			{
				EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x44); EmitU8(text, 0x24);
				EmitU8(text, (ehs::UInt_8)src);
				EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x44); EmitU8(text, 0x24);
				EmitU8(text, (ehs::UInt_8)dst);
			}
		}
	}
	else if (n > 6)
	{
		/* Move stack args (6..) down to [rsp+0..] expected by SysV. */
		for (ehs::UInt_64 i = 6; i < n; ++i)
		{
			ehs::UInt_32 src = (ehs::UInt_32)(i * 8);
			ehs::UInt_32 dst = (ehs::UInt_32)((i - 6) * 8);
			EmitU8(text, 0x48); EmitU8(text, 0x8B); EmitU8(text, 0x44); EmitU8(text, 0x24);
			EmitU8(text, (ehs::UInt_8)src);
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0x44); EmitU8(text, 0x24);
			EmitU8(text, (ehs::UInt_8)dst);
		}
		EmitAddRspImm32(text, 6 * 8);
		spillBytes -= 6 * 8;
	}

	ehs::UInt_64 callAt = text->Size();
	EmitCallRel32(text, 0);

	if (spillBytes)
		EmitAddRspImm32(text, spillBytes);

	/* Always reloc: early PatchCallRel used GetAddress()==0 for not-yet-compiled
	 * callees and emitted a call to the ELF entry stub (forward-ref crash). */
	compiler->AddReloc({EmitCallRelocOffset(callAt), (ehs::Str_8 &&)fnName, RelocType::CALL_REL32});
	return true;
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
		fn = FindFunctionByCallName(compiler, "Heap::" + name);
	if (!fn)
		fn = FindFunctionByCallName(compiler, name);
	return fn;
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
		EHS_LOG(ehs::LogType::ERR, 0, "Heap OperatorNew not found.");
		return false;
	}

	EmitMovRdiImm64(text, AlignUp16(bytes ? bytes : 1));
	return EmitCallSymbol(compiler, text, fn);
}

bool EmitOperatorDelete(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName,
	bool isArray)
{
	LocalVar *local = FindLocal(locals, ptrName);
	if (!local)
	{
		EHS_LOG(ehs::LogType::ERR, 0, "Unknown pointer in Del/DelArr: " + ptrName);
		return false;
	}

	Symbol *fn = FindHeapOperator(compiler, isArray ? ehs::Str_8("OperatorDeleteArray") : ehs::Str_8("OperatorDelete"));
	if (!fn)
	{
		EHS_LOG(ehs::LogType::ERR, 0, isArray ? "Heap OperatorDeleteArray not found." : "Heap OperatorDelete not found.");
		return false;
	}

	EmitLoadArgLocal64(text, Target::UsesSysVAbi(compiler->GetTargetOS()), 0, local->offset);
	return EmitCallSymbol(compiler, text, fn);
}

ehs::UInt_32 TypeAllocSize(Compiler *compiler, const Language *lang, const ehs::Str_8 &typeName)
{
	Symbol *classSym = FindClassByName(compiler, typeName);
	if (classSym)
		return (ehs::UInt_32)(classSym->GetSize() ? classSym->GetSize() : 1);

	ehs::UInt_8 prim = PrimitiveSize(lang, typeName);
	return prim ? prim : 1;
}

bool EmitLoadPtrTypeId(Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName)
{
	LocalVar *local = FindLocal(locals, ptrName);
	if (!local)
		return false;

	EmitLoadLocalRax64(text, local->offset);
	EmitLoadTypeIdFromRax(text);
	return true;
}

bool EmitIsAToEax(Compiler *compiler, Section *text, ehs::Vector<LocalVar> &locals, const ehs::Str_8 &ptrName,
	const ehs::Str_8 &typeName)
{
	Symbol *base = FindClassByName(compiler, typeName);
	if (!base)
	{
		EHS_LOG(ehs::LogType::ERR, 0, "IsA: unknown type \"" + typeName + "\".");
		return false;
	}

	if (!EmitLoadPtrTypeId(text, locals, ptrName))
	{
		EHS_LOG(ehs::LogType::ERR, 0, "IsA: unknown pointer \"" + ptrName + "\".");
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

bool CompileStatement(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &line, const ehs::Str_8 &thisType);

bool CompileStatement(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Array<Token> &lineIn, const ehs::Str_8 &thisType)
{
	if (!lineIn.Size())
		return true;

	/* Strip leading visibility / Const / Static — accepted; Const is currently unchecked. */
	ehs::UInt_64 skip = 0;
	while (skip < lineIn.Size() && lineIn[skip].GetType() == TokenT::KEYWORD)
	{
		ehs::Str_8 k = lineIn[skip].GetValue().GetLower();
		if (k == "const" || k == "static" || k == "pub" || k == "priv" || k == "prot")
			++skip;
		else
			break;
	}
	ehs::Array<Token> strippedLine;
	if (skip && skip < lineIn.Size())
		strippedLine = ehs::Array<Token>(&lineIn[skip], lineIn.Size() - skip);
	const ehs::Array<Token> &line = skip ? strippedLine : lineIn;

	if (!line.Size())
		return true;

	// Break / Continue — patch targets filled by enclosing loop in CompileLinesInRange.
	if (line.Size() == 1 && line[0].GetType() == TokenT::KEYWORD)
	{
		ehs::Str_8 kw = line[0].GetValue().GetLower();
		if (kw == "break")
		{
			if (!g_activeLoop)
			{
				EHS_LOG(ehs::LogType::ERR, 0, "Break outside of loop.");
				return false;
			}
			ehs::UInt_64 at = text->Size();
			EmitJmpRel32(text, 0);
			g_activeLoop->breaks.Push(at);
			return true;
		}
		if (kw == "continue")
		{
			if (!g_activeLoop)
			{
				EHS_LOG(ehs::LogType::ERR, 0, "Continue outside of loop.");
				return false;
			}
			ehs::UInt_64 at = text->Size();
			EmitJmpRel32(text, 0);
			g_activeLoop->continues.Push(at);
			return true;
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
			LocalVar *local = FindLocal(locals, name);
			if (local)
			{
				EmitLoadLocalZx(text, local->offset, (ehs::UInt_8)local->size);
				if (inc)
				{
					if (local->size == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
					else { EmitU8(text, 0xFF); EmitU8(text, 0xC0); }
				}
				else
				{
					if (local->size == 8) { EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
					else { EmitU8(text, 0xFF); EmitU8(text, 0xC8); }
				}
				EmitStoreLocalFromRax(text, local->offset, (ehs::UInt_8)local->size);
				return true;
			}
			Symbol *global = FindGlobalVariable(compiler, name);
			if (!global || global->GetAddress() == 18446744073709551615ull)
				return false;
			if (!EmitLoadGlobalToRax(compiler, text, global))
				return false;
			if (inc)
			{
				EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC0); // inc rax
			}
			else
			{
				EmitU8(text, 0x48); EmitU8(text, 0xFF); EmitU8(text, 0xC8); // dec rax
			}
			return EmitStoreRaxToGlobal(compiler, text, global);
		}
	}

	// Syscall(...) intrinsic — only low-level escape hatch for OS calls
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "syscall")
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

	// Del ptr  /  DelArr ptr
	if (line.Size() == 2 && line[0].GetType() == TokenT::KEYWORD && line[1].GetType() == TokenT::IDENTIFIER)
	{
		ehs::Str_8 kw = line[0].GetValue().GetLower();
		if (kw == "del")
			return EmitOperatorDelete(compiler, text, locals, line[1].GetValue(), false);
		if (kw == "delarr")
			return EmitOperatorDelete(compiler, text, locals, line[1].GetValue(), true);
	}

	// TypeOf(ptr) as expression statement is unused; handled in declarations / assignment below via keyword call shape.

	// Console.Write(...) / qualified or bare function calls
	{
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0, nameEnd = 0;

		if (line.Size() >= 4 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "." &&
			line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "(")
		{
			callName = line[0].GetValue() + "::" + line[2].GetValue();
			nameEnd = 3;
		}
		else if (line.Size() >= 2 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "(")
		{
			callName = line[0].GetValue();
			nameEnd = 1;
		}

		if (callName.Size() && MatchCallParens(line, nameEnd, close))
		{
			open = nameEnd;
			Symbol *fn = FindFunctionByCallName(compiler, callName);
			if (!fn && callName.Contains("::"))
			{
				ehs::UInt_64 cut = 0;
				for (ehs::UInt_64 i = 0; i < callName.Size(); ++i)
					if (callName[i] == ':' && i + 1 < callName.Size() && callName[i + 1] == ':')
						cut = i + 2;
				fn = FindFunctionByCallName(compiler, ehs::Str_8(&callName[cut], callName.Size() - cut));
			}

			if (fn)
			{
				ehs::Vector<ehs::Vector<Token>> args;
				CollectCallArgs(line, open, close, args);
				return EmitFunctionCall(compiler, text, lang, locals, fn, args);
			}
		}
	}

	// FnAddr(FuncName) — load absolute address of a function into rax (for Wayland listeners, etc.)
	if (line.Size() >= 4 && line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "fnaddr" &&
		line[1].GetValue() == "(" && line[2].GetType() == TokenT::IDENTIFIER)
	{
		Symbol *fn = FindFunctionByCallName(compiler, line[2].GetValue());
		if (!fn)
			return false;
		ehs::UInt_64 immAt = text->Size() + 2;
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
		return true;
	}

	// ident = FnAddr(Func)  /  Type ident = FnAddr(Func)
	if (line.Size() >= 6 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "=" &&
		line[2].GetType() == TokenT::KEYWORD && line[2].GetValue().GetLower() == "fnaddr" &&
		line[3].GetValue() == "(" && line[4].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, line[0].GetValue());
		Symbol *fn = FindFunctionByCallName(compiler, line[4].GetValue());
		if (!fn)
			return false;
		ehs::UInt_64 immAt = text->Size() + 2;
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
		if (local)
		{
			EmitStoreLocalFromRax(text, local->offset, 8);
			return true;
		}
		return EmitStoreRaxToGlobal(compiler, text, FindGlobalVariable(compiler, line[0].GetValue()));
	}
	if (line.Size() >= 7 && line[0].GetType() == TokenT::TYPE && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=" && line[3].GetType() == TokenT::KEYWORD &&
		line[3].GetValue().GetLower() == "fnaddr" && line[4].GetValue() == "(" &&
		line[5].GetType() == TokenT::IDENTIFIER)
	{
		Symbol *fn = FindFunctionByCallName(compiler, line[5].GetValue());
		if (!fn)
			return false;
		ehs::UInt_64 immAt = text->Size() + 2;
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		compiler->AddReloc({immAt, fn->GetName(), RelocType::ABS64});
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

	// ident = DataAddr(globalVar) — absolute address of a .data VARIABLE
	if (line.Size() >= 6 && line[0].GetType() == TokenT::IDENTIFIER && line[1].GetValue() == "=" &&
		line[2].GetType() == TokenT::KEYWORD && line[2].GetValue().GetLower() == "dataaddr" &&
		line[3].GetValue() == "(" && line[4].GetType() == TokenT::IDENTIFIER)
	{
		LocalVar *local = FindLocal(locals, line[0].GetValue());
		if (!local)
			return false;
		Symbol *global = FindGlobalVariable(compiler, line[4].GetValue());
		if (!global)
			return false;
		ehs::UInt_64 immAt = text->Size() + 2;
		EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, 0);
		compiler->AddReloc({immAt, global->GetName(), RelocType::ABS64});
		EmitStoreLocalFromRax(text, local->offset, 8);
		return true;
	}

	// Return <expr>  /  Return Func(...)  /  Return Syscall(...)
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "return")
	{
		if (line.Size() == 1)
			EmitMovEaxImm32(text, 0);
		else if (line[1].GetType() == TokenT::KEYWORD && line[1].GetValue().GetLower() == "syscall")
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

			if (line.Size() >= 5 && line[1].GetType() == TokenT::IDENTIFIER && line[2].GetValue() == "." &&
				line[3].GetType() == TokenT::IDENTIFIER && line[4].GetValue() == "(")
			{
				callName = line[1].GetValue() + "::" + line[3].GetValue();
				nameEnd = 4;
			}
			else if (line.Size() >= 3 && line[1].GetType() == TokenT::IDENTIFIER && line[2].GetValue() == "(")
			{
				callName = line[1].GetValue();
				nameEnd = 2;
			}

			bool emitted = false;
			if (callName.Size() && MatchCallParens(line, nameEnd, close))
			{
				open = nameEnd;

				Symbol *fn = FindFunctionByCallName(compiler, callName);
				if (!fn && callName.Contains("::"))
				{
					ehs::UInt_64 cut = 0;
					for (ehs::UInt_64 i = 0; i < callName.Size(); ++i)
						if (callName[i] == ':' && i + 1 < callName.Size() && callName[i + 1] == ':')
							cut = i + 2;
					fn = FindFunctionByCallName(compiler, ehs::Str_8(&callName[cut], callName.Size() - cut));
				}

				if (fn)
				{
					/* Bare `Return Foo(...)` only — if operators follow the call
					   (`Return Foo(x) * 12 + 24`), compile the full expression. */
					if (close + 1 >= line.Size())
					{
						ehs::Vector<ehs::Vector<Token>> args;
						CollectCallArgs(line, open, close, args);
						if (!EmitFunctionCall(compiler, text, lang, locals, fn, args))
							return false;
						emitted = true;
					}
				}
			}

			if (!emitted)
			{
				ehs::Array<Token> expr(&line[1], line.Size() - 1);
				if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
				{
					EHS_LOG(ehs::LogType::ERR, 0, "Failed to compile return expression.");
					return false;
				}
			}
		}

		EmitEpilogue(text);
		return true;
	}

	// if (expr) stmt
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "if")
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
	if (line[0].GetType() == TokenT::KEYWORD && line[0].GetValue().GetLower() == "while")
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
		ehs::Str_8 str = line[5].GetValue();
		if (!EmitCStringLiteralAddrToRax(compiler, text, str))
			return false;
		stackSize += 8;
		while (stackSize % 8)
			++stackSize;
		/* "*" so Return/calls load the pointer; indexing uses pointer pointee size 1. */
		locals.Push({line[1].GetValue(), ehs::Str_8("*"), stackSize, 8});
		EmitStoreLocalFromRax(text, stackSize, 8);
		return true;
	}

	// Char_8 buf[64] — sized stack buffer (for Read / mutable scratch)
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 5 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "[" && line[3].GetType() == TokenT::NUMBER && line[4].GetValue() == "]")
	{
		ehs::UInt_32 bytes = (ehs::UInt_32)line[3].GetValue().ToDecimal<ehs::UInt_64>();
		if (!bytes)
			return false;

		stackSize += bytes;
		locals.Push({line[1].GetValue(), ehs::Str_8("[]"), stackSize, bytes});

		for (ehs::UInt_32 b = 0; b < bytes; ++b)
			EmitStoreLocalImm(text, stackSize - b, 1, 0);

		return true;
	}

	// Class construction: Bar bar(true)  (Bar may be lexed as TYPE)
	if (line.Size() >= 2 && line[1].GetType() == TokenT::IDENTIFIER &&
		(line[0].GetType() == TokenT::IDENTIFIER || line[0].GetType() == TokenT::TYPE))
	{
		Symbol *classSym = FindClassByName(compiler, line[0].GetValue());
		bool looksLikeCtorCall = false;
		for (ehs::UInt_64 t = 2; t < line.Size(); ++t)
			if (line[t].GetValue() == "(")
				looksLikeCtorCall = true;

		if (classSym && looksLikeCtorCall)
		{
			ehs::UInt_32 size = (ehs::UInt_32)(classSym->GetSize() ? classSym->GetSize() : 1);
			stackSize += size;
			while (size > 1 && stackSize % size)
				++stackSize;

			ehs::Str_8 objName = line[1].GetValue();
			locals.Push({objName, classSym->GetName(), stackSize, size});

			for (ehs::UInt_32 b = 0; b < size; ++b)
				EmitStoreLocalImm(text, stackSize - b, 1, 0);

			// Object type-id at offset 0
			EmitU8(text, 0x48); EmitU8(text, 0xB8); EmitU64(text, classSym->GetId());
			EmitStoreLocalFromRax(text, stackSize, 8);

			Symbol *ctor = FindConstructor(compiler, classSym->GetName());
			if (ctor)
			{
				ehs::UInt_64 argImm = 0;
				bool argOk = false;
				for (ehs::UInt_64 t = 2; t < line.Size(); ++t)
				{
					if (line[t].GetType() == TokenT::BOOLEAN || line[t].GetType() == TokenT::NUMBER)
					{
						argImm = ParseLiteral(line[t], argOk);
						break;
					}
				}

				EmitLeaRdiLocal(text, stackSize);
				EmitMovEsiImm32(text, (ehs::UInt_32)argImm);

				ehs::UInt_64 callAt = text->Size();
				EmitCallRel32(text, 0);
				compiler->AddReloc({EmitCallRelocOffset(callAt), ctor->GetName(), RelocType::CALL_REL32});
			}

			return true;
		}
	}

	// Type *name = New Type  /  Type *name = New Type[n]  /  Type *name = New Class(...)
	if (line.Size() >= 6 &&
		(line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER) &&
		line[1].GetValue() == "*" && line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=" &&
		line[4].GetType() == TokenT::KEYWORD && line[4].GetValue().GetLower() == "new")
	{
		ehs::Str_8 ptrName = line[2].GetValue();
		ehs::Str_8 allocType = line[5].GetValue();
		ehs::UInt_32 elemSize = TypeAllocSize(compiler, lang, allocType);
		ehs::UInt_64 count = 1;
		bool isArray = false;
		ehs::UInt_64 ctorOpen = 0, ctorClose = 0;

		if (line.Size() >= 9 && line[6].GetValue() == "[" && line[7].GetType() == TokenT::NUMBER &&
			line[8].GetValue() == "]")
		{
			isArray = true;
			count = line[7].GetValue().ToDecimal<ehs::UInt_64>();
			if (!count)
				return false;
		}
		else
		{
			for (ehs::UInt_64 i = 6; i < line.Size(); ++i)
			{
				if (line[i].GetValue() == "(") ctorOpen = i;
				if (line[i].GetValue() == ")") ctorClose = i;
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
			EHS_LOG(ehs::LogType::ERR, 0, "Cannot store \"" + allocType + "\" in \"" + line[0].GetValue() + " *\".");
			return false;
		}

		ehs::UInt_64 bytes = (ehs::UInt_64)elemSize * count;
		if (!EmitOperatorNew(compiler, text, bytes))
			return false;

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
		EmitStoreLocalFromRax(text, stackSize, 8);

		if (allocClassName.Size())
		{
			EmitLoadLocalRax64(text, stackSize);
			EmitStoreTypeIdAtRax(text, allocClassId);

			if (ctorOpen && ctorClose > ctorOpen)
			{
				Symbol *ctor = FindConstructor(compiler, allocClassName);
				ehs::Str_8 ctorName;
				if (ctor)
					ctorName = ctor->GetName();
				ctor = nullptr;
				if (ctorName.Size())
				{
					EmitLoadArgLocal64(text, Target::UsesSysVAbi(compiler->GetTargetOS()), 0, stackSize);

					ehs::Vector<ehs::Vector<Token>> args;
					CollectCallArgs(line, ctorOpen, ctorClose, args);
					for (ehs::UInt_8 i = 0; i < args.Size() && i < 3; ++i)
					{
						if (!EmitArgExprToRax(compiler, text, lang, locals, args[i]))
							return false;
						EmitMovRaxToArg(text, Target::UsesSysVAbi(compiler->GetTargetOS()),
							(ehs::UInt_8)(i + 1));
					}

					/* Re-resolve after arg AddSymbol; emit by stable name. */
					ctor = FindConstructor(compiler, allocClassName);
					if (!ctor || ctor->GetName() != ctorName)
						ctor = FindFunctionByCallName(compiler, ctorName);
					if (!EmitCallSymbol(compiler, text, ctor))
						return false;
				}
			}
		}

		return true;
	}

	// Type *name = TypeOf(ptr) is invalid; TypeOf returns UInt_64.
	// Bool name = IsA(ptr, Type)  /  UInt_64 name = TypeOf(ptr)
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 5 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=" && line[3].GetType() == TokenT::KEYWORD)
	{
		ehs::Str_8 kw = line[3].GetValue().GetLower();
		if (kw == "isa" && line.Size() >= 8 && line[4].GetValue() == "(" && line[5].GetType() == TokenT::IDENTIFIER &&
			line[6].GetType() == TokenT::SEPARATOR &&
			(line[7].GetType() == TokenT::IDENTIFIER || line[7].GetType() == TokenT::TYPE))
		{
			if (!EmitIsAToEax(compiler, text, locals, line[5].GetValue(), line[7].GetValue()))
				return false;

			ehs::UInt_8 size = PrimitiveSize(lang, line[0].GetValue());
			if (!size)
				size = 1;
			stackSize += size;
			while (stackSize % size)
				++stackSize;
			locals.Push({line[1].GetValue(), ehs::Str_8(), stackSize, size});
			EmitStoreLocalFromRax(text, stackSize, size);
			return true;
		}

		if (kw == "typeof" && line.Size() >= 6 && line[4].GetValue() == "(" &&
			line[5].GetType() == TokenT::IDENTIFIER)
		{
			if (!EmitLoadPtrTypeId(text, locals, line[5].GetValue()))
				return false;

			stackSize += 8;
			while (stackSize % 8)
				++stackSize;
			locals.Push({line[1].GetValue(), ehs::Str_8(), stackSize, 8});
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
			if (src->typeName.Size() && src->typeName != "*" &&
				!ClassPtrAssignable(compiler, line[0].GetValue(), src->typeName))
			{
				EHS_LOG(ehs::LogType::ERR, 0, "Cannot upcast \"" + src->typeName + "\" to \"" +
					line[0].GetValue() + " *\".");
				return false;
			}

			stackSize += 8;
			while (stackSize % 8)
				++stackSize;
			locals.Push({line[2].GetValue(), dstClass->GetName(), stackSize, 8});
			EmitLoadLocalRax64(text, src->offset);
			EmitStoreLocalFromRax(text, stackSize, 8);
			return true;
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
			if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
				return false;

			stackSize += 8;
			while (stackSize % 8)
				++stackSize;

			ehs::Str_8 localType = dstClass ? dstClass->GetName() : line[0].GetValue();
			locals.Push({line[2].GetValue(), (ehs::Str_8 &&)localType, stackSize, 8});
			EmitStoreLocalFromRax(text, stackSize, 8);
			return true;
		}
	}

	// Type name = expr  (literal, local/param/global, call, or longer expression)
	if (line[0].GetType() == TokenT::TYPE && line.Size() >= 4 && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=")
	{
		ehs::Str_8 callName;
		ehs::UInt_64 open = 0, close = 0, nameAt = 3;

		if (line.Size() >= 7 && line[3].GetType() == TokenT::IDENTIFIER && line[4].GetValue() == "." &&
			line[5].GetType() == TokenT::IDENTIFIER && line[6].GetValue() == "(")
		{
			callName = line[3].GetValue() + "::" + line[5].GetValue();
			nameAt = 6;
		}
		else if (line.Size() >= 5 && line[3].GetType() == TokenT::IDENTIFIER && line[4].GetValue() == "(")
		{
			callName = line[3].GetValue();
			nameAt = 4;
		}
		else if (line[3].GetType() == TokenT::KEYWORD && line[3].GetValue().GetLower() == "syscall")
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
			stackSize += size ? size : 8;
			while (size > 1 && stackSize % size)
				++stackSize;
			locals.Push({line[1].GetValue(), line[0].GetValue(), stackSize, size ? size : 8});
			EmitStoreLocalFromRax(text, stackSize, size ? size : 8);
			return true;
		}

		if (callName.Size() && MatchCallParens(line, nameAt, close))
		{
			open = nameAt;
			/* Pure call init only when ')' ends the RHS. Otherwise
			   `UInt_64 n = Scroll() + i + 1` must use the expression compiler
			   (same rule as CompileExpressionToRax for `Foo() != 9`). */
			if (close + 1 == line.Size())
			{
				Symbol *fn = FindFunctionByCallName(compiler, callName);
				if (!fn && callName.Contains("::"))
				{
					ehs::UInt_64 cut = 0;
					for (ehs::UInt_64 i = 0; i < callName.Size(); ++i)
						if (callName[i] == ':' && i + 1 < callName.Size() && callName[i + 1] == ':')
							cut = i + 2;
					fn = FindFunctionByCallName(compiler, ehs::Str_8(&callName[cut], callName.Size() - cut));
				}

				if (!fn)
					return false;

				ehs::Vector<ehs::Vector<Token>> args;
				CollectCallArgs(line, open, close, args);
				if (!EmitFunctionCall(compiler, text, lang, locals, fn, args))
					return false;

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
			if (CompileExpressionToRax(compiler, text, lang, locals, expr))
			{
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

			if (i < line.Size() && line[i].GetValue() == "=")
			{
				++i;
				if (i >= line.Size())
					return false;

				bool ok = false;
				init = ParseLiteral(line[i], ok);
				if (!ok)
					return false;

				hasInit = true;
				++i;
			}

			stackSize += size;
			while (size && stackSize % size)
				++stackSize;

			locals.Push({name, ehs::Str_8(), stackSize, size});

			if (hasInit)
				EmitStoreLocalImm(text, stackSize, size, init);

			if (i < line.Size() && line[i].GetType() == TokenT::SEPARATOR)
				++i;
		}

		return true;
	}

	// Member assign: this->enabled = expr  or  bar.enabled = expr
	if (line.Size() >= 5 && line[0].GetType() == TokenT::IDENTIFIER &&
		(line[1].GetValue() == "." || line[1].GetValue() == "->") &&
		line[2].GetType() == TokenT::IDENTIFIER && line[3].GetValue() == "=")
	{
		ehs::Str_8 objName = line[0].GetValue();
		ehs::Str_8 memberName = line[2].GetValue();
		ehs::Array<Token> expr(&line[4], line.Size() - 4);

		if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
			return false;

		// keep value in ecx
		EmitU8(text, 0x89);
		EmitU8(text, 0xC1);

		if (objName.GetLower() == "this")
		{
			LocalVar *thisLocal = FindLocal(locals, "this");
			if (!thisLocal)
				return false;

			Symbol *member = FindMember(compiler, thisType.Size() ? thisType : thisLocal->typeName, memberName);
			if (!member)
				return false;

			EmitLoadLocalRax64(text, thisLocal->offset);
			// value in ecx → cl
			EmitStoreClViaRax(text, (ehs::UInt_8)member->GetAddress());
			return true;
		}

		LocalVar *obj = FindLocal(locals, objName);
		if (!obj)
			return false;

		Symbol *member = FindMember(compiler, obj->typeName, memberName);
		if (!member)
			return false;

		ehs::UInt_32 absOff = obj->offset - (ehs::UInt_32)member->GetAddress();
		EmitU8(text, 0x89);
		EmitU8(text, 0xC8); // mov eax, ecx
		EmitStoreLocalFromRax(text, absOff, (ehs::UInt_8)member->GetSize());
		return true;
	}

	// *ptr = expr
	if (line.Size() >= 4 && line[0].GetValue() == "*" && line[1].GetType() == TokenT::IDENTIFIER &&
		line[2].GetValue() == "=")
	{
		LocalVar *local = FindLocal(locals, line[1].GetValue());
		if (!local || !LocalIsPointerLike(local))
			return false;

		ehs::Array<Token> expr(&line[3], line.Size() - 3);
		if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
			return false;

		ehs::UInt_8 elem = PointeeSize(lang, local);
		if (elem >= 8)
		{
			EmitU8(text, 0x48); EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov rcx, rax
		}
		else
		{
			EmitU8(text, 0x89); EmitU8(text, 0xC1); // mov ecx, eax
		}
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
			if (!CompileExpressionToRax(compiler, text, lang, locals, rhs))
				return false;

			LocalVar *local = FindLocal(locals, line[0].GetValue());
			Symbol *gArr = local ? nullptr : FindGlobalVariable(compiler, line[0].GetValue());
			ehs::UInt_8 elem = 1;
			if (local)
			{
				elem = PointeeSize(lang, local);
				if (local->typeName == "[]" || (!LocalIsPointerLike(local) && local->size >= 1 && !local->typeName.Size()))
					elem = 1;
			}
			else if (!GlobalIsByteArray(gArr))
				return false;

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
		auto storeRaxToTarget = [&]() -> bool
		{
			LocalVar *local = FindLocal(locals, line[0].GetValue());
			if (local)
			{
				EmitStoreLocalFromRax(text, local->offset, (ehs::UInt_8)local->size);
				return true;
			}
			Symbol *global = FindGlobalVariable(compiler, line[0].GetValue());
			return EmitStoreRaxToGlobal(compiler, text, global);
		};

		// RHS via expression compiler (literals, ops, Func(), Ns.Func(), ...).
		ehs::Array<Token> expr(&line[2], line.Size() - 2);
		if (!CompileExpressionToRax(compiler, text, lang, locals, expr))
			return false;
		return storeRaxToTarget();
	}

	return true;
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
		else if (size == 4)
		{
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
	else if (size == 4)
	{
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

	if (symbol->GetType() == SymbolType::CONSTRUCTOR)
	{
		stackSize += 8;
		locals.Push({"this", CtorClassName(symbol->GetName()), stackSize, 8});
		EmitStoreArgToLocal(text, sysv, 0, stackSize, 8);
		argReg = 1;
	}

	ehs::UInt_64 open = 0, close = 0;
	for (ehs::UInt_64 i = 0; i < decl.Size(); ++i)
	{
		if (decl[i].GetValue() == "(") open = i;
		if (decl[i].GetValue() == ")") close = i;
	}

	if (close <= open + 1)
		return;

	ehs::UInt_8 maxArgs = sysv ? 6 : 4;
	for (ehs::UInt_64 i = open + 1; i < close && argReg < maxArgs; ++i)
	{
		if (decl[i].GetType() != TokenT::TYPE)
			continue;

		ehs::Str_8 typeName = decl[i].GetValue();
		bool isPtr = false;
		ehs::UInt_64 j = i + 1;
		if (j < close && decl[j].GetValue() == "*")
		{
			isPtr = true;
			++j;
		}

		if (j >= close || decl[j].GetType() != TokenT::IDENTIFIER)
			continue;

		ehs::Str_8 paramName = decl[j].GetValue();
		ehs::UInt_32 size = isPtr ? 8 : PrimitiveSize(lang, typeName);
		stackSize += size;
		while (size > 1 && stackSize % (size > 8 ? 8 : size))
			++stackSize;

		/* Keep pointee type (UInt_64/Char_8/…) so *ptr stores use the right width.
		   size==8 makes LocalIsPointerLike; typeName "*" forced 1-byte PointeeSize. */
		locals.Push({paramName, typeName, stackSize, size});
		EmitStoreArgToLocal(text, sysv, argReg, stackSize, size);

		++argReg;
		i = j;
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

bool CompileBracedOrSingle(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 headerLine, ehs::UInt_64 rangeEnd,
	ehs::UInt_64 &outConsumedEnd, const ehs::Str_8 &thisType, bool emitDebug, ehs::UInt_32 debugFile,
	const ehs::Str_8 &fnName)
{
	const ehs::Array<Token> &line = lines[headerLine];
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

	if (opensBrace)
	{
		ehs::UInt_64 blockEnd = FindBodyEnd(lines, blockStart);
		ehs::UInt_64 scopeMark = locals.Size();
		CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, blockStart + 1, blockEnd, thisType,
			emitDebug, debugFile, fnName);
		while (locals.Size() > scopeMark)
			locals.Pop();
		outConsumedEnd = blockEnd;
		return true;
	}

	/* Single-line body on same line after ')' or on the next line. */
	if (close + 1 < line.Size())
	{
		ehs::Array<Token> body(&line[close + 1], line.Size() - close - 1);
		if (body.Size() == 1 && body[0].GetType() == TokenT::ENCAPSULATOR)
			;
		else if (!CompileStatement(compiler, text, lang, locals, stackSize, body, thisType))
		{
			EHS_LOG(ehs::LogType::ERR, 0, "Failed to compile statement in " + fnName +
				" at line index " + ehs::Str_8::FromNum(headerLine));
			g_fnCompileFailed = true;
			outConsumedEnd = headerLine;
			return false;
		}
		outConsumedEnd = headerLine;
		return true;
	}

	if (headerLine + 1 < rangeEnd)
	{
		if (emitDebug)
		{
			ehs::UInt_32 fi = debugFile;
			ehs::UInt_32 ol = (ehs::UInt_32)(headerLine + 2);
			compiler->GetDebugInfo().ResolveConcatLine(ol, fi, ol);
			compiler->GetDebugInfo().AddLine(text->Size(), fi, ol);
		}
		if (!CompileStatement(compiler, text, lang, locals, stackSize, lines[headerLine + 1], thisType))
		{
			EHS_LOG(ehs::LogType::ERR, 0, "Failed to compile statement in " + fnName +
				" at line index " + ehs::Str_8::FromNum(headerLine + 1));
			g_fnCompileFailed = true;
			outConsumedEnd = headerLine + 1;
			return false;
		}
		outConsumedEnd = headerLine + 1;
		return true;
	}

	outConsumedEnd = headerLine;
	return false;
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

void CompileLinesInRange(Compiler *compiler, Section *text, const Language *lang, ehs::Vector<LocalVar> &locals,
	ehs::UInt_32 &stackSize, const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 rangeStart, ehs::UInt_64 rangeEnd,
	const ehs::Str_8 &thisType, bool emitDebug, ehs::UInt_32 debugFile, const ehs::Str_8 &fnName)
{
	for (ehs::UInt_64 i = rangeStart; i < rangeEnd; ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		if (!line.Size())
			continue;
		if (line.Size() == 1 && line[0].GetType() == TokenT::ENCAPSULATOR)
			continue;

		if (line[0].GetType() == TokenT::KEYWORD)
		{
			ehs::Str_8 kw = line[0].GetValue().GetLower();
			if (kw == "if")
			{
				ehs::Array<Token> cond = ExtractCondTokens(line);
				ehs::UInt_64 jzAt = 0;
				if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
				{
					EHS_LOG(ehs::LogType::ERR, 0, "Failed to compile if-condition in " + fnName +
						" at line index " + ehs::Str_8::FromNum(i));
					g_fnCompileFailed = true;
					continue;
				}

				ehs::UInt_64 consumed = i;
				if (!CompileBracedOrSingle(compiler, text, lang, locals, stackSize, lines, i, rangeEnd, consumed,
					thisType, emitDebug, debugFile, fnName))
					g_fnCompileFailed = true;

				ehs::Vector<ehs::UInt_64> endJmps;
				ehs::UInt_64 endJmp = text->Size();
				EmitJmpRel32(text, 0);
				endJmps.Push(endJmp);
				PatchCondBrRel(text, jzAt, text->Size());

				ehs::UInt_64 cursor = consumed + 1;
				while (cursor < rangeEnd)
				{
					const ehs::Array<Token> &nline = lines[cursor];
					if (!nline.Size() || (nline.Size() == 1 && nline[0].GetType() == TokenT::ENCAPSULATOR))
					{
						++cursor;
						continue;
					}
					if (nline[0].GetType() != TokenT::KEYWORD)
						break;
					ehs::Str_8 nkw = nline[0].GetValue().GetLower();
					if (nkw == "elif")
					{
						ehs::Array<Token> econd = ExtractCondTokens(nline);
						ehs::UInt_64 ejz = 0;
						if (!EmitBranchIfFalse(compiler, text, lang, locals, econd, ejz))
							break;
						ehs::UInt_64 econs = cursor;
						CompileBracedOrSingle(compiler, text, lang, locals, stackSize, lines, cursor, rangeEnd, econs,
							thisType, emitDebug, debugFile, fnName);
						ehs::UInt_64 ej = text->Size();
						EmitJmpRel32(text, 0);
						endJmps.Push(ej);
						PatchCondBrRel(text, ejz, text->Size());
						cursor = econs + 1;
						continue;
					}
					if (nkw == "else")
					{
						ehs::UInt_64 econs = cursor;
						/* else { } or else stmt — treat like braced/single without a condition. */
						bool opensBrace = LineHasOpenBraceAfter(nline, 1);
						ehs::UInt_64 blockStart = cursor;
						if (!opensBrace && cursor + 1 < rangeEnd && lines[cursor + 1].Size() == 1 &&
							lines[cursor + 1][0].GetValue() == "{")
						{
							opensBrace = true;
							blockStart = cursor + 1;
						}
						if (opensBrace)
						{
							ehs::UInt_64 blockEnd = FindBodyEnd(lines, blockStart);
							ehs::UInt_64 scopeMark = locals.Size();
							CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, blockStart + 1, blockEnd,
								thisType, emitDebug, debugFile, fnName);
							while (locals.Size() > scopeMark)
								locals.Pop();
							econs = blockEnd;
						}
						else if (nline.Size() > 1)
						{
							ehs::Array<Token> body(&nline[1], nline.Size() - 1);
							CompileStatement(compiler, text, lang, locals, stackSize, body, thisType);
						}
						else if (cursor + 1 < rangeEnd)
						{
							CompileStatement(compiler, text, lang, locals, stackSize, lines[cursor + 1], thisType);
							econs = cursor + 1;
						}
						cursor = econs + 1;
						break;
					}
					break;
				}

				ehs::UInt_64 endAt = text->Size();
				for (ehs::UInt_64 j = 0; j < endJmps.Size(); ++j)
					PatchJmpRel(text, endJmps[j], endAt);
				i = cursor - 1;
				continue;
			}

			if (kw == "while")
			{
				ehs::Array<Token> cond = ExtractCondTokens(line);
				LoopContext loopCtx;
				LoopContext *prev = g_activeLoop;
				g_activeLoop = &loopCtx;
				ehs::UInt_64 loopTop = text->Size();
				ehs::UInt_64 jzAt = 0;
				if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
				{
					g_activeLoop = prev;
					EHS_LOG(ehs::LogType::ERR, 0, "Failed to compile while-condition in " + fnName +
						" at line index " + ehs::Str_8::FromNum(i));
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

			if (kw == "for")
			{
				ehs::Array<Token> init, cond, step;
				SplitForClauses(line, init, cond, step);
				if (init.Size())
				{
					if (!CompileStatement(compiler, text, lang, locals, stackSize, init, thisType))
					{
						EHS_LOG(ehs::LogType::WARN, 0, "Skipping unhandled for-init in " + fnName +
							" at line index " + ehs::Str_8::FromNum(i));
					}
				}
				LoopContext loopCtx;
				LoopContext *prev = g_activeLoop;
				g_activeLoop = &loopCtx;
				ehs::UInt_64 loopTop = text->Size();
				ehs::UInt_64 jzAt = 0;
				bool haveCond = cond.Size() > 0;
				if (haveCond)
				{
					if (!EmitBranchIfFalse(compiler, text, lang, locals, cond, jzAt))
					{
						g_activeLoop = prev;
						EHS_LOG(ehs::LogType::WARN, 0, "Skipping unhandled for-cond in " + fnName);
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
						EHS_LOG(ehs::LogType::WARN, 0, "Skipping unhandled for-step in " + fnName);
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
			EHS_LOG(ehs::LogType::ERR, 0, "Failed to compile statement in " + fnName +
				" at line index " + ehs::Str_8::FromNum(i));
			g_fnCompileFailed = true;
		}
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

	if (fnType == SymbolType::CONSTRUCTOR)
		thisType = CtorClassName(fnName);

	if (fnType == SymbolType::CONSTRUCTOR || fnType == SymbolType::FUNCTION)
	{
		symbol = &(*compiler->GetSymbols())[symIndex];
		BindFunctionParams(compiler, lang, symbol, lines, locals, stackSize, text);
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
			EmitLoadLocalRax64(text, thisLocal->offset);
			EmitStoreTypeIdAtRax(text, cls->GetId());
		}
	}

	ehs::Str_8 prevScope = g_activeFnScope;
	g_activeFnScope = ParentScopeOf(fnName);
	g_binOpSpillDepth = 0;
	g_binOpSpillMax = 0;
	g_spillSlotsReady = 0;
	for (ehs::UInt_32 si = 0; si < 64; ++si)
		g_spillSlotOff[si] = 0;
	g_fnStackSizePtr = &stackSize;
	g_fnCompileFailed = false;
	ehs::UInt_64 bodyEnd = FindBodyEnd(lines, fnLine);
	CompileLinesInRange(compiler, text, lang, locals, stackSize, lines, fnLine + 1, bodyEnd, thisType,
		emitDebug, debugFile, fnName);
	g_fnStackSizePtr = nullptr;
	g_activeFnScope = prevScope;
	if (g_fnCompileFailed)
	{
		EHS_LOG(ehs::LogType::ERR, 0, "Function body failed to compile: " + fnName);
	}

	ehs::UInt_32 frame = stackSize;
	if (frame % 16)
		frame += 16 - (frame % 16);
	if (frame == 0)
		frame = 16;

	PatchFrameSub(text, subRspAt, frame);

	EmitMovEaxImm32(text, 0);
	EmitEpilogue(text);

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
		for (ehs::UInt_64 li = 0; li < locals.Size(); ++li)
		{
			DebugLocal loc;
			loc.name = locals[li].name;
			loc.typeName = locals[li].typeName.Size() ? locals[li].typeName : ehs::Str_8("UInt_64");
			loc.rbpOffset = -(ehs::SInt_32)locals[li].offset;
			loc.size = locals[li].size;
			loc.isParam = li < paramCount;
			fn.locals.Push((DebugLocal &&)loc);
		}
		compiler->GetDebugInfo().AddFunction((DebugFunction &&)fn);
	}
}

void CompileGlobalSymbol(Compiler *compiler, const Language *lang, const Architecture *arch, const ehs::Array<Symbol> *symbols, const ehs::UInt_64 &index, const ehs::Vector<ehs::Array<Token>> &lines)
{
	static ehs::Byte zero[] = {0, 0, 0, 0, 0, 0, 0, 0};
	Symbol *symbol = &(*symbols)[index];

	if (symbol->GetType() == SymbolType::VARIABLE)
	{
		/* Enum member constants are immediates — no .data slot. */
		if (symbol->GetAddress() == 18446744073709551615ull)
			return;

		Section *dataSect = compiler->GetSection(".data");
		ehs::Array<Token> line = lines[symbol->GetLine()];

		const Primitive *primitive = lang->GetPrimitive(line[0].GetValue());
		if (!primitive || line.Size() < 2)
			return;

		ehs::UInt_8 byteDepth = primitive->GetByteDepth();
		if (!byteDepth)
			return;

		/* Char_8 name[N] — zero-filled byte buffer in .data */
		if (line.Size() >= 5 && line[2].GetValue() == "[" && line[3].GetType() == TokenT::NUMBER &&
			line[4].GetValue() == "]")
		{
			ehs::UInt_64 bytes = line[3].GetValue().ToDecimal<ehs::UInt_64>();
			if (!bytes)
				return;
			ehs::UInt_8 padding = (8 - (dataSect->Size() % 8)) % 8;
			if (padding)
				dataSect->Push(zero, padding);
			symbol->SetAddress(dataSect->Size());
			symbol->SetSize(bytes);
			symbol->SetValueType(ehs::Str_8("[]"));
			for (ehs::UInt_64 b = 0; b < bytes; ++b)
				dataSect->Push(0);
			return;
		}

		/* Char_8 name[] = "..." — string buffer in .data */
		if (line.Size() >= 6 && line[2].GetValue() == "[" && line[3].GetValue() == "]" &&
			line[4].GetValue() == "=" && line[5].GetType() == TokenT::STRING)
		{
			ehs::Str_8 value = line[5].GetValue();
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

		if (line.Size() < 4)
			return;

		ehs::UInt_8 padding = (byteDepth - (dataSect->Size() % byteDepth)) % byteDepth;
		if (padding)
			dataSect->Push(zero, padding);

		symbol->SetAddress(dataSect->Size());
		symbol->SetSize(byteDepth);

		if (line[3].GetType() == TokenT::NUMBER)
		{
			ehs::UInt_64 data = line[3].GetValue().ToDecimal<ehs::UInt_64>();
			dataSect->Push((ehs::Byte *)&data, byteDepth);
		}
		else if (line[3].GetType() == TokenT::BOOLEAN)
			dataSect->Push(line[3].GetValue().GetLower() == "true" ? 1 : 0);
		else if (line[3].GetType() == TokenT::STRING)
		{
			ehs::Str_8 value = line[3].GetValue();
			dataSect->Push((ehs::Byte *)&value[0], value.Size());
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

ehs::Vector<ehs::Byte> CompileIntoMachineCode(Compiler *compiler, const Language *lang, const Architecture *arch, const ehs::Vector<Token> &tokens)
{
	SetEmitArchitecture(arch);

	const ehs::Vector<ehs::Array<Token>> lines = SplitLines(tokens);

	ParseGlobalSymbols(compiler, lang, lines);
	LayoutTypes(compiler, lang, lines);

	compiler->AddSection({".data", 8});
	compiler->AddSection({".class_names", 8});
	compiler->AddSection({".class_meta", 8});
	compiler->AddSection({".text", 16});

	const ehs::Array<Symbol> *symbols = compiler->GetSymbols();
	for (ehs::UInt_64 i = 0; i < symbols->Size(); ++i)
	{
		if ((*symbols)[i].IsExternal())
			continue;
		CompileGlobalSymbol(compiler, lang, arch, symbols, i, lines);
	}

	Section *text = compiler->GetSection(".text");
	ehs::UInt_64 startCallAt = 0;
	ehs::UInt_64 exitCallAt = 0;
	const bool executable = compiler->GetMode() == CompileMode::Executable;
	const TargetOS targetOs = compiler->GetTargetOS();

	if (executable && targetOs == TargetOS::Windows)
	{
		Symbol *exitProc = compiler->GetSymbol(SymbolType::FUNCTION, "ExitProcess");
		if (!exitProc)
		{
			Symbol exitSym(SymbolType::FUNCTION, ehs::Str_8("ExitProcess"), 0);
			exitSym.SetExternal(true);
			exitSym.SetParentName(ehs::Str_8("kernel32.dll"));
			compiler->AddSymbol((Symbol &&)exitSym);
		}

		EmitSubRspImm32(text, 0x28);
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
		EmitXorEdi(text);
		startCallAt = text->Size();
		EmitCallRel32(text, 0);
		EmitMovRdiRax(text);
		if (EmitIsAArch64())
		{
			A64_EmitMovXImm64(text, 8, 1); // exit
			EmitSyscall(text);
		}
		else
		{
			EmitMovEaxImm32(text, 536870913); // 0x2000001 exit
			EmitSyscall(text);
		}
	}
	else if (executable)
	{
		EmitXorEdi(text);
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
	const ehs::UInt_64 symCount = symbols->Size();

	// Constructors before functions so call sites can resolve addresses
	for (ehs::UInt_64 i = 0; i < symCount; ++i)
	{
		Symbol *sym = &(*compiler->GetSymbols())[i];
		if (sym->IsExternal() || sym->GetType() != SymbolType::CONSTRUCTOR)
			continue;
		CompileFunction(compiler, lang, i, lines);
	}

	ehs::UInt_64 mainSymIndex = symCount; /* invalid */
	for (ehs::UInt_64 i = 0; i < symCount; ++i)
	{
		Symbol *sym = &(*compiler->GetSymbols())[i];
		if (sym->IsExternal() || sym->GetType() != SymbolType::FUNCTION)
			continue;

		ehs::Str_8 name = sym->GetName();
		CompileFunction(compiler, lang, i, lines);

		// Entry Main must be global (outside any namespace / scope).
		if (name == "Main")
			mainSymIndex = i;
	}

	if (executable)
	{
		if (mainSymIndex >= compiler->GetSymbols()->Size())
		{
			EHS_LOG(ehs::LogType::ERR, 0, "No global Main function found. Main must be declared outside any namespace.");
			return {};
		}

		PatchCallRel(text, startCallAt, (*compiler->GetSymbols())[mainSymIndex].GetAddress());
	}

	if (!text->Size())
	{
		EHS_LOG(ehs::LogType::ERR, 0, "No machine code produced.");
		return {};
	}

	ehs::Vector<ehs::Byte> machineCode;
	machineCode.Push(&(*text)[0], text->Size());
	return machineCode;
}