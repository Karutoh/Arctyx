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
	bool isMethod = false;
	ehs::Str_8 owner;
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
	ehs::UInt_64 defIndex = 0;
};

static bool TplTokEq(const Token &tok, const char *lit)
{
	return tok.GetValue() == lit;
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

static bool IsOverloadOperatorName(const ehs::Str_8 &op)
{
	return op == "=" || op == "+" || op == "-" || op == "*" || op == "/" || op == "%" ||
		op == "<" || op == ">" || op == "<=" || op == ">=" || op == "==" || op == "!=" ||
		op == "&&" || op == "||" || op == "&" || op == "|" || op == "^" || op == "<<" ||
		op == ">>" || op == "++" || op == "--" ||
		op == "+=" || op == "-=" || op == "*=" || op == "/=" || op == "%=" ||
		op == "&=" || op == "|=" || op == "^=" || op == "<<=" || op == ">>=";
}

static bool IsTemplateHead(const Token &tok)
{
	if (IsNameToken(tok))
		return true;
	if (tok.GetType() != TokenT::UNARY_OPERATOR && tok.GetType() != TokenT::COMPOUND_OPERATOR)
		return false;
	return IsOverloadOperatorName(tok.GetValue());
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

static bool SkipTemplateReturnType(const ehs::Array<Token> &line, ehs::UInt_64 &at)
{
	if (at >= line.Size() || !IsNameToken(line[at]))
		return false;
	++at;
	if (at < line.Size() && IsOpenAngle(line[at]))
	{
		ehs::UInt_64 depth = 1;
		++at;
		while (at < line.Size() && depth)
		{
			if (IsOpenAngle(line[at]))
				++depth;
			else
			{
				const ehs::UInt_64 closeN = CloseAngleCount(line[at]);
				if (closeN)
				{
					if (closeN >= depth)
						depth = 0;
					else
						depth -= closeN;
				}
			}
			++at;
		}
		if (depth)
			return false;
	}
	while (at < line.Size() && (line[at].GetValue() == "*" || line[at].GetValue() == "&"))
		++at;
	return true;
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
		if (!defs[i].isMethod && defs[i].name == name)
			return &defs[i];
	return nullptr;
}

static ehs::UInt_64 FindTemplateIndex(ehs::Vector<TemplateDef> &defs, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
		if (defs[i].name == name)
			return i;
	return defs.Size();
}

static bool ParseTplParamType(const ehs::Array<Token> &line, ehs::UInt_64 &at, ehs::UInt_64 close,
	ehs::Str_8 &name, ehs::Vector<ehs::Str_8> &args, ehs::UInt_64 &stars);

static ehs::Str_8 FunctionTemplateSig(const TemplateDef &def, const ehs::Vector<ehs::Str_8> *args)
{
	ehs::Str_8 sig;
	if (!def.isFunction || !def.body.Size())
		return sig;
	const ehs::Array<Token> &line = def.body[0];
	ehs::UInt_64 open = 0, close = 0;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (line[i].GetValue() == "(")
			open = i;
		if (line[i].GetValue() == ")")
			close = i;
	}
	if (!open || close <= open)
		return sig;
	if (close == open + 1)
		return ehs::Str_8("V");

	ehs::UInt_64 at = open + 1;
	bool first = true;
	while (at < close)
	{
		ehs::Str_8 name;
		ehs::Vector<ehs::Str_8> nested;
		ehs::UInt_64 stars = 0;
		if (!ParseTplParamType(line, at, close, name, nested, stars))
			break;
		if (at < close && line[at].GetType() == TokenT::IDENTIFIER)
			++at;
		if (at < close && line[at].GetValue() == ",")
			++at;

		ehs::Str_8 ty = name;
		if (nested.Size())
		{
			ehs::Vector<ehs::Str_8> inst;
			for (ehs::UInt_64 n = 0; n < nested.Size(); ++n)
			{
				ehs::Str_8 one = nested[n];
				ehs::Str_8 base;
				ehs::UInt_64 nestedStars = 0;
				ehs::UInt_64 cut = one.Size();
				while (cut && one[cut - 1] == '*')
					--cut;
				base = cut ? ehs::Str_8(&one[0], cut) : ehs::Str_8();
				nestedStars = one.Size() - cut;
				if (args)
				{
					for (ehs::UInt_64 p = 0; p < def.params.Size(); ++p)
						if (def.params[p] == base && p < args->Size())
							base = (*args)[p];
				}
				one = base;
				for (ehs::UInt_64 s = 0; s < nestedStars; ++s)
					one += "*";
				inst.Push((ehs::Str_8 &&)one);
			}
			ty = MangleName(name, inst);
		}
		else if (args)
		{
			for (ehs::UInt_64 p = 0; p < def.params.Size(); ++p)
				if (def.params[p] == name && p < args->Size())
					ty = (*args)[p];
		}
		for (ehs::UInt_64 s = 0; s < stars; ++s)
			ty += "$P";
		if (!first)
			sig += "$";
		sig += ty;
		first = false;
	}
	return sig.Size() ? sig : ehs::Str_8("V");
}

static ehs::Str_8 MangleFunctionInstance(const TemplateDef &def, const ehs::Vector<ehs::Str_8> &args)
{
	return MangleName(def.name, args) + "#" + FunctionTemplateSig(def, &args);
}

static bool SameFunctionTemplateSig(const TemplateDef &a, const TemplateDef &b)
{
	return a.isFunction && b.isFunction && a.name == b.name && a.owner == b.owner &&
		FunctionTemplateSig(a, nullptr) == FunctionTemplateSig(b, nullptr);
}

static TemplateDef *FindMethodTemplate(ehs::Vector<TemplateDef> &defs, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
		if (defs[i].isMethod && defs[i].name == name)
			return &defs[i];
	return nullptr;
}

static TemplateDef *FindFreeTemplate(ehs::Vector<TemplateDef> &defs, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
		if (!defs[i].isMethod && defs[i].name == name)
			return &defs[i];
	return nullptr;
}

static void QueueTemplateUse(ehs::Vector<TemplateDef> &defs, const ehs::Str_8 &name,
	const ehs::Vector<ehs::Str_8> &args, ehs::Vector<TemplateUse> &uses)
{
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
	{
		if (defs[i].isMethod || defs[i].name != name || args.Size() != defs[i].params.Size())
			continue;
		TemplateUse use;
		use.name = name;
		use.args = args;
		use.defIndex = i;
		use.mangled = defs[i].isFunction ? MangleFunctionInstance(defs[i], args) : MangleName(name, args);
		uses.Push((TemplateUse &&)use);
		if (!defs[i].isFunction)
			return;
	}
}

Symbol *FindClassByName(Compiler *compiler, const ehs::Str_8 &typeName);

static bool TypeIsOrDerives(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> *lines,
	const ehs::Str_8 &typeName, const ehs::Str_8 &owner);

static ehs::Str_8 ResolveMethodOwner(Compiler *compiler, ehs::Vector<TemplateDef> &defs,
	const ehs::Vector<ehs::Array<Token>> *lines, ehs::UInt_64 lineIndex, const ehs::Array<Token> &line,
	ehs::UInt_64 methodAt, const ehs::Str_8 *thisClass);

static void QueueMethodUse(Compiler *compiler, ehs::Vector<TemplateDef> &defs, const ehs::Str_8 &name,
	const ehs::Vector<ehs::Str_8> &args, ehs::Vector<TemplateUse> &uses,
	const ehs::Vector<ehs::Array<Token>> *lines, const ehs::Str_8 &owner)
{
	ehs::UInt_64 matched = 0;
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
	{
		if (!defs[i].isMethod || defs[i].name != name || args.Size() != defs[i].params.Size())
			continue;
		if (owner.Size() && defs[i].owner != owner && !TypeIsOrDerives(compiler, lines, owner, defs[i].owner))
			continue;
		++matched;
		TemplateUse use;
		use.name = name;
		use.args = args;
		use.defIndex = i;
		use.mangled = MangleFunctionInstance(defs[i], args);
		uses.Push((TemplateUse &&)use);
	}
	if (matched || !owner.Size())
		return;
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
	{
		if (!defs[i].isMethod || defs[i].name != name || args.Size() != defs[i].params.Size())
			continue;
		TemplateUse use;
		use.name = name;
		use.args = args;
		use.defIndex = i;
		use.mangled = MangleFunctionInstance(defs[i], args);
		uses.Push((TemplateUse &&)use);
	}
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
		if (IsNameToken(line[i]) && i + 1 < line.Size() && IsNameToken(line[i + 1]) &&
			(line[i].GetType() == TokenT::TYPE || line[i].GetType() == TokenT::IDENTIFIER))
		{
			params.Push(line[i + 1].GetValue());
			i += 2;
		}
		else if (IsNameToken(line[i]))
		{
			params.Push(line[i].GetValue());
			++i;
		}
		else
			return false;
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

/* Writes a literal so that tokenizing it again gives the same contents. */
static void AppendLiteral(ehs::Str_8 &out, const Token &tok)
{
	const char *quote = tok.GetType() == TokenT::STRING ? "\"" : "'";
	const ehs::Str_8 &text = tok.GetLiteral();
	out += quote;
	for (ehs::UInt_64 i = 0; i < text.Size(); ++i)
	{
		const ehs::Char_8 c = text[i];
		if (c == '\n')
			out += "\\n";
		else if (c == '\t')
			out += "\\t";
		else if (c == '\r')
			out += "\\r";
		else if (c == '\0')
			out += "\\0";
		else
		{
			if (c == '\\' || c == '"' || c == '\'')
				out += "\\";
			out.Push(c);
		}
	}
	out += quote;
}

static void AppendSourceLine(ehs::Str_8 &out, const ehs::Array<Token> &line)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (i)
			out += " ";
		if (line[i].GetType() == TokenT::STRING || line[i].GetType() == TokenT::CHARACTER)
			AppendLiteral(out, line[i]);
		else
			out += line[i].GetValue();
	}
	out += "\n";
}

