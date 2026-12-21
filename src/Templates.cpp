#include "arctyxLang/ArctyxCompiler.h"

#include "arctyx/compiler/DebugInfo.h"
#include "arctyx/compiler/Language.h"
#include "arctyx/compiler/Primitive.h"
#include "arctyx/linker/ArctyxLib.h"

#include <ehs/io/Console.h>
#include <ehs/Str.h>
#include <ehs/Vector.h>

struct TemplateDef
{
	ehs::Str_8 name;
	bool isClass = false;
	bool isStruct = false;
	bool isFunction = false;
	ehs::Vector<ehs::Str_8> params;
	ehs::Vector<ehs::Array<Token>> body;
	ehs::UInt_32 debugFile = 1;
	ehs::UInt_32 debugLine = 1;
	ehs::UInt_32 sourceFile = 0;
	bool fromLibrary = false;
	ehs::Str_8 sourceText;
	ehs::Vector<ehs::UInt_32> bodyFiles;
	ehs::Vector<ehs::UInt_32> bodyLines;
};

struct TypeAlias
{
	ehs::Str_8 name;
	ehs::Str_8 spelling;
	ehs::Str_8 sourceText;
};

struct TemplateUse
{
	ehs::Str_8 mangled;
	ehs::Str_8 name;
	ehs::Vector<ehs::Str_8> args;
};

static bool TplTokEqI(const Token &tok, const char *lowerLit)
{
	const ehs::Str_8 &value = tok.GetValue();
	ehs::UInt_64 n = 0;
	while (lowerLit[n])
		++n;
	if (value.Size() != n)
		return false;
	for (ehs::UInt_64 i = 0; i < n; ++i)
	{
		ehs::Char_8 c = value[i];
		if (c >= 'A' && c <= 'Z')
			c = (ehs::Char_8)(c + 32);
		if (c != (ehs::Char_8)lowerLit[i])
			return false;
	}
	return true;
}

static ehs::UInt_64 FindTemplateBodyEnd(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 startLine)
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

	return lines.Size() ? lines.Size() - 1 : 0;
}

static bool IsNameToken(const Token &tok)
{
	return tok.GetType() == TokenT::IDENTIFIER || tok.GetType() == TokenT::TYPE;
}

static bool IsOpenAngle(const Token &tok)
{
	return tok.GetValue() == "<";
}

static ehs::UInt_64 CloseAngleCount(const Token &tok)
{
	ehs::Str_8 v = tok.GetValue();
	if (!v.Size() || v[0] != '>')
		return 0;
	for (ehs::UInt_64 i = 0; i < v.Size(); ++i)
		if (v[i] != '>')
			return 0;
	return v.Size();
}

static ehs::Str_8 MangleArg(const ehs::Str_8 &arg)
{
	ehs::Str_8 out;
	ehs::UInt_64 n = arg.Size();
	while (n && arg[n - 1] == '*')
		--n;
	if (n)
		out = ehs::Str_8(&arg[0], n);
	for (ehs::UInt_64 i = n; i < arg.Size(); ++i)
		out += "$P";
	return out;
}

static ehs::Str_8 MangleName(const ehs::Str_8 &name, const ehs::Vector<ehs::Str_8> &args)
{
	ehs::Str_8 out = name;
	for (ehs::UInt_64 i = 0; i < args.Size(); ++i)
	{
		out += "$";
		out += MangleArg(args[i]);
	}
	return out;
}

static TemplateDef *FindTemplate(ehs::Vector<TemplateDef> &defs, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
		if (defs[i].name == name)
			return &defs[i];
	return nullptr;
}

static bool ParseTemplateParams(const ehs::Array<Token> &line, ehs::UInt_64 openAt, ehs::Vector<ehs::Str_8> &params,
	ehs::UInt_64 &closeAt)
{
	params.Clear();
	if (openAt >= line.Size() || !IsOpenAngle(line[openAt]))
		return false;

	ehs::UInt_64 i = openAt + 1;
	while (i < line.Size())
	{
		if (CloseAngleCount(line[i]))
		{
			closeAt = i;
			return params.Size() != 0;
		}
		if (!IsNameToken(line[i]))
			return false;
		params.Push(line[i].GetValue());
		++i;
		if (i < line.Size() && line[i].GetType() == TokenT::SEPARATOR && line[i].GetValue() == ",")
		{
			++i;
			continue;
		}
		if (i < line.Size() && CloseAngleCount(line[i]))
		{
			closeAt = i;
			return params.Size() != 0;
		}
		return false;
	}
	return false;
}