static bool IsTplModifier(const Token &tok);

static bool DeclaresTypeName(const Token &tok)
{
	return tok.GetType() == TokenT::KEYWORD &&
		(TplTokEq(tok, "Class") || TplTokEq(tok, "Struct") || TplTokEq(tok, "Interface"));
}

static void NoteClassScope(const ehs::Array<Token> &line, ehs::Str_8 &pendingClass, bool &pendingStruct,
	ehs::Vector<ehs::Str_8> &owners, ehs::Vector<ehs::UInt_8> &ownerStructs,
	ehs::Vector<ehs::UInt_64> &ownerDepths, ehs::UInt_64 &depth)
{
	if (line.Size() >= 2 && DeclaresTypeName(line[0]) && IsNameToken(line[1]))
	{
		pendingClass = line[1].GetValue();
		pendingStruct = TplTokEq(line[0], "Struct");
	}
	for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
	{
		if (line[t].GetType() != TokenT::ENCAPSULATOR)
			continue;
		if (line[t].GetValue() == "{")
		{
			++depth;
			if (pendingClass.Size())
			{
				owners.Push(pendingClass);
				ownerStructs.Push(pendingStruct ? 1 : 0);
				ownerDepths.Push(depth);
				pendingClass = ehs::Str_8();
				pendingStruct = false;
			}
		}
		else if (line[t].GetValue() == "}")
		{
			if (owners.Size() && depth == ownerDepths[ownerDepths.Size() - 1])
			{
				owners.Pop();
				ownerStructs.Pop();
				ownerDepths.Pop();
			}
			if (depth)
				--depth;
		}
	}
}