static void AppendSourceLine(ehs::Str_8 &out, const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (i)
			out += " ";
		if (line[i].GetType() == TokenT::STRING)
		{
			out += "\"";
			out += line[i].GetValue();
			out += "\"";
		}
		else
			out += line[i].GetValue();
	}
	out += "\n";
}

static bool CollectTemplatesFromLines(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<TemplateDef> &defs, ehs::Vector<ehs::UInt_8> &blank, bool fromLibrary)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> &line = lines[i];
		if (line.Size() < 4)
			continue;

		TemplateDef def;
		ehs::UInt_64 nameAt = 0;
		ehs::UInt_64 openAt = 0;

		if (line[0].GetType() == TokenT::KEYWORD)
		{
			ehs::Str_8 kw = line[0].GetValue().GetLower();
			if ((kw == "class" || kw == "struct") && IsNameToken(line[1]) && IsOpenAngle(line[2]))
			{
				def.isClass = kw == "class";
				def.isStruct = kw == "struct";
				def.name = line[1].GetValue();
				nameAt = 1;
				openAt = 2;
			}
		}

		if (!def.name.Size())
		{
			ehs::UInt_64 at = 0;
			if (line[0].GetType() == TokenT::TYPE || line[0].GetType() == TokenT::IDENTIFIER)
			{
				at = 1;
				if (at < line.Size() && line[at].GetValue() == "*")
					++at;
				if (at + 1 < line.Size() && IsNameToken(line[at]) && IsOpenAngle(line[at + 1]))
				{
					def.isFunction = true;
					def.name = line[at].GetValue();
					nameAt = at;
					openAt = at + 1;
				}
			}
		}

		if (!def.name.Size())
			continue;

		ehs::UInt_64 closeAt = 0;
		if (!ParseTemplateParams(line, openAt, def.params, closeAt))
		{
			LangErr("Invalid template parameter list for " + def.name + ".");
			return false;
		}

		ehs::UInt_64 bodyStart = i;
		bool opens = false;
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
			if (line[t].GetValue() == "{")
				opens = true;
		if (!opens && i + 1 < lines.Size() && lines[i + 1].Size() && lines[i + 1][0].GetValue() == "{")
			bodyStart = i + 1;
		ehs::UInt_64 bodyEnd = FindTemplateBodyEnd(lines, bodyStart);
		if (bodyEnd >= lines.Size() || bodyEnd < i)
		{
			LangErr("Template " + def.name + " has no body.");
			return false;
		}

		if (FindTemplate(defs, def.name))
		{
			LangErr("Template " + def.name + " is already defined.");
			return false;
		}

		for (ehs::UInt_64 b = i; b <= bodyEnd; ++b)
		{
			def.body.Push(lines[b]);
			AppendSourceLine(def.sourceText, lines[b]);
			ehs::UInt_32 bodyFile = 0;
			ehs::UInt_32 bodyLine = 0;
			if (compiler && !fromLibrary)
				compiler->GetDebugInfo().ResolveConcatLine((ehs::UInt_32)(b + 1), bodyFile, bodyLine);
			def.bodyFiles.Push(bodyFile);
			def.bodyLines.Push(bodyLine);
			if (!fromLibrary && b < blank.Size())
				blank[b] = 1;
		}

		def.fromLibrary = fromLibrary;
		if (compiler && !fromLibrary)
		{
			ehs::UInt_32 fi = 1;
			ehs::UInt_32 ol = (ehs::UInt_32)(i + 1);
			if (compiler->GetDebugInfo().ResolveConcatLine(ol, fi, ol))
			{
				def.sourceFile = fi;
				def.debugFile = fi;
				def.debugLine = ol;
			}
		}

		defs.Push((TemplateDef &&)def);
		i = bodyEnd;
		(void)nameAt;
	}

	return true;
}

static bool ParseTypeSpelling(ehs::Vector<TemplateDef> &defs, const ehs::Array<Token> &line, ehs::UInt_64 &at,
	ehs::Str_8 &spelling, ehs::Vector<TemplateUse> &uses);