static bool CollectTemplatesFromLines(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<TemplateDef> &defs, ehs::Vector<ehs::UInt_8> &blank, bool fromLibrary)
{
	ehs::Str_8 pendingClass;
	bool pendingStruct = false;
	ehs::Vector<ehs::Str_8> owners;
	ehs::Vector<ehs::UInt_8> ownerStructs;
	ehs::Vector<ehs::UInt_64> ownerDepths;
	ehs::UInt_64 depth = 0;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> &line = lines[i];
		NoteClassScope(line, pendingClass, pendingStruct, owners, ownerStructs, ownerDepths, depth);
		const ehs::Str_8 classOwner = owners.Size() ? owners[owners.Size() - 1] : ehs::Str_8();
		const bool structOwner = ownerStructs.Size() && ownerStructs[ownerStructs.Size() - 1];
		if (line.Size() < 4)
			continue;

		TemplateDef def;
		ehs::UInt_64 nameAt = 0;
		ehs::UInt_64 openAt = 0;

		if (line[0].GetType() == TokenT::KEYWORD)
		{
			const ehs::Str_8 &kw = line[0].GetValue();
			if ((kw == "Class" || kw == "Struct") && IsNameToken(line[1]) && IsOpenAngle(line[2]))
			{
				def.isClass = kw == "Class";
				def.isStruct = kw == "Struct";
				def.name = line[1].GetValue();
				nameAt = 1;
				openAt = 2;
			}
		}

		if (!def.name.Size())
		{
			ehs::UInt_64 at = 0;
			while (at < line.Size() && IsTplModifier(line[at]))
				++at;
			if (SkipTemplateReturnType(line, at) && at + 1 < line.Size() &&
				IsTemplateHead(line[at]) && IsOpenAngle(line[at + 1]))
			{
				def.isFunction = true;
				def.name = line[at].GetValue();
				nameAt = at;
				openAt = at + 1;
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

		if (def.isStruct)
		{
			for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
			{
				if (line[t].GetValue() == ":")
				{
					LangErr("A struct cannot inherit.");
					return false;
				}
			}
			for (ehs::UInt_64 b = i + 1; b <= bodyEnd; ++b)
			{
				for (ehs::UInt_64 t = 0; t < lines[b].Size(); ++t)
				{
					if (lines[b][t].GetValue() == "(")
					{
						SetErrorLine(b);
						LangErr("A struct has fields only.");
						return false;
					}
				}
			}
		}

		if (def.isFunction && classOwner.Size())
		{
			if (structOwner)
			{
				LangErr("A struct has fields only.");
				return false;
			}
			def.isMethod = true;
			def.owner = classOwner;
		}

		TemplateDef *existing = def.isMethod ? FindMethodTemplate(defs, def.name) : FindTemplate(defs, def.name);
		if (existing)
		{
			bool clash = !def.isFunction || !existing->isFunction;
			if (!clash)
			{
				for (ehs::UInt_64 d = 0; d < defs.Size(); ++d)
					if (SameFunctionTemplateSig(defs[d], def))
						clash = true;
			}
			if (clash)
			{
				LangErr("Template " + def.name + " is already defined.");
				return false;
			}
		}

		if (def.isMethod && def.owner.Size())
		{
			def.sourceText += "Class ";
			def.sourceText += def.owner;
			def.sourceText += "\n{\n";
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
		if (def.isMethod && def.owner.Size())
			def.sourceText += "}\n";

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
		for (ehs::UInt_64 b = i + 1; b <= bodyEnd; ++b)
			NoteClassScope(lines[b], pendingClass, pendingStruct, owners, ownerStructs, ownerDepths, depth);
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
		if (line[at].GetType() == TokenT::NUMBER)
		{
			spelling = line[at].GetValue();
			++at;
		}
		else if (!ParseTypeSpelling(defs, line, at, spelling, uses))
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
	if (at >= line.Size() || !IsTemplateHead(line[at]))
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
		if (!def)
			return false;
		bool arityOk = false;
		for (ehs::UInt_64 d = 0; d < defs.Size(); ++d)
			if (defs[d].name == name && args.Size() == defs[d].params.Size())
				arityOk = true;
		if (!arityOk)
			return false;
		QueueTemplateUse(defs, name, args, uses);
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

static bool RewriteTemplateUses(Compiler *compiler, ehs::Vector<TemplateDef> &defs, const ehs::Array<Token> &line,
	ehs::Array<Token> &out, ehs::Vector<TemplateUse> &uses, const ehs::Vector<ehs::Array<Token>> *lines,
	ehs::UInt_64 lineIndex, const ehs::Str_8 *thisClass)
{
	ehs::Vector<Token> built;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		const bool methodSep = i >= 2 && (line[i - 1].GetValue() == "." || line[i - 1].GetValue() == "->" ||
			line[i - 1].GetValue() == "::");
		const bool methodCall = methodSep && FindMethodTemplate(defs, line[i].GetValue());
		if (IsTemplateHead(line[i]) && i + 1 < line.Size() && IsOpenAngle(line[i + 1]) &&
			(FindTemplate(defs, line[i].GetValue()) || methodCall))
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
			if (methodCall)
			{
				ehs::Vector<ehs::Str_8> args;
				ehs::UInt_64 endAt = 0;
				at = i + 1;
				if (!ParseTypeArgs(defs, parsedLine, at, args, endAt, found))
				{
					LangErr("Invalid template arguments for " + line[i].GetValue() + ".");
					return false;
				}
				ehs::Str_8 owner = ResolveMethodOwner(compiler, defs, lines, lineIndex, line, i, thisClass);
				QueueMethodUse(compiler, defs, line[i].GetValue(), args, found, lines, owner);
				spelling = MangleName(line[i].GetValue(), args);
				at = endAt + 1;
			}
			else if (!ParseTypeSpelling(defs, parsedLine, at, spelling, found))
			{
				LangErr("Invalid template arguments for " + line[i].GetValue() + ".");
				return false;
			}
			for (ehs::UInt_64 u = 0; u < found.Size(); ++u)
				uses.Push(found[u]);
			ehs::Array<Token> typed;
			PushTypeTokens(typed, spelling);
			bool declName = i > 0 && line[i - 1].GetType() == TokenT::KEYWORD &&
				(TplTokEq(line[i - 1], "Class") || TplTokEq(line[i - 1], "Struct"));
			if (typed.Size() && ((at < parsedLine.Size() && parsedLine[at].GetValue() == "(") || declName))
				typed[0].SetType(TokenT::IDENTIFIER);
			for (ehs::UInt_64 t = 0; t < typed.Size(); ++t)
				built.Push(typed[t]);

			if (at < parsedLine.Size())
			{
				ehs::Array<Token> rest(&parsedLine[at], parsedLine.Size() - at);
				ehs::Array<Token> restOut;
				if (!RewriteTemplateUses(compiler, defs, rest, restOut, uses, lines, lineIndex, thisClass))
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
			bool numeric = repl.Size() != 0;
			for (ehs::UInt_64 n = 0; n < repl.Size(); ++n)
				if (repl[n] < '0' || repl[n] > '9')
					numeric = false;
			if (numeric)
			{
				built.Push({TokenT::NUMBER, repl});
				continue;
			}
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

static void StripOwnTemplateArgs(const TemplateDef &def, ehs::Array<Token> &line)
{
	ehs::UInt_64 nameAt = line.Size();
	if ((def.isClass || def.isStruct) && line.Size() >= 3 &&
		line[0].GetType() == TokenT::KEYWORD &&
		(TplTokEq(line[0], "Class") || TplTokEq(line[0], "Struct")) &&
		line[1].GetValue() == def.name && IsOpenAngle(line[2]))
		nameAt = 1;
	else if (def.isFunction)
	{
		for (ehs::UInt_64 i = 0; i + 1 < line.Size(); ++i)
		{
			if (line[i].GetValue() == def.name && IsOpenAngle(line[i + 1]))
			{
				nameAt = i;
				break;
			}
		}
	}
	if (nameAt >= line.Size() || nameAt + 1 >= line.Size() || !IsOpenAngle(line[nameAt + 1]))
		return;

	ehs::UInt_64 depth = 1;
	ehs::UInt_64 at = nameAt + 2;
	while (at < line.Size() && depth)
	{
		if (IsOpenAngle(line[at]))
			++depth;
		ehs::UInt_64 closeN = CloseAngleCount(line[at]);
		if (closeN)
		{
			if (depth > closeN)
				depth -= closeN;
			else
				depth = 0;
		}
		++at;
	}
	if (depth)
		return;

	ehs::Vector<Token> built;
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (i > nameAt && i < at)
			continue;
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
		if (!IsTemplateHead(line[i]) || line[i].GetValue() != def.name)
			continue;
		/* Function templates named '+' must not rewrite every '+' in the body. */
		if (def.isFunction && (i + 1 >= line.Size() || line[i + 1].GetValue() != "("))
			continue;
		TokenT kind = def.isFunction ? TokenT::IDENTIFIER : line[i].GetType();
		line[i] = Token(kind, mangled);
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
			!TplTokEq(line[0], "Alias"))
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
			(TplTokEq(line[i - 1], "Class") || TplTokEq(line[i - 1], "Struct"));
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

static ehs::Str_8 TemplateUseKey(const TemplateDef &def, const ehs::Str_8 &mangled)
{
	if (!def.isMethod)
		return mangled;
	return def.owner + "." + mangled;
}

static bool LineDeclaresType(const ehs::Array<Token> &line, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i + 1 < line.Size(); ++i)
	{
		if (!DeclaresTypeName(line[i]))
			continue;
		if (IsNameToken(line[i + 1]) && line[i + 1].GetValue() == name)
			return true;
	}
	return false;
}

static void AppendOwnerStubLine(Compiler *compiler, ehs::Vector<ehs::Array<Token>> &lines, const TemplateDef &def,
	const ehs::Array<Token> &line)
{
	lines.Push(line);
	if (compiler)
		compiler->GetDebugInfo().MapConcatLine(def.debugFile, def.debugLine);
}

static bool FindOwnerClose(const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &owner, ehs::UInt_64 &closeAt);

static bool EnsureOwnerClass(Compiler *compiler, ehs::Vector<ehs::Array<Token>> &lines, const TemplateDef &def,
	ehs::UInt_64 &closeAt)
{
	if (FindOwnerClose(lines, def.owner, closeAt))
		return true;
	if (!compiler || !def.owner.Size())
		return false;
	Symbol *cls = FindClassByName(compiler, def.owner);
	if (!cls || !cls->IsExternal())
		return false;

	ehs::Vector<Token> head;
	head.Push({TokenT::KEYWORD, ehs::Str_8("Class")});
	head.Push({TokenT::IDENTIFIER, def.owner});
	AppendOwnerStubLine(compiler, lines, def, ehs::Array<Token>(&head[0], head.Size()));
	ehs::Vector<Token> open;
	open.Push({TokenT::ENCAPSULATOR, ehs::Str_8("{")});
	AppendOwnerStubLine(compiler, lines, def, ehs::Array<Token>(&open[0], open.Size()));
	ehs::Vector<Token> close;
	close.Push({TokenT::ENCAPSULATOR, ehs::Str_8("}")});
	AppendOwnerStubLine(compiler, lines, def, ehs::Array<Token>(&close[0], close.Size()));
	return FindOwnerClose(lines, def.owner, closeAt);
}

static bool FindOwnerClose(const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &owner, ehs::UInt_64 &closeAt)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		if (!LineDeclaresType(lines[i], owner))
			continue;
		ehs::UInt_64 bodyStart = i;
		bool opens = false;
		for (ehs::UInt_64 t = 0; t < lines[i].Size(); ++t)
			if (lines[i][t].GetValue() == "{")
				opens = true;
		if (!opens && i + 1 < lines.Size() && lines[i + 1].Size() && lines[i + 1][0].GetValue() == "{")
			bodyStart = i + 1;
		closeAt = FindTemplateBodyEnd(lines, bodyStart);
		if (closeAt < lines.Size() && closeAt >= bodyStart)
			return true;
	}
	return false;
}

static void InsertExpandedLine(ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 at, const ehs::Array<Token> &line)
{
	lines.Push(ehs::Array<Token>());
	for (ehs::UInt_64 i = lines.Size() - 1; i > at; --i)
		lines[i] = lines[i - 1];
	lines[at] = line;
}

static void BodyDebugLine(const TemplateDef &def, ehs::UInt_64 bodyIndex, ehs::UInt_32 &fileIndex, ehs::UInt_32 &origLine)
{
	fileIndex = def.debugFile;
	origLine = def.debugLine;
	if (bodyIndex < def.bodyFiles.Size() && def.bodyFiles[bodyIndex] && def.bodyLines[bodyIndex])
	{
		fileIndex = def.bodyFiles[bodyIndex];
		origLine = def.bodyLines[bodyIndex];
	}
}

static bool CollectTemplatesFromExpanded(Compiler *compiler, ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<TemplateDef> &defs)
{
	ehs::Vector<ehs::UInt_8> blank;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
		blank.Push(0);
	if (!CollectTemplatesFromLines(compiler, lines, defs, blank, false))
		return false;
	for (ehs::UInt_64 i = 0; i < lines.Size() && i < blank.Size(); ++i)
		if (blank[i])
			lines[i] = ehs::Array<Token>();
	return true;
}

static bool RewriteExpandedLines(Compiler *compiler, ehs::Vector<TemplateDef> &defs, ehs::Vector<TypeAlias> &aliases,
	ehs::Vector<ehs::Array<Token>> &lines, ehs::Vector<TemplateUse> &pending)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		if (!lines[i].Size())
			continue;
		SetErrorLine(i);
		ehs::Array<Token> aliased;
		ehs::Array<Token> rewritten;
		if (!RewriteAliasUses(aliases, lines[i], aliased))
			return false;
		if (!RewriteTemplateUses(compiler, defs, aliased, rewritten, pending, &lines, i, nullptr))
			return false;
		lines[i] = (ehs::Array<Token> &&)rewritten;
	}
	return true;
}

static bool IsTplModifier(const Token &tok)
{
	return tok.GetType() == TokenT::KEYWORD &&
		(TplTokEq(tok, "Const") || TplTokEq(tok, "Static") || TplTokEq(tok, "Priv") ||
		 TplTokEq(tok, "Prot") || TplTokEq(tok, "Mv") || TplTokEq(tok, "Virt"));
}

static bool IsTplParamName(const ehs::Vector<ehs::Str_8> &params, const ehs::Str_8 &name)
{
	for (ehs::UInt_64 i = 0; i < params.Size(); ++i)
		if (params[i] == name)
			return true;
	return false;
}

static void SplitTypeStars(const ehs::Str_8 &spelling, ehs::Str_8 &base, ehs::UInt_64 &stars)
{
	stars = 0;
	ehs::UInt_64 n = spelling.Size();
	while (n && spelling[n - 1] == '*')
	{
		--n;
		++stars;
	}
	base = n ? ehs::Str_8(&spelling[0], n) : ehs::Str_8();
}

static bool DeclaredTypeOnLine(const ehs::Array<Token> &line, const ehs::Str_8 &name, ehs::Str_8 &spelling)
{
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		if (line[i].GetType() != TokenT::IDENTIFIER || line[i].GetValue() != name)
			continue;
		if (!i)
			continue;
		ehs::UInt_64 j = i - 1;
		ehs::UInt_64 stars = 0;
		/* Type &name. The type check keeps x & name out. */
		if (j && line[j].GetValue() == "&" && line[j - 1].GetType() == TokenT::TYPE)
			--j;
		while (j < line.Size() && line[j].GetValue() == "*")
		{
			++stars;
			if (!j)
				break;
			--j;
		}
		if (j >= line.Size() || !IsNameToken(line[j]) || IsTplModifier(line[j]))
			continue;
		if (line[j].GetType() == TokenT::KEYWORD)
			continue;
		spelling = line[j].GetValue();
		for (ehs::UInt_64 s = 0; s < stars; ++s)
			spelling += "*";
		return true;
	}
	return false;
}