static bool ParseTypeArgs(ehs::Vector<TemplateDef> &defs, const ehs::Array<Token> &line, ehs::UInt_64 openAt,
	ehs::Vector<ehs::Str_8> &args, ehs::UInt_64 &endAt, ehs::Vector<TemplateUse> &uses)
{
	args.Clear();
	if (openAt >= line.Size() || !IsOpenAngle(line[openAt]))
		return false;

	ehs::UInt_64 closesNeeded = 1;
	ehs::UInt_64 at = openAt + 1;
	while (at < line.Size() && closesNeeded)
	{
		ehs::UInt_64 closeN = CloseAngleCount(line[at]);
		if (closeN)
		{
			if (closeN < closesNeeded)
				return false;
			endAt = at;
			return args.Size() != 0;
		}

		ehs::Str_8 spelling;
		if (!ParseTypeSpelling(defs, line, at, spelling, uses))
			return false;
		args.Push((ehs::Str_8 &&)spelling);

		if (at < line.Size() && line[at].GetType() == TokenT::SEPARATOR && line[at].GetValue() == ",")
		{
			++at;
			continue;
		}
		closeN = at < line.Size() ? CloseAngleCount(line[at]) : 0;
		if (!closeN)
			return false;
		endAt = at;
		return args.Size() != 0;
	}
	return false;
}

static bool ParseTypeSpelling(ehs::Vector<TemplateDef> &defs, const ehs::Array<Token> &line, ehs::UInt_64 &at,
	ehs::Str_8 &spelling, ehs::Vector<TemplateUse> &uses)
{
	if (at >= line.Size() || !IsNameToken(line[at]))
		return false;

	ehs::Str_8 name = line[at].GetValue();
	++at;
	if (at < line.Size() && IsOpenAngle(line[at]) && FindTemplate(defs, name))
	{
		ehs::Vector<ehs::Str_8> args;
		ehs::UInt_64 endAt = 0;
		if (!ParseTypeArgs(defs, line, at, args, endAt, uses))
			return false;
		TemplateDef *def = FindTemplate(defs, name);
		if (!def || args.Size() != def->params.Size())
			return false;
		TemplateUse use;
		use.name = name;
		use.args = args;
		use.mangled = MangleName(name, args);
		uses.Push((TemplateUse &&)use);
		spelling = MangleName(name, args);
		at = endAt + 1;
	}
	else
		spelling = name;

	while (at < line.Size() && line[at].GetValue() == "*")
	{
		spelling += "*";
		++at;
	}
	return true;
}

static void PushTypeTokens(ehs::Array<Token> &out, const ehs::Str_8 &spelling)
{
	ehs::UInt_64 n = spelling.Size();
	ehs::UInt_64 stars = 0;
	while (n && spelling[n - 1] == '*')
	{
		--n;
		++stars;
	}
	ehs::Str_8 base = n ? ehs::Str_8(&spelling[0], n) : spelling;
	out.Push({TokenT::TYPE, (ehs::Str_8 &&)base});
	for (ehs::UInt_64 i = 0; i < stars; ++i)
		out.Push({TokenT::UNARY_OPERATOR, ehs::Str_8("*")});
}

static void NormalizeLineTypes(ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i + 1 < line.Size(); ++i)
	{
		if (line[i].GetType() != TokenT::IDENTIFIER)
			continue;
		if (line[i + 1].GetType() == TokenT::IDENTIFIER)
			line[i].SetType(TokenT::TYPE);
	}
}