static bool LookupDeclaredType(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 upTo,
	const ehs::Str_8 &name, ehs::Str_8 &spelling)
{
	bool found = false;
	ehs::UInt_64 last = upTo < lines.Size() ? upTo : (lines.Size() ? lines.Size() - 1 : 0);
	for (ehs::UInt_64 i = 0; i <= last && i < lines.Size(); ++i)
	{
		ehs::Str_8 got;
		if (DeclaredTypeOnLine(lines[i], name, got))
		{
			spelling = got;
			found = true;
		}
	}
	return found;
}

static bool OperandTypeSpelling(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 lineIndex,
	const ehs::Array<Token> &opnd, ehs::Str_8 &spelling)
{
	if (opnd.Size() >= 2 && opnd[0].GetValue() == "(" && opnd[opnd.Size() - 1].GetValue() == ")")
	{
		ehs::Array<Token> inner(&opnd[1], opnd.Size() - 2);
		return OperandTypeSpelling(lines, lineIndex, inner, spelling);
	}
	if (opnd.Size() != 1)
	{
		/* (a + "b"): assume the operator returns the class it was given. Codegen checks the real type. */
		for (ehs::UInt_64 i = 0; i < opnd.Size(); ++i)
		{
			if (opnd[i].GetType() != TokenT::IDENTIFIER)
				continue;
			ehs::Array<Token> one(&opnd[i], 1);
			if (OperandTypeSpelling(lines, lineIndex, one, spelling) && spelling.Size() &&
				spelling[spelling.Size() - 1] != '*')
				return true;
		}
		return false;
	}
	if (opnd[0].GetType() == TokenT::STRING)
	{
		spelling = ehs::Str_8("Char_8*");
		return true;
	}
	if (opnd[0].GetType() == TokenT::NUMBER)
	{
		spelling = ehs::Str_8("UInt_64");
		return true;
	}
	if (opnd[0].GetType() != TokenT::IDENTIFIER)
		return false;
	return LookupDeclaredType(lines, lineIndex, opnd[0].GetValue(), spelling);
}

static ehs::Str_8 TypeBaseName(const ehs::Str_8 &spelling)
{
	ehs::Str_8 base;
	ehs::UInt_64 stars = 0;
	SplitTypeStars(spelling, base, stars);
	return base;
}

static bool NameIsDeclaredType(const ehs::Vector<ehs::Array<Token>> *lines, ehs::Vector<TemplateDef> &defs,
	const ehs::Str_8 &name)
{
	if (lines)
	{
		for (ehs::UInt_64 i = 0; i < lines->Size(); ++i)
			if (LineDeclaresType((*lines)[i], name))
				return true;
	}
	for (ehs::UInt_64 i = 0; i < defs.Size(); ++i)
		if (defs[i].isMethod && defs[i].owner == name)
			return true;
	return false;
}

static bool TypeIsOrDerives(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> *lines,
	const ehs::Str_8 &typeName, const ehs::Str_8 &owner)
{
	if (!typeName.Size() || !owner.Size())
		return false;
	if (typeName == owner)
		return true;

	ehs::Str_8 cur = typeName;
	for (ehs::UInt_64 step = 0; step < 32; ++step)
	{
		ehs::Str_8 parent;
		if (compiler)
		{
			Symbol *cls = FindClassByName(compiler, cur);
			if (cls && cls->GetParentName().Size())
				parent = cls->GetParentName();
		}
		if (!parent.Size() && lines)
		{
			for (ehs::UInt_64 i = 0; i < lines->Size(); ++i)
			{
				const ehs::Array<Token> &decl = (*lines)[i];
				if (decl.Size() < 4 || !DeclaresTypeName(decl[0]) || decl[1].GetValue() != cur ||
					decl[2].GetValue() != ":")
					continue;
				if (IsNameToken(decl[3]))
					parent = decl[3].GetValue();
				break;
			}
		}
		if (!parent.Size())
			return false;
		if (parent == owner)
			return true;
		cur = parent;
	}
	return false;
}