static bool RewriteTemplateUses(ehs::Vector<TemplateDef> &defs, const ehs::Array<Token> &line, ehs::Array<Token> &out,
	ehs::Vector<TemplateUse> &uses)
{
	ehs::Vector<Token> built;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (IsNameToken(line[i]) && i + 1 < line.Size() && IsOpenAngle(line[i + 1]) &&
			FindTemplate(defs, line[i].GetValue()))
		{
			ehs::Vector<Token> split;
			ehs::UInt_64 depth = 0;
			for (ehs::UInt_64 s = 0; s < line.Size(); ++s)
			{
				if (s > i && IsOpenAngle(line[s]))
					++depth;
				ehs::UInt_64 closeN = (s > i && depth) ? CloseAngleCount(line[s]) : 0;
				if (closeN > 1)
				{
					for (ehs::UInt_64 c = 0; c < closeN; ++c)
						split.Push({TokenT::UNARY_OPERATOR, ehs::Str_8(">")});
					if (depth >= closeN)
						depth -= closeN;
					else
						depth = 0;
					continue;
				}
				if (closeN == 1 && depth)
					--depth;
				split.Push(line[s]);
			}
			ehs::Array<Token> parsedLine = split.Size() ? ehs::Array<Token>(&split[0], split.Size()) : line;

			ehs::Str_8 spelling;
			ehs::UInt_64 at = i;
			ehs::Vector<TemplateUse> found;
			if (!ParseTypeSpelling(defs, parsedLine, at, spelling, found))
			{
				LangErr("Invalid template arguments for " + line[i].GetValue() + ".");
				return false;
			}
			for (ehs::UInt_64 u = 0; u < found.Size(); ++u)
				uses.Push(found[u]);
			ehs::Array<Token> typed;
			PushTypeTokens(typed, spelling);
			bool declName = i > 0 && line[i - 1].GetType() == TokenT::KEYWORD &&
				(TplTokEqI(line[i - 1], "class") || TplTokEqI(line[i - 1], "struct"));
			if (typed.Size() && ((at < parsedLine.Size() && parsedLine[at].GetValue() == "(") || declName))
				typed[0].SetType(TokenT::IDENTIFIER);
			for (ehs::UInt_64 t = 0; t < typed.Size(); ++t)
				built.Push(typed[t]);

			if (at < parsedLine.Size())
			{
				ehs::Array<Token> rest(&parsedLine[at], parsedLine.Size() - at);
				ehs::Array<Token> restOut;
				if (!RewriteTemplateUses(defs, rest, restOut, uses))
					return false;
				for (ehs::UInt_64 s = 0; s < restOut.Size(); ++s)
					built.Push(restOut[s]);
			}
			break;
		}
		built.Push(line[i]);
	}

	out = ehs::Array<Token>();
	if (built.Size())
		out = ehs::Array<Token>(&built[0], built.Size());
	NormalizeLineTypes(out);
	return true;
}

static ehs::Str_8 ParamReplacement(const TemplateDef &def, const ehs::Vector<ehs::Str_8> &args, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < def.params.Size(); ++i)
		if (def.params[i] == name)
			return args[i];
	return {};
}

static void SubstituteParams(const TemplateDef &def, const ehs::Vector<ehs::Str_8> &args, ehs::Array<Token> &line)
{
	ehs::Vector<Token> built;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		ehs::Str_8 repl = ParamReplacement(def, args, line[i].GetValue());
		if (repl.Size() && IsNameToken(line[i]))
		{
			ehs::Array<Token> typed;
			PushTypeTokens(typed, repl);
			for (ehs::UInt_64 t = 0; t < typed.Size(); ++t)
				built.Push(typed[t]);
			continue;
		}
		built.Push(line[i]);
	}
	if (built.Size())
		line = ehs::Array<Token>(&built[0], built.Size());
	else
		line = ehs::Array<Token>();
}

static void RenameTemplateSelf(const TemplateDef &def, const ehs::Str_8 &mangled, ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (IsNameToken(line[i]) && line[i].GetValue() == def.name)
			line[i] = Token(line[i].GetType(), mangled);
	}
	NormalizeLineTypes(line);
}

static TypeAlias *FindAlias(ehs::Vector<TypeAlias> &aliases, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < aliases.Size(); ++i)
		if (aliases[i].name == name)
			return &aliases[i];
	return nullptr;
}

static ehs::UInt_32 LineSourceFile(Compiler *compiler, ehs::UInt_64 lineIndex)
{
	if (!compiler)
		return 0;
	ehs::UInt_32 fi = 0;
	ehs::UInt_32 ol = 0;
	if (!compiler->GetDebugInfo().ResolveConcatLine((ehs::UInt_32)(lineIndex + 1), fi, ol))
		return 0;
	return fi;
}