static ehs::Str_8 EnclosingTypeName(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 lineIndex)
{
	ehs::Str_8 pending;
	ehs::Vector<ehs::Str_8> owners;
	ehs::Vector<ehs::UInt_64> depths;
	ehs::UInt_64 depth = 0;
	const ehs::UInt_64 last = lineIndex < lines.Size() ? lineIndex : (lines.Size() ? lines.Size() - 1 : 0);
	for (ehs::UInt_64 i = 0; i <= last && i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		if (line.Size() >= 2 && DeclaresTypeName(line[0]) && IsNameToken(line[1]))
			pending = line[1].GetValue();
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (line[t].GetValue() == "{")
			{
				++depth;
				if (pending.Size())
				{
					owners.Push(pending);
					depths.Push(depth);
					pending = ehs::Str_8();
				}
			}
			else if (line[t].GetValue() == "}" && depth)
			{
				if (owners.Size() && depth == depths[depths.Size() - 1])
				{
					owners.Pop();
					depths.Pop();
				}
				--depth;
			}
		}
	}
	return owners.Size() ? owners[owners.Size() - 1] : ehs::Str_8();
}

static ehs::Str_8 ResolveMethodOwner(Compiler *compiler, ehs::Vector<TemplateDef> &defs,
	const ehs::Vector<ehs::Array<Token>> *lines, ehs::UInt_64 lineIndex, const ehs::Array<Token> &line,
	ehs::UInt_64 methodAt, const ehs::Str_8 *thisClass)
{
	if (methodAt < 2)
		return {};
	const ehs::Str_8 sep = line[methodAt - 1].GetValue();
	if (sep == "::" && IsNameToken(line[methodAt - 2]))
		return line[methodAt - 2].GetValue();
	if (sep != "." && sep != "->")
		return {};

	ehs::Str_8 recv;
	if (IsNameToken(line[methodAt - 2]))
		recv = line[methodAt - 2].GetValue();
	if (recv == "this")
	{
		if (thisClass && thisClass->Size())
			return *thisClass;
		if (lines)
			return EnclosingTypeName(*lines, lineIndex);
		return {};
	}
	if (recv.Size() && lines)
	{
		ehs::Str_8 spelling;
		if (LookupDeclaredType(*lines, lineIndex, recv, spelling))
			return TypeBaseName(spelling);
	}
	if (recv.Size() && NameIsDeclaredType(lines, defs, recv))
		return recv;
	if (compiler && recv.Size() && FindClassByName(compiler, recv))
		return recv;
	return {};
}

static bool ParseTplParamType(const ehs::Array<Token> &line, ehs::UInt_64 &at, ehs::UInt_64 close,
	ehs::Str_8 &name, ehs::Vector<ehs::Str_8> &args, ehs::UInt_64 &stars)
{
	name = {};
	args.Clear();
	stars = 0;
	while (at < close && IsTplModifier(line[at]))
		++at;
	if (at >= close || !IsNameToken(line[at]))
		return false;
	name = line[at].GetValue();
	++at;
	if (at < close && IsOpenAngle(line[at]))
	{
		++at;
		while (at < close && !CloseAngleCount(line[at]))
		{
			if (!IsNameToken(line[at]))
				return false;
			ehs::Str_8 arg = line[at].GetValue();
			++at;
			while (at < close && line[at].GetValue() == "*")
			{
				arg += "*";
				++at;
			}
			args.Push((ehs::Str_8 &&)arg);
			if (at < close && line[at].GetValue() == ",")
				++at;
		}
		if (at >= close || !CloseAngleCount(line[at]))
			return false;
		++at;
	}
	while (at < close && line[at].GetValue() == "*")
	{
		++stars;
		++at;
	}
	return name.Size() != 0;
}