static bool CollectAliasesFromLines(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<TemplateDef> &defs, ehs::Vector<TypeAlias> &aliases, ehs::Vector<ehs::UInt_8> &blank,
	ehs::Vector<TemplateUse> &usesOut, bool fromLibrary)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> &line = lines[i];
		if (line.Size() < 4 || line[0].GetType() != TokenT::KEYWORD ||
			!TplTokEqI(line[0], "alias"))
			continue;

		if (!IsNameToken(line[1]) || line[2].GetValue() != "=")
		{
			LangErr("Alias must be written as Alias Name = Template<Args>.");
			return false;
		}

		ehs::Str_8 aliasName = line[1].GetValue();
		if (FindAlias(aliases, aliasName) || FindTemplate(defs, aliasName))
		{
			LangErr("Alias " + aliasName + " is already defined.");
			return false;
		}

		if (!IsNameToken(line[3]) || line.Size() < 5 || !IsOpenAngle(line[4]))
		{
			LangErr("Alias " + aliasName + " must name a class template instance.");
			return false;
		}

		TemplateDef *target = FindTemplate(defs, line[3].GetValue());
		if (!target || target->isFunction)
		{
			LangErr("Alias " + aliasName + " must name a class template instance.");
			return false;
		}

		if (!fromLibrary)
		{
			if (target->fromLibrary)
			{
				LangErr("Alias " + aliasName +
					" must be declared with the template that owns it.");
				return false;
			}
			ehs::UInt_32 aliasFile = LineSourceFile(compiler, i);
			if (aliasFile && target->sourceFile && aliasFile != target->sourceFile)
			{
				LangErr("Alias " + aliasName +
					" must be declared in the same source as " + target->name + ".");
				return false;
			}
		}

		ehs::Vector<Token> split;
		ehs::UInt_64 depth = 0;
		for (ehs::UInt_64 s = 3; s < line.Size(); ++s)
		{
			if (s > 3 && IsOpenAngle(line[s]))
				++depth;
			ehs::UInt_64 closeN = (s > 3 && depth) ? CloseAngleCount(line[s]) : 0;
			if (closeN > 1)
			{
				for (ehs::UInt_64 c = 0; c < closeN; ++c)
					split.Push({TokenT::UNARY_OPERATOR, ehs::Str_8(">")});
				if (depth >= closeN)
					depth -= closeN;
				else
					depth = 0;
				continue;
			}
			if (closeN == 1 && depth)
				--depth;
			split.Push(line[s]);
		}
		ehs::Array<Token> parsed = split.Size() ? ehs::Array<Token>(&split[0], split.Size()) : line;
		ehs::UInt_64 at = 0;
		ehs::Str_8 spelling;
		ehs::Vector<TemplateUse> uses;
		if (!ParseTypeSpelling(defs, parsed, at, spelling, uses) || !uses.Size() || at != parsed.Size())
		{
			LangErr("Alias " + aliasName + " must name a class template instance.");
			return false;
		}
		for (ehs::UInt_64 u = 0; u < uses.Size(); ++u)
			usesOut.Push(uses[u]);

		TypeAlias alias;
		alias.name = aliasName;
		alias.spelling = spelling;
		AppendSourceLine(alias.sourceText, line);
		aliases.Push((TypeAlias &&)alias);

		if (!fromLibrary && i < blank.Size())
			blank[i] = 1;
	}
	return true;
}

static bool RewriteAliasUses(ehs::Vector<TypeAlias> &aliases, const ehs::Array<Token> &line, ehs::Array<Token> &out)
{
	ehs::Vector<Token> built;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		TypeAlias *alias = IsNameToken(line[i]) ? FindAlias(aliases, line[i].GetValue()) : nullptr;
		if (!alias)
		{
			built.Push(line[i]);
			continue;
		}

		ehs::Array<Token> typed;
		PushTypeTokens(typed, alias->spelling);
		bool declName = i > 0 && line[i - 1].GetType() == TokenT::KEYWORD &&
			(TplTokEqI(line[i - 1], "class") || TplTokEqI(line[i - 1], "struct"));
		if (typed.Size() && ((i + 1 < line.Size() && line[i + 1].GetValue() == "(") || declName))
			typed[0].SetType(TokenT::IDENTIFIER);
		for (ehs::UInt_64 t = 0; t < typed.Size(); ++t)
			built.Push(typed[t]);
	}

	out = ehs::Array<Token>();
	if (built.Size())
		out = ehs::Array<Token>(&built[0], built.Size());
	NormalizeLineTypes(out);
	return true;
}

static bool AlreadyUsed(const ehs::Vector<ehs::Str_8> &done, const ehs::Str_8 &mangled)
{
	for (ehs::UInt_64 i = 0; i < done.Size(); ++i)
		if (done[i] == mangled)
			return true;
	return false;
}