static bool DeduceTplArg(ehs::Vector<ehs::Str_8> &deduced, const ehs::Vector<ehs::Str_8> &params,
	const ehs::Str_8 &paramName, const ehs::Str_8 &value)
{
	for (ehs::UInt_64 i = 0; i < params.Size(); ++i)
	{
		if (params[i] != paramName)
			continue;
		if (!deduced[i].Size())
		{
			deduced[i] = value;
			return true;
		}
		return deduced[i] == value;
	}
	return paramName == value;
}

static bool UnifyParamType(const ehs::Str_8 &paramName, const ehs::Vector<ehs::Str_8> &paramArgs,
	ehs::UInt_64 paramStars, const ehs::Str_8 &argSpelling, const ehs::Vector<ehs::Str_8> &tplParams,
	ehs::Vector<ehs::Str_8> &deduced)
{
	ehs::Str_8 argBase;
	ehs::UInt_64 argStars = 0;
	SplitTypeStars(argSpelling, argBase, argStars);
	if (paramStars != argStars)
		return false;

	if (IsTplParamName(tplParams, paramName) && !paramArgs.Size())
		return DeduceTplArg(deduced, tplParams, paramName, argBase);

	if (!paramArgs.Size())
		return paramName == argBase;

	ehs::Str_8 prefix = paramName;
	prefix += "$";
	if (argBase.Size() <= prefix.Size())
		return false;
	for (ehs::UInt_64 i = 0; i < prefix.Size(); ++i)
		if (argBase[i] != prefix[i])
			return false;
	ehs::Str_8 rest(&argBase[prefix.Size()], argBase.Size() - prefix.Size());
	if (paramArgs.Size() != 1)
		return false;
	if (IsTplParamName(tplParams, paramArgs[0]))
		return DeduceTplArg(deduced, tplParams, paramArgs[0], rest);
	return paramArgs[0] == rest;
}

static bool DeduceOperatorTemplate(const TemplateDef &def, const ehs::Str_8 &lhsTy, const ehs::Str_8 &rhsTy,
	ehs::Vector<ehs::Str_8> &argsOut)
{
	argsOut.Clear();
	if (!def.isFunction || !def.body.Size() || def.params.Size() == 0)
		return false;

	const ehs::Array<Token> &sig = def.body[0];
	ehs::UInt_64 open = 0;
	ehs::UInt_64 close = 0;
	for (ehs::UInt_64 i = 0; i < sig.Size(); ++i)
	{
		if (sig[i].GetValue() == "(")
			open = i;
		if (sig[i].GetValue() == ")")
			close = i;
	}
	if (!open || close <= open + 1)
		return false;

	ehs::Vector<ehs::Str_8> deduced;
	for (ehs::UInt_64 i = 0; i < def.params.Size(); ++i)
		deduced.Push(ehs::Str_8());

	ehs::UInt_64 at = open + 1;
	ehs::Str_8 lhsName;
	ehs::Vector<ehs::Str_8> lhsArgs;
	ehs::UInt_64 lhsStars = 0;
	if (!ParseTplParamType(sig, at, close, lhsName, lhsArgs, lhsStars))
		return false;
	if (at < close && sig[at].GetType() == TokenT::IDENTIFIER)
		++at;
	if (at < close && sig[at].GetValue() == ",")
		++at;
	ehs::Str_8 rhsName;
	ehs::Vector<ehs::Str_8> rhsArgs;
	ehs::UInt_64 rhsStars = 0;
	if (!ParseTplParamType(sig, at, close, rhsName, rhsArgs, rhsStars))
		return false;

	if (!UnifyParamType(lhsName, lhsArgs, lhsStars, lhsTy, def.params, deduced))
		return false;
	if (!UnifyParamType(rhsName, rhsArgs, rhsStars, rhsTy, def.params, deduced))
		return false;
	for (ehs::UInt_64 i = 0; i < deduced.Size(); ++i)
		if (!deduced[i].Size())
			return false;
	argsOut = deduced;
	return true;
}

static bool SimpleOperandBounds(const ehs::Array<Token> &line, ehs::UInt_64 opAt, bool left,
	ehs::UInt_64 &begin, ehs::UInt_64 &end)
{
	if (left)
	{
		if (!opAt)
			return false;
		end = opAt - 1;
		if (line[end].GetValue() == ")")
		{
			ehs::SInt_64 depth = 0;
			ehs::UInt_64 i = end + 1;
			while (i)
			{
				--i;
				if (line[i].GetValue() == ")")
					++depth;
				else if (line[i].GetValue() == "(")
				{
					--depth;
					if (depth == 0)
					{
						begin = i;
						return true;
					}
				}
			}
			return false;
		}
		begin = end;
		return line[begin].GetType() == TokenT::STRING || line[begin].GetType() == TokenT::IDENTIFIER ||
			line[begin].GetType() == TokenT::NUMBER;
	}

	if (opAt + 1 >= line.Size())
		return false;
	begin = opAt + 1;
	if (line[begin].GetValue() == "(")
	{
		ehs::SInt_64 depth = 0;
		for (ehs::UInt_64 i = begin; i < line.Size(); ++i)
		{
			if (line[i].GetValue() == "(")
				++depth;
			else if (line[i].GetValue() == ")")
			{
				--depth;
				if (depth == 0)
				{
					end = i;
					return true;
				}
			}
		}
		return false;
	}
	end = begin;
	return line[begin].GetType() == TokenT::STRING || line[begin].GetType() == TokenT::IDENTIFIER ||
		line[begin].GetType() == TokenT::NUMBER;
}