static void MapAppendedLine(Compiler *compiler, const TemplateDef &def, ehs::UInt_64 bodyIndex)
{
	if (!compiler)
		return;
	ehs::UInt_32 fileIndex = def.debugFile;
	ehs::UInt_32 origLine = def.debugLine;
	if (bodyIndex < def.bodyFiles.Size() && def.bodyFiles[bodyIndex] && def.bodyLines[bodyIndex])
	{
		fileIndex = def.bodyFiles[bodyIndex];
		origLine = def.bodyLines[bodyIndex];
	}
	compiler->GetDebugInfo().MapConcatLine(fileIndex, origLine);
}

bool ExpandTemplates(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<ehs::Array<Token>> &out)
{
	out.Clear();
	if (compiler)
		compiler->SetTemplateSource({});

	ehs::Vector<ehs::Array<Token>> work;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
		work.Push(lines[i]);

	ehs::Vector<TemplateDef> defs;
	ehs::Vector<ehs::UInt_8> blank;
	for (ehs::UInt_64 i = 0; i < work.Size(); ++i)
		blank.Push(0);

	if (!CollectTemplatesFromLines(compiler, work, defs, blank, false))
		return false;

	ehs::Vector<ehs::Vector<ehs::Array<Token>>> libraryLines;
	if (compiler)
	{
		const ehs::Array<ArctyxLib> *libs = compiler->GetLibraries();
		for (ehs::UInt_64 li = 0; libs && li < libs->Size(); ++li)
		{
			const ehs::Str_8 &src = (*libs)[li].GetTemplates();
			ehs::Vector<ehs::Array<Token>> libLines;
			if (src.Size())
			{
				ClearErrorLine();
				ehs::Vector<Token> tokens = TokenizeArctyx(lang, src);
				libLines = SplitArctyxLines(tokens);
				ehs::Vector<ehs::UInt_8> ignored;
				if (!CollectTemplatesFromLines(compiler, libLines, defs, ignored, true))
					return false;
			}
			libraryLines.Push((ehs::Vector<ehs::Array<Token>> &&)libLines);
		}
	}

	ehs::Vector<TypeAlias> aliases;
	ehs::Vector<TemplateUse> pending;
	if (!CollectAliasesFromLines(compiler, work, defs, aliases, blank, pending, false))
		return false;
	for (ehs::UInt_64 li = 0; li < libraryLines.Size(); ++li)
	{
		ehs::Vector<ehs::UInt_8> ignored;
		if (!CollectAliasesFromLines(compiler, libraryLines[li], defs, aliases, ignored, pending, true))
			return false;
	}

	ehs::Str_8 stored;
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
		stored += defs[i].sourceText;
	for (ehs::UInt_64 i = 0; i < aliases.Size(); ++i)
		stored += aliases[i].sourceText;
	if (compiler)
		compiler->SetTemplateSource((ehs::Str_8 &&)stored);

	for (ehs::UInt_64 i = 0; i < work.Size(); ++i)
	{
		if (blank[i])
		{
			out.Push(ehs::Array<Token>());
			continue;
		}
		ehs::Array<Token> aliased;
		ehs::Array<Token> rewritten;
		if (!RewriteAliasUses(aliases, work[i], aliased))
			return false;
		if (!RewriteTemplateUses(defs, aliased, rewritten, pending))
			return false;
		out.Push((ehs::Array<Token> &&)rewritten);
	}

	ehs::Vector<ehs::Str_8> done;
	for (ehs::UInt_64 p = 0; p < pending.Size(); ++p)
	{
		if (AlreadyUsed(done, pending[p].mangled))
			continue;

		TemplateDef *def = FindTemplate(defs, pending[p].name);
		if (!def || pending[p].args.Size() != def->params.Size())
		{
			LangErr("Template argument count does not match " + pending[p].name + ".");
			return false;
		}

		done.Push(pending[p].mangled);
		for (ehs::UInt_64 b = 0; b < def->body.Size(); ++b)
		{
			ehs::Array<Token> line = def->body[b];
			SubstituteParams(*def, pending[p].args, line);
			ehs::Array<Token> aliased;
			ehs::Array<Token> rewritten;
			if (!RewriteAliasUses(aliases, line, aliased))
				return false;
			if (!RewriteTemplateUses(defs, aliased, rewritten, pending))
				return false;
			RenameTemplateSelf(*def, pending[p].mangled, rewritten);
			out.Push((ehs::Array<Token> &&)rewritten);
			MapAppendedLine(compiler, *def, b);
		}
	}

	return true;
}