static bool CollectImplicitOperatorUses(ehs::Vector<TemplateDef> &defs, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<TemplateUse> &pending)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		SetErrorLine(i);
		const ehs::Array<Token> &line = lines[i];
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (line[t].GetType() != TokenT::UNARY_OPERATOR && line[t].GetType() != TokenT::COMPOUND_OPERATOR)
				continue;
			if (!IsOverloadOperatorName(line[t].GetValue()))
				continue;
			if (!FindTemplate(defs, line[t].GetValue()))
				continue;

			ehs::UInt_64 lb = 0, le = 0, rb = 0, re = 0;
			if (!SimpleOperandBounds(line, t, true, lb, le) || !SimpleOperandBounds(line, t, false, rb, re))
				continue;
			ehs::Array<Token> lhs(&line[lb], le - lb + 1);
			ehs::Array<Token> rhs(&line[rb], re - rb + 1);
			ehs::Str_8 lhsTy;
			ehs::Str_8 rhsTy;
			if (!OperandTypeSpelling(lines, i, lhs, lhsTy) || !OperandTypeSpelling(lines, i, rhs, rhsTy))
				continue;

			for (ehs::UInt_64 d = 0; d < defs.Size(); ++d)
			{
				if (!defs[d].isFunction || defs[d].isMethod || defs[d].name != line[t].GetValue())
					continue;
				ehs::Vector<ehs::Str_8> args;
				if (!DeduceOperatorTemplate(defs[d], lhsTy, rhsTy, args))
					continue;

				TemplateUse use;
				use.name = defs[d].name;
				use.args = args;
				use.defIndex = d;
				use.mangled = MangleFunctionInstance(defs[d], args);
				pending.Push((TemplateUse &&)use);
			}
		}
	}
	return true;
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
		SetErrorLine(i);
		if (blank[i])
		{
			out.Push(ehs::Array<Token>());
			continue;
		}
		ehs::Array<Token> aliased;
		ehs::Array<Token> rewritten;
		if (!RewriteAliasUses(aliases, work[i], aliased))
			return false;
		if (!RewriteTemplateUses(compiler, defs, aliased, rewritten, pending, &work, i, nullptr))
			return false;
		out.Push((ehs::Array<Token> &&)rewritten);
	}

	if (!CollectImplicitOperatorUses(defs, out, pending))
		return false;

	ehs::Vector<ehs::Str_8> done;
	for (ehs::UInt_64 round = 0; round < 64; ++round)
	{
		bool progressed = false;
		for (ehs::UInt_64 p = 0; p < pending.Size(); ++p)
		{
			TemplateDef *def = nullptr;
			if (pending[p].defIndex < defs.Size() && defs[pending[p].defIndex].name == pending[p].name)
				def = &defs[pending[p].defIndex];
			else
				def = FindTemplate(defs, pending[p].name);
			if (!def || pending[p].args.Size() != def->params.Size())
			{
				LangErr("Template argument count does not match " + pending[p].name + ".");
				return false;
			}

			const ehs::Str_8 key = TemplateUseKey(*def, pending[p].mangled);
			if (AlreadyUsed(done, key))
				continue;

			ehs::UInt_64 insertAt = out.Size();
			if (def->isMethod && !EnsureOwnerClass(compiler, out, *def, insertAt))
			{
				LangErr("Method template " + def->name + " needs class " + def->owner + " in this program.");
				return false;
			}

			done.Push(key);
			progressed = true;
			for (ehs::UInt_64 b = 0; b < def->body.Size(); ++b)
			{
				ehs::Array<Token> line = def->body[b];
				SubstituteParams(*def, pending[p].args, line);
				StripOwnTemplateArgs(*def, line);
				ehs::Array<Token> aliased;
				ehs::Array<Token> rewritten;
				if (!RewriteAliasUses(aliases, line, aliased))
					return false;
				const ehs::Str_8 *thisClass = def->isMethod ? &def->owner : nullptr;
				if (!RewriteTemplateUses(compiler, defs, aliased, rewritten, pending, &out, out.Size(), thisClass))
					return false;
				RenameTemplateSelf(*def, pending[p].mangled, rewritten);
				if (def->isMethod)
				{
					InsertExpandedLine(out, insertAt, rewritten);
					if (compiler)
					{
						ehs::UInt_32 fileIndex = 1;
						ehs::UInt_32 origLine = 1;
						BodyDebugLine(*def, b, fileIndex, origLine);
						compiler->GetDebugInfo().InsertConcatLine((ehs::UInt_32)insertAt, fileIndex, origLine);
					}
					++insertAt;
				}
				else
				{
					out.Push((ehs::Array<Token> &&)rewritten);
					MapAppendedLine(compiler, *def, b);
				}
			}
		}

		const ehs::UInt_64 before = defs.Size();
		if (!CollectTemplatesFromExpanded(compiler, out, defs))
			return false;
		if (defs.Size() != before)
			progressed = true;
		if (!RewriteExpandedLines(compiler, defs, aliases, out, pending))
			return false;
		if (!CollectImplicitOperatorUses(defs, out, pending))
			return false;

		bool waiting = false;
		for (ehs::UInt_64 p = 0; p < pending.Size(); ++p)
		{
			TemplateDef *def = nullptr;
			if (pending[p].defIndex < defs.Size() && defs[pending[p].defIndex].name == pending[p].name)
				def = &defs[pending[p].defIndex];
			else
				def = FindTemplate(defs, pending[p].name);
			if (!def)
				continue;
			if (!AlreadyUsed(done, TemplateUseKey(*def, pending[p].mangled)))
				waiting = true;
		}
		if (!progressed && !waiting)
			return true;
		if (!waiting && defs.Size() == before)
			return true;
	}

	LangErr("Template instantiation did not finish.");
	return false;
}