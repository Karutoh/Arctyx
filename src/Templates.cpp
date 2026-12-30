#include "arctyxLang/ArctyxCompiler.h"

#include "arctyx/compiler/DebugInfo.h"
#include "arctyx/compiler/Language.h"
#include "arctyx/compiler/Primitive.h"
#include "arctyx/linker/ArctyxLib.h"

#include <ehs/io/Console.h>
#include <ehs/Str.h>
#include <ehs/Vector.h>

#include <filesystem>
#include <string>
#include <system_error>
#include <unordered_map>
#include <unordered_set>
#include <vector>

struct TemplateDef
{
	/* The full name, as in asl::Vector. Methods and operators are known by their short name. */
	ehs::Str_8 name;
	ehs::Str_8 shortName;
	ehs::Str_8 ns;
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
	/* What follows the name of the class in the path of an enum, as Mode in Box::Mode::FULL. */
	ehs::Vector<ehs::Str_8> enumPaths;
};

/* Origin of one tokenized line of stored template source. */
struct TemplateLine
{
	ehs::UInt_32 file = 0;
	ehs::UInt_32 line = 0;
};

bool LineEmitsTokens(const ehs::Str_8 &line, bool &inBlockComment);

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

static bool IsTplModifier(const Token &tok);

static ehs::Str_8 JoinScope(const ehs::Str_8 &ns, const ehs::Str_8 &name)
{
	return ns.Size() ? ns + "::" + name : name;
}

/* Splits A::B::Name into A::B and Name. */
static void SplitScope(const ehs::Str_8 &full, ehs::Str_8 &ns, ehs::Str_8 &name)
{
	ehs::UInt_64 cut = full.Size();
	for (ehs::UInt_64 i = 0; i + 1 < full.Size(); ++i)
		if (full[i] == ':' && full[i + 1] == ':')
			cut = i;
	if (cut == full.Size())
	{
		ns = ehs::Str_8();
		name = full;
		return;
	}
	ns = cut ? ehs::Str_8(&full[0], cut) : ehs::Str_8();
	name = ehs::Str_8(&full[cut + 2], full.Size() - cut - 2);
}

static ehs::Vector<ehs::Str_8> ScopeParts(const ehs::Str_8 &ns)
{
	ehs::Vector<ehs::Str_8> parts;
	ehs::UInt_64 start = 0;
	for (ehs::UInt_64 i = 0; i <= ns.Size(); ++i)
	{
		if (i < ns.Size() && ns[i] != ':')
			continue;
		if (i > start)
			parts.Push(ehs::Str_8(&ns[start], i - start));
		start = i + 1;
	}
	return parts;
}

/* Tracks the namespaces and types that enclose a token. */
enum class NameScopeKind : ehs::UInt_8
{
	BLOCK,
	NAMESPACE,
	TYPE,
	ENUM
};

class NameScopes
{
private:
	struct Frame
	{
		NameScopeKind kind;
		ehs::Str_8 name;
	};

	std::vector<Frame> frames;
	bool pending = false;
	Frame next;

public:
	/* Call at the start of each line. */
	void Line(const ehs::Array<Token> &line)
	{
		ehs::UInt_64 at = 0;
		while (at < line.Size() && IsTplModifier(line[at]))
			++at;
		if (at + 1 >= line.Size() || line[at].GetType() != TokenT::KEYWORD || !IsNameToken(line[at + 1]))
			return;
		const ehs::Str_8 &kw = line[at].GetValue();
		if (kw == "Namespace")
			next.kind = NameScopeKind::NAMESPACE;
		else if (kw == "Class" || kw == "Struct" || kw == "Interface")
			next.kind = NameScopeKind::TYPE;
		else if (kw == "Enum")
			next.kind = NameScopeKind::ENUM;
		else
			return;
		next.name = line[at + 1].GetValue();
		pending = true;
	}

	void Note(const Token &tok)
	{
		if (tok.GetType() != TokenT::ENCAPSULATOR)
			return;
		if (tok.GetValue() == "{")
		{
			if (!pending)
				next = {NameScopeKind::BLOCK, ehs::Str_8()};
			frames.push_back(next);
			pending = false;
		}
		else if (tok.GetValue() == "}" && !frames.empty())
			frames.pop_back();
	}

	void Line(const ehs::Array<Token> &line, bool whole)
	{
		Line(line);
		for (ehs::UInt_64 t = 0; whole && t < line.Size(); ++t)
			Note(line[t]);
	}

	ehs::Str_8 Namespace() const
	{
		ehs::Str_8 ns;
		for (const Frame &frame : frames)
			if (frame.kind == NameScopeKind::NAMESPACE)
				ns = JoinScope(ns, frame.name);
		return ns;
	}

	/* The namespaces and types around the token, as in asl::Door. */
	ehs::Str_8 Scope() const
	{
		ehs::Str_8 scope;
		for (const Frame &frame : frames)
			if (frame.kind == NameScopeKind::NAMESPACE || frame.kind == NameScopeKind::TYPE)
				scope = JoinScope(scope, frame.name);
		return scope;
	}

	NameScopeKind Kind() const
	{
		return frames.empty() ? NameScopeKind::NAMESPACE : frames.back().kind;
	}

	/* The type whose body directly holds the token. */
	ehs::Str_8 BodyType() const
	{
		return Kind() == NameScopeKind::TYPE ? frames.back().name : ehs::Str_8();
	}
};

static ehs::Vector<ehs::Str_8> LineNamespaces(const ehs::Vector<ehs::Array<Token>> &lines)
{
	ehs::Vector<ehs::Str_8> out;
	NameScopes scopes;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		out.Push(scopes.Namespace());
		scopes.Line(lines[i], true);
	}
	return out;
}

static ehs::Str_8 NamespaceOfLine(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 at)
{
	NameScopes scopes;
	for (ehs::UInt_64 i = 0; i < at && i < lines.Size(); ++i)
		scopes.Line(lines[i], true);
	return scopes.Namespace();
}

enum class ScopedNameKind : ehs::UInt_8
{
	TYPE,
	TYPE_TEMPLATE,
	FUNCTION_TEMPLATE,
	ENUM
};

enum class EnumAccess : ehs::UInt_8
{
	PUBLIC,
	PRIVATE,
	PROTECTED
};

/* A parent as a class spells it, and the scope that the spelling belongs to. */
struct ScopedParent
{
	ehs::Str_8 scope;
	ehs::Str_8 path;
};

static std::string StdStr(const ehs::Str_8 &str)
{
	return str.Size() ? std::string(&str[0], str.Size()) : std::string();
}

/* Every type and template of the program and its libraries, by full name. */
struct ScopedNames
{
	std::unordered_map<std::string, ScopedNameKind> names;
	std::unordered_map<std::string, std::string> byShort;
	std::unordered_set<std::string> namespaces;
	/* Enums inside a class, by full name. */
	std::unordered_map<std::string, EnumAccess> typeEnums;
	/* The integer type of every enum, by full name. */
	std::unordered_map<std::string, ehs::Str_8> enumBases;
	std::unordered_map<std::string, std::vector<ScopedParent>> parents;
	/* Names of variables, parameters, fields and functions. */
	std::unordered_set<std::string> values;

	void Add(const ehs::Str_8 &ns, const ehs::Str_8 &name, ScopedNameKind kind)
	{
		names.emplace(StdStr(JoinScope(ns, name)), kind);
		std::string &example = byShort[StdStr(name)];
		if (example.empty())
			example = StdStr(JoinScope(ns, name));
		for (ehs::Str_8 at = ns; at.Size();)
		{
			namespaces.insert(StdStr(at));
			ehs::Str_8 parent, last;
			SplitScope(at, parent, last);
			at = parent;
		}
	}

	void AddTypeEnum(const ehs::Str_8 &owner, const ehs::Str_8 &name, EnumAccess access)
	{
		const std::string full = StdStr(JoinScope(owner, name));
		names.emplace(full, ScopedNameKind::ENUM);
		typeEnums.emplace(full, access);
		std::string &example = byShort[StdStr(name)];
		if (example.empty())
			example = full;
	}

	/* The parents of a class by full name. */
	std::vector<ehs::Str_8> ParentsOf(const ehs::Str_8 &type) const
	{
		std::vector<ehs::Str_8> out;
		const auto found = parents.find(StdStr(type));
		if (found == parents.end())
			return out;
		for (const ScopedParent &parent : found->second)
		{
			ehs::Str_8 at = parent.scope;
			for (;;)
			{
				const ehs::Str_8 full = JoinScope(at, parent.path);
				if (full != type && (names.count(StdStr(full)) || parents.count(StdStr(full))))
				{
					out.push_back(full);
					break;
				}
				if (!at.Size())
					break;
				ehs::Str_8 outer, last;
				SplitScope(at, outer, last);
				at = outer;
			}
		}
		return out;
	}

	/* type and everything it extends, the nearest first. */
	std::vector<ehs::Str_8> Family(const ehs::Str_8 &type) const
	{
		std::vector<ehs::Str_8> out(1, type);
		for (std::size_t i = 0; i < out.size(); ++i)
		{
			for (const ehs::Str_8 &parent : ParentsOf(out[i]))
			{
				bool seen = false;
				for (const ehs::Str_8 &known : out)
					if (known == parent)
						seen = true;
				if (!seen)
					out.push_back(parent);
			}
		}
		return out;
	}

	/* An enum that a parent of the class in full declares, as in Gate::State. */
	const ScopedNameKind *FindInherited(ehs::Str_8 &full) const
	{
		ehs::Str_8 type, name;
		SplitScope(full, type, name);
		if (!parents.count(StdStr(type)))
			return nullptr;
		const std::vector<ehs::Str_8> family = Family(type);
		for (std::size_t i = 1; i < family.size(); ++i)
		{
			const std::string candidate = StdStr(JoinScope(family[i], name));
			if (!typeEnums.count(candidate))
				continue;
			full = JoinScope(family[i], name);
			return &names.find(candidate)->second;
		}
		return nullptr;
	}

	/* Whether code in scope may name an enum of a class. */
	bool MayUse(const ehs::Str_8 &scope, const ehs::Str_8 &full) const
	{
		const auto found = typeEnums.find(StdStr(full));
		if (found == typeEnums.end() || found->second == EnumAccess::PUBLIC)
			return true;
		ehs::Str_8 owner, name;
		SplitScope(full, owner, name);
		for (ehs::Str_8 at = scope; at.Size();)
		{
			if (at == owner)
				return true;
			if (found->second == EnumAccess::PROTECTED)
				for (const ehs::Str_8 &type : Family(at))
					if (type == owner)
						return true;
			ehs::Str_8 outer, last;
			SplitScope(at, outer, last);
			at = outer;
		}
		return false;
	}

	/* Looks for name in ns and then in each namespace and class around it. */
	const ScopedNameKind *Find(const ehs::Str_8 &ns, const ehs::Str_8 &name, ehs::Str_8 &full) const
	{
		ehs::Str_8 at = ns;
		for (;;)
		{
			full = JoinScope(at, name);
			const auto found = names.find(StdStr(full));
			if (found != names.end())
				return &found->second;
			if (const ScopedNameKind *inherited = FindInherited(full))
				return inherited;
			if (!at.Size())
				return nullptr;
			ehs::Str_8 parent, last;
			SplitScope(at, parent, last);
			at = parent;
		}
	}

	bool IsNamespace(const ehs::Str_8 &ns, const ehs::Str_8 &name) const
	{
		ehs::Str_8 at = ns;
		for (;;)
		{
			if (namespaces.count(StdStr(JoinScope(at, name))))
				return true;
			if (!at.Size())
				return false;
			ehs::Str_8 parent, last;
			SplitScope(at, parent, last);
			at = parent;
		}
	}
};

static bool SkipTemplateReturnType(const ehs::Array<Token> &line, ehs::UInt_64 &at);

/* The name of a function template that line declares, as in T Twice<T>(T a). */
static bool FunctionTemplateHead(const ehs::Array<Token> &line, ehs::UInt_64 &nameAt)
{
	ehs::UInt_64 at = 0;
	while (at < line.Size() && IsTplModifier(line[at]))
		++at;
	if (!SkipTemplateReturnType(line, at) || at + 1 >= line.Size() || !IsTemplateHead(line[at]) ||
		!IsOpenAngle(line[at + 1]))
		return false;
	nameAt = at;
	return true;
}

static ehs::UInt_64 ScopeSepAt(const ehs::Array<Token> &toks, ehs::UInt_64 at);

/* The '>' that closes the '<' at open, or the size of the line. */
static ehs::UInt_64 MatchAngle(const ehs::Array<Token> &line, ehs::UInt_64 open)
{
	ehs::UInt_64 depth = 0;
	for (ehs::UInt_64 at = open; at < line.Size(); ++at)
	{
		if (IsOpenAngle(line[at]))
			++depth;
		else if (const ehs::UInt_64 closes = CloseAngleCount(line[at]))
		{
			if (closes > depth)
				return line.Size();
			depth -= closes;
			if (!depth)
				return at;
		}
	}
	return line.Size();
}

/* The parents in Class Name<T> : A::Base, Other<T>. nameAt is the name of the class. */
static void CollectParents(const ehs::Array<Token> &line, ehs::UInt_64 nameAt, const ehs::Str_8 &scope,
	std::vector<ScopedParent> &out)
{
	ehs::UInt_64 at = nameAt + 1;
	if (at < line.Size() && IsOpenAngle(line[at]))
		at = MatchAngle(line, at) + 1;
	if (at >= line.Size() || line[at].GetValue() != ":")
		return;
	++at;
	while (at < line.Size() && IsNameToken(line[at]))
	{
		ScopedParent parent;
		parent.scope = scope;
		parent.path = line[at++].GetValue();
		while (const ehs::UInt_64 sep = ScopeSepAt(line, at))
		{
			if (at + sep >= line.Size() || !IsNameToken(line[at + sep]))
				break;
			parent.path = parent.path + "::" + line[at + sep].GetValue();
			at += sep + 1;
		}
		out.push_back(parent);
		if (at < line.Size() && IsOpenAngle(line[at]))
			at = MatchAngle(line, at) + 1;
		if (at >= line.Size() || line[at].GetValue() != ",")
			return;
		++at;
	}
}

static void CollectScopedNames(const ehs::Vector<ehs::Array<Token>> &lines, ScopedNames &out)
{
	NameScopes scopes;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		const NameScopeKind where = scopes.Kind();
		const ehs::Str_8 ns = scopes.Namespace();
		ehs::UInt_64 at = 0;
		while (at < line.Size() && IsTplModifier(line[at]))
			++at;
		if (at + 1 < line.Size() && line[at].GetType() == TokenT::KEYWORD && IsNameToken(line[at + 1]))
		{
			const ehs::Str_8 &kw = line[at].GetValue();
			const ehs::Str_8 &name = line[at + 1].GetValue();
			const bool type = kw == "Class" || kw == "Struct" || kw == "Interface";
			if (type)
				CollectParents(line, at + 1, scopes.Scope(), out.parents[StdStr(JoinScope(scopes.Scope(), name))]);
			if (kw == "Enum")
				out.enumBases.emplace(StdStr(JoinScope(scopes.Scope(), name)),
					at + 3 < line.Size() && line[at + 2].GetValue() == ":" ? line[at + 3].GetValue() : ehs::Str_8("UInt_64"));
			if (kw == "Namespace")
				out.namespaces.insert(StdStr(JoinScope(ns, name)));
			else if (kw == "Enum" && where == NameScopeKind::TYPE)
			{
				EnumAccess access = EnumAccess::PUBLIC;
				for (ehs::UInt_64 m = 0; m < at; ++m)
				{
					if (TplTokEq(line[m], "Priv"))
						access = EnumAccess::PRIVATE;
					else if (TplTokEq(line[m], "Prot"))
						access = EnumAccess::PROTECTED;
				}
				out.AddTypeEnum(scopes.Scope(), name, access);
			}
			else if (type && where == NameScopeKind::NAMESPACE)
				out.Add(ns, name, at + 2 < line.Size() && IsOpenAngle(line[at + 2]) ?
					ScopedNameKind::TYPE_TEMPLATE : ScopedNameKind::TYPE);
			else if (kw == "Enum" && where == NameScopeKind::NAMESPACE)
				out.Add(ns, name, ScopedNameKind::ENUM);
			else if (kw == "Alias")
				out.Add(ns, name, ScopedNameKind::TYPE);
		}
		else if (where == NameScopeKind::NAMESPACE && FunctionTemplateHead(line, at) && IsNameToken(line[at]))
			out.Add(ns, line[at].GetValue(), ScopedNameKind::FUNCTION_TEMPLATE);

		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			if (t && line[t].GetType() == TokenT::IDENTIFIER)
			{
				const Token &prev = line[t - 1];
				const bool sigil = prev.GetValue() == "*" || prev.GetValue() == "&" || CloseAngleCount(prev);
				if (IsNameToken(prev) || (sigil && t > 1 && line[t - 2].GetType() != TokenT::NUMBER))
					out.values.insert(StdStr(line[t].GetValue()));
			}
			if (!t)
				scopes.Line(line);
			scopes.Note(line[t]);
		}
	}
}

/* A namespace groups types. The body of a type holds its members and enums. */
static bool RejectNestedTypes(const ehs::Vector<ehs::Array<Token>> &lines)
{
	bool ok = true;
	NameScopes scopes;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		const ehs::Array<Token> &line = lines[i];
		const ehs::Str_8 owner = scopes.BodyType();
		ehs::UInt_64 at = 0;
		while (at < line.Size() && IsTplModifier(line[at]))
			++at;
		if (owner.Size() && at + 1 < line.Size() && line[at].GetType() == TokenT::KEYWORD)
		{
			if (TplTokEq(line[at], "Class") || TplTokEq(line[at], "Struct") || TplTokEq(line[at], "Interface"))
			{
				SetErrorLine(i);
				LangErr(line[at].GetValue() + " '" + line[at + 1].GetValue() + "' must be declared outside of '" +
					owner + "'.");
				ok = false;
			}
		}
		scopes.Line(line, true);
	}
	return ok;
}

/* Length of the '::' at toks[at], or 0. */
static ehs::UInt_64 ScopeSepAt(const ehs::Array<Token> &toks, ehs::UInt_64 at)
{
	if (at < toks.Size() && toks[at].GetValue() == "::")
		return 1;
	return at + 1 < toks.Size() && toks[at].GetValue() == ":" && toks[at + 1].GetValue() == ":" ? 2 : 0;
}

/* A name that is also a variable or function is a type only where nothing else can stand. */
static bool ReadsAsType(const ehs::Array<Token> &line, ehs::UInt_64 at, ScopedNameKind kind)
{
	if (at + 1 < line.Size())
	{
		const Token &after = line[at + 1];
		if (IsNameToken(after))
			return true;
		if (kind == ScopedNameKind::TYPE_TEMPLATE && IsOpenAngle(after))
			return true;
		const bool opens = !at || line[at - 1].GetType() == TokenT::KEYWORD || line[at - 1].GetValue() == "(" ||
			line[at - 1].GetValue() == ",";
		if (opens && (after.GetValue() == "*" || after.GetValue() == "&") && at + 2 < line.Size() &&
			IsNameToken(line[at + 2]))
			return true;
	}
	return at && line[at - 1].GetType() == TokenT::KEYWORD && line[at - 1].GetValue() == "New";
}

/* Gives every type and template its full name in one token, so that later steps never guess a namespace.
   A name from another namespace has to be qualified. */
static bool QualifyNames(const ScopedNames &names, ehs::Vector<ehs::Array<Token>> &lines, bool report)
{
	bool ok = true;
	NameScopes scopes;
	ehs::Vector<ehs::Str_8> params;
	ehs::UInt_64 paramDepth = 0, depth = 0;
	bool paramBody = false;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		const ehs::Array<Token> line = lines[i];
		if (report)
			SetErrorLine(i);
		scopes.Line(line);

		/* Parameters of a template hide types with the same name until its body ends. */
		ehs::UInt_64 headAt = 0;
		bool head = line.Size() > 2 && line[0].GetType() == TokenT::KEYWORD &&
			(TplTokEq(line[0], "Class") || TplTokEq(line[0], "Struct")) && IsOpenAngle(line[2]);
		if (head)
			headAt = 1;
		else if (scopes.Kind() != NameScopeKind::BLOCK && scopes.Kind() != NameScopeKind::ENUM)
			head = FunctionTemplateHead(line, headAt);
		if (head && !params.Size())
		{
			for (ehs::UInt_64 t = headAt + 2; t < line.Size() && !CloseAngleCount(line[t]); ++t)
				if (line[t].GetType() == TokenT::IDENTIFIER || line[t].GetType() == TokenT::TYPE)
					params.Push(line[t].GetValue());
			paramDepth = depth;
			paramBody = false;
		}

		ehs::Vector<Token> built;
		bool changed = false;
		for (ehs::UInt_64 t = 0; t < line.Size(); ++t)
		{
			const Token &tok = line[t];
			if (tok.GetType() == TokenT::ENCAPSULATOR)
			{
				if (tok.GetValue() == "{")
				{
					++depth;
					paramBody = true;
				}
				else if (tok.GetValue() == "}")
				{
					if (depth)
						--depth;
					if (paramBody && depth <= paramDepth)
						params.Clear();
				}
				scopes.Note(tok);
			}
			/* A name alone in an enum is one of its values. */
			if (!IsNameToken(tok) || (scopes.Kind() == NameScopeKind::ENUM && !ScopeSepAt(line, t + 1)) ||
				(t && (line[t - 1].GetValue() == "." || line[t - 1].GetValue() == "->")))
			{
				built.Push(tok);
				continue;
			}

			/* The whole path A::B::C, and the token after each part. */
			std::vector<ehs::UInt_64> ends;
			std::vector<ehs::Str_8> paths;
			paths.push_back(tok.GetValue());
			ends.push_back(t + 1);
			for (ehs::UInt_64 at = t + 1; ScopeSepAt(line, at);)
			{
				const ehs::UInt_64 part = at + ScopeSepAt(line, at);
				if (part >= line.Size() || !IsNameToken(line[part]))
					break;
				paths.push_back(paths.back() + "::" + line[part].GetValue());
				at = part + 1;
				ends.push_back(at);
			}
			const ehs::UInt_64 last = ends.back() - 1;
			const ehs::Str_8 ns = scopes.Scope();
			ehs::Str_8 full;
			auto mayUse = [&](const ehs::Str_8 &name)
			{
				if (!report || names.MayUse(ns, name))
					return;
				LangErr("'" + name + "' is " + (names.typeEnums.at(StdStr(name)) == EnumAccess::PRIVATE ?
					"Priv." : "Prot."));
				ok = false;
			};
			/* A value is found by its full path, so Mode::ON inside of Lib becomes Lib::Mode::ON. */
			auto pushPath = [&](const ehs::Str_8 &path, ehs::UInt_64 sep)
			{
				const ehs::Vector<ehs::Str_8> parts = ScopeParts(path);
				for (ehs::UInt_64 p = 0; p < parts.Size(); ++p)
				{
					for (ehs::UInt_64 k = 0; p && k < ScopeSepAt(line, sep); ++k)
						built.Push(line[sep + k]);
					built.Push(Token(TokenT::IDENTIFIER, parts[p]));
				}
			};
			auto keep = [&]()
			{
				for (ehs::UInt_64 k = t; k <= last; ++k)
					built.Push(line[k]);
				t = last;
			};

			/* Box<UInt_64>::Mode is Box::Mode. The enum of a class template does not depend on its arguments. */
			if (last + 1 < line.Size() && IsOpenAngle(line[last + 1]) && names.Find(ns, paths.back(), full))
			{
				const ehs::UInt_64 sep = MatchAngle(line, last + 1) + 1;
				const ehs::UInt_64 nameAt = sep + ScopeSepAt(line, sep);
				if (nameAt > sep && nameAt < line.Size() && IsNameToken(line[nameAt]))
				{
					ehs::Str_8 owned;
					const ScopedNameKind *kind = names.Find(ehs::Str_8(), full + "::" + line[nameAt].GetValue(), owned);
					if (kind && *kind == ScopedNameKind::ENUM)
					{
						mayUse(owned);
						if (ScopeSepAt(line, nameAt + 1))
							pushPath(owned, sep);
						else
							built.Push(Token(TokenT::IDENTIFIER, owned));
						changed = true;
						t = nameAt;
						continue;
					}
				}
			}

			if (paths.size() == 1)
			{
				const std::string name = StdStr(tok.GetValue());
				const auto known = names.byShort.find(name);
				bool param = false;
				for (ehs::UInt_64 p = 0; p < params.Size(); ++p)
					if (params[p] == tok.GetValue())
						param = true;
				if (known == names.byShort.end() || param)
				{
					built.Push(tok);
					continue;
				}
				/* The name that a declaration introduces stays short. */
				bool declares = t && (IsNameToken(line[t - 1]) || ScopeSepAt(line, t - 1) ||
					(line[t - 1].GetType() == TokenT::KEYWORD && (TplTokEq(line[t - 1], "Class") ||
						TplTokEq(line[t - 1], "Struct") || TplTokEq(line[t - 1], "Interface") ||
						TplTokEq(line[t - 1], "Enum") || TplTokEq(line[t - 1], "Namespace") ||
						TplTokEq(line[t - 1], "Alias"))));
				if (head && t == headAt)
					declares = true;
				if (scopes.BodyType() == tok.GetValue() && t + 1 < line.Size() && line[t + 1].GetValue() == "(")
				{
					ehs::UInt_64 mods = 0;
					while (mods < t && IsTplModifier(line[mods]))
						++mods;
					if (mods == t || line[t - 1].GetValue() == "~")
						declares = true;
				}
				const ScopedNameKind *kind = names.Find(ns, tok.GetValue(), full);
				const ScopedNameKind shape = kind ? *kind : names.names.at(known->second);
				bool use = !declares;
				if (use && shape == ScopedNameKind::FUNCTION_TEMPLATE)
					use = t + 1 < line.Size() && IsOpenAngle(line[t + 1]);
				else if (use && names.values.count(name))
					use = ReadsAsType(line, t, shape);
				if (!use)
				{
					built.Push(tok);
					continue;
				}
				if (kind)
				{
					mayUse(full);
					built.Push(Token(tok.GetType(), full));
					changed = true;
					continue;
				}
				if (report)
				{
					LangErr((shape == ScopedNameKind::FUNCTION_TEMPLATE ? ehs::Str_8("Function '") :
						ehs::Str_8("Type '")) + tok.GetValue() + (names.typeEnums.count(known->second) ?
						"' belongs to a class, as in " : "' requires a namespace, as in ") +
						known->second.c_str() + ".");
					ok = false;
				}
				built.Push(tok);
				continue;
			}

			const ScopedNameKind *kind = nullptr;
			ehs::UInt_64 used = paths.size();
			while (used && !(kind = names.Find(ns, paths[used - 1], full)))
				--used;
			const bool whole = used == paths.size();
			if (kind && !whole && (*kind == ScopedNameKind::ENUM || *kind == ScopedNameKind::FUNCTION_TEMPLATE ||
				names.IsNamespace(ns, paths[used - 1])))
			{
				if (*kind == ScopedNameKind::ENUM)
					mayUse(full);
				if (*kind == ScopedNameKind::ENUM && full != paths[used - 1])
				{
					pushPath(full, ends[0]);
					for (ehs::UInt_64 k = ends[used - 1]; k <= last; ++k)
						built.Push(line[k]);
					changed = true;
					t = last;
					continue;
				}
				keep();
				continue;
			}
			if (kind && *kind == ScopedNameKind::FUNCTION_TEMPLATE &&
				!(last + 1 < line.Size() && IsOpenAngle(line[last + 1])))
			{
				keep();
				continue;
			}
			if (kind)
			{
				mayUse(full);
				built.Push(Token(TokenT::IDENTIFIER, full));
				changed = true;
				/* What follows the type is a member, as in Str<T>::GetLen. */
				for (ehs::UInt_64 k = ends[used - 1]; k <= last; ++k)
					built.Push(line[k]);
				t = last;
				continue;
			}

			const auto first = names.byShort.find(StdStr(paths[0]));
			const auto end = names.byShort.find(StdStr(line[last].GetValue()));
			const bool asType = last + 1 < line.Size() &&
				(IsNameToken(line[last + 1]) || IsOpenAngle(line[last + 1]));
			if (report && first != names.byShort.end() && !names.IsNamespace(ns, paths[0]))
			{
				LangErr("Type '" + paths[0] + (names.typeEnums.count(first->second) ?
					"' belongs to a class, as in " : "' requires a namespace, as in ") + first->second.c_str() + ".");
				ok = false;
			}
			else if (report && asType && end != names.byShort.end())
			{
				LangErr("Unknown name '" + paths.back() + "'. There is " + end->second.c_str() + ".");
				ok = false;
			}
			keep();
		}
		if (changed)
			lines[i] = ehs::Array<Token>(&built[0], built.Size());
	}
	if (report)
		ClearErrorLine();
	return ok;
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

ehs::Str_8 MangleScope(const ehs::Str_8 &name)
{
	ehs::Str_8 out;
	for (ehs::UInt_64 i = 0; i < name.Size(); ++i)
	{
		if (name[i] == ':' && i + 1 < name.Size() && name[i + 1] == ':')
		{
			out += "$$";
			++i;
		}
		else
			out.Push(name[i]);
	}
	return out;
}

static ehs::Str_8 MangleArg(const ehs::Str_8 &arg)
{
	ehs::Str_8 out;
	ehs::UInt_64 n = arg.Size();
	while (n && arg[n - 1] == '*')
		--n;
	/* '::' separates the namespace of the whole name, so an argument spells it "$$". */
	if (n)
		out = MangleScope(ehs::Str_8(&arg[0], n));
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
	return MangleName(def.name, args) + "#" + MangleScope(FunctionTemplateSig(def, &args));
}

static bool SameFunctionTemplateSig(const TemplateDef &a, const TemplateDef &b)
{
	return a.isFunction && b.isFunction && a.name == b.name && a.ns == b.ns && a.owner == b.owner &&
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

/* Stored template source keeps its origin in comments: "//@line N PATH", or "//@line N" while the
   file stays the same. Lines after a marker count up from N. Older compilers skip them as comments. */
static const char *const TEMPLATE_LINE_MARK = "//@line ";

static ehs::Str_8 AbsoluteSourcePath(const ehs::Str_8 &path)
{
	std::error_code err;
	const std::filesystem::path full = std::filesystem::absolute((const char *)path, err);
	if (err)
		return path;
	return ehs::Str_8(full.lexically_normal().string().c_str());
}

static void AppendLineMark(Compiler *compiler, ehs::Str_8 &out, const TemplateLine &at, const TemplateLine &prev)
{
	if (!at.file || !at.line || (at.file == prev.file && at.line == prev.line + 1))
		return;
	out += TEMPLATE_LINE_MARK;
	out += ehs::Str_8::FromNum(at.line);
	if (at.file != prev.file)
	{
		out += " ";
		out += AbsoluteSourcePath(compiler->GetDebugInfo().GetFilePath(at.file));
	}
	out += "\n";
}

/* One entry for each line SplitArctyxLines makes from src. */
static ehs::Vector<TemplateLine> ReadLineMarks(Compiler *compiler, const ehs::Str_8 &src)
{
	const ehs::Str_8 mark = TEMPLATE_LINE_MARK;
	ehs::Vector<TemplateLine> map;
	TemplateLine next;
	bool inBlockComment = false;
	ehs::UInt_64 start = 0;
	for (ehs::UInt_64 i = 0; i <= src.Size(); ++i)
	{
		if (i < src.Size() && src[i] != '\n')
			continue;
		const ehs::Str_8 line(&src[start], i - start);
		/* The tokenizer drops lines without tokens, except one at the very start. */
		bool opensComment = inBlockComment;
		if (!start && !LineEmitsTokens(line, opensComment))
			map.Push(TemplateLine());
		start = i + 1;

		bool marked = line.Size() > mark.Size();
		for (ehs::UInt_64 c = 0; marked && c < mark.Size(); ++c)
			marked = line[c] == mark[c];
		if (marked)
		{
			ehs::UInt_64 at = mark.Size();
			next.line = 0;
			for (; at < line.Size() && line[at] >= '0' && line[at] <= '9'; ++at)
				next.line = next.line * 10 + (ehs::UInt_32)(line[at] - '0');
			if (at + 1 < line.Size() && line[at] == ' ')
				next.file = compiler->GetDebugInfo().AddFile(ehs::Str_8(&line[at + 1], line.Size() - at - 1));
			continue;
		}
		if (!LineEmitsTokens(line, inBlockComment))
			continue;
		map.Push(next);
		if (next.line)
			++next.line;
	}
	return map;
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

static void OpenNamespaceText(const ehs::Str_8 &ns, ehs::Str_8 &out)
{
	const ehs::Vector<ehs::Str_8> parts = ScopeParts(ns);
	for (ehs::UInt_64 i = 0; i < parts.Size(); ++i)
		out += "Namespace " + parts[i] + "\n{\n";
}

static void CloseNamespaceText(const ehs::Str_8 &ns, ehs::Str_8 &out)
{
	const ehs::Vector<ehs::Str_8> parts = ScopeParts(ns);
	for (ehs::UInt_64 i = 0; i < parts.Size(); ++i)
		out += "}\n";
}

/* The name in Priv Enum Name, or 0. */
static ehs::UInt_64 EnumNameAt(const ehs::Array<Token> &line)
{
	ehs::UInt_64 at = 0;
	while (at < line.Size() && IsTplModifier(line[at]))
		++at;
	return at + 1 < line.Size() && line[at].GetType() == TokenT::KEYWORD && TplTokEq(line[at], "Enum") &&
		IsNameToken(line[at + 1]) ? at + 1 : 0;
}

/* A class template leaves the program, but its enums stay. They are declared by their full name. */
static void KeepTemplateEnums(ehs::Vector<ehs::Array<Token>> &lines, ehs::Vector<ehs::UInt_8> &blank)
{
	NameScopes scopes;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		const ehs::UInt_64 nameAt = EnumNameAt(lines[i]);
		const bool keep = nameAt && blank[i] && scopes.Kind() == NameScopeKind::TYPE;
		const ehs::Str_8 scope = scopes.Scope();
		scopes.Line(lines[i], true);
		if (!keep)
			continue;
		const ehs::UInt_64 end = FindTemplateBodyEnd(lines, i);
		for (ehs::UInt_64 b = i; b <= end; ++b)
			blank[b] = 0;
		ehs::Array<Token> head = lines[i];
		head[nameAt] = Token(TokenT::IDENTIFIER, JoinScope(scope, head[nameAt].GetValue()));
		lines[i] = head;
	}
}

static bool CollectTemplatesFromLines(Compiler *compiler, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<TemplateDef> &defs, ehs::Vector<ehs::UInt_8> &blank, bool fromLibrary,
	const ehs::Vector<TemplateLine> *libraryMap = nullptr)
{
	ehs::Str_8 pendingClass;
	bool pendingStruct = false;
	ehs::Vector<ehs::Str_8> owners;
	ehs::Vector<ehs::UInt_8> ownerStructs;
	ehs::Vector<ehs::UInt_64> ownerDepths;
	ehs::UInt_64 depth = 0;
	const ehs::Vector<ehs::Str_8> lineNs = LineNamespaces(lines);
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
			def.owner = JoinScope(lineNs[i], classOwner);
		}
		def.shortName = def.name;
		def.ns = lineNs[i];
		if (!def.isMethod && IsNameToken(line[nameAt]))
			def.name = JoinScope(def.ns, def.shortName);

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

		OpenNamespaceText(def.ns, def.sourceText);
		if (def.isMethod && def.owner.Size())
		{
			def.sourceText += "Class ";
			def.sourceText += classOwner;
			def.sourceText += "\n{\n";
		}
		TemplateLine prev;
		ehs::UInt_64 enumEnd = i;
		NameScopes inner;
		for (ehs::UInt_64 b = i; b <= bodyEnd; ++b)
		{
			/* The instances share the enum of the template. KeepTemplateEnums declares it once. */
			if (!def.isFunction && b > enumEnd && EnumNameAt(lines[b]))
			{
				enumEnd = FindTemplateBodyEnd(lines, b);
				const ehs::Vector<ehs::Str_8> parts = ScopeParts(inner.Scope());
				def.enumPaths.Push(parts.Size() > 1 ? parts[1] : lines[b][EnumNameAt(lines[b])].GetValue());
			}
			inner.Line(lines[b], true);
			def.body.Push(b > i && b <= enumEnd ? ehs::Array<Token>() : lines[b]);
			TemplateLine at;
			if (compiler && !fromLibrary)
				compiler->GetDebugInfo().ResolveConcatLine((ehs::UInt_32)(b + 1), at.file, at.line);
			else if (libraryMap && b < libraryMap->Size())
				at = (*libraryMap)[b];
			if (compiler)
				AppendLineMark(compiler, def.sourceText, at, prev);
			prev = at;
			AppendSourceLine(def.sourceText, lines[b]);
			def.bodyFiles.Push(at.file);
			def.bodyLines.Push(at.line);
			if (!fromLibrary && b < blank.Size())
				blank[b] = 1;
		}
		if (def.isMethod && def.owner.Size())
			def.sourceText += "}\n";
		CloseNamespaceText(def.ns, def.sourceText);

		def.fromLibrary = fromLibrary;
		if (fromLibrary)
		{
			/* Line 0 is DWARF for "no source", so unmapped library code is never shown as the main file. */
			def.debugLine = 0;
			if (def.bodyFiles[0] && def.bodyLines[0])
			{
				def.debugFile = def.bodyFiles[0];
				def.debugLine = def.bodyLines[0];
			}
		}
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
		line[1].GetValue() == def.shortName && IsOpenAngle(line[2]))
		nameAt = 1;
	else if (def.isFunction)
	{
		for (ehs::UInt_64 i = 0; i + 1 < line.Size(); ++i)
		{
			if (line[i].GetValue() == def.shortName && IsOpenAngle(line[i + 1]))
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
	const ehs::Str_8 declared = def.name == def.shortName ? mangled :
		def.shortName + ehs::Str_8(&mangled[def.name.Size()], mangled.Size() - def.name.Size());
	for (ehs::UInt_64 i = 0; i < line.Size(); ++i)
	{
		const bool full = line[i].GetValue() == def.name;
		if (!IsTemplateHead(line[i]) || (!full && line[i].GetValue() != def.shortName))
			continue;
		/* A field or variable that shares the short name. */
		if (!full && !def.isFunction && i && (line[i - 1].GetValue() == "." || line[i - 1].GetValue() == "->" ||
			IsNameToken(line[i - 1])))
			continue;
		/* The instances share the enums of the template. */
		const ehs::UInt_64 next = i + 1 + ScopeSepAt(line, i + 1);
		bool enumPath = false;
		for (ehs::UInt_64 e = 0; next > i + 1 && next < line.Size() && e < def.enumPaths.Size(); ++e)
			if (line[next].GetValue() == def.enumPaths[e])
				enumPath = true;
		if (enumPath)
			continue;
		/* Function templates named '+' must not rewrite every '+' in the body. */
		if (def.isFunction && (i + 1 >= line.Size() || line[i + 1].GetValue() != "("))
			continue;
		TokenT kind = def.isFunction ? TokenT::IDENTIFIER : line[i].GetType();
		line[i] = Token(kind, full ? mangled : declared);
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
	const ehs::Vector<ehs::Str_8> lineNs = LineNamespaces(lines);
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

		ehs::Str_8 aliasName = JoinScope(lineNs[i], line[1].GetValue());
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
		OpenNamespaceText(lineNs[i], alias.sourceText);
		AppendSourceLine(alias.sourceText, line);
		CloseNamespaceText(lineNs[i], alias.sourceText);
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
		return def.name == def.shortName ? JoinScope(def.ns, mangled) : mangled;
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

/* LineDeclaresType for a full name. */
static bool DeclaresScopedType(const ehs::Vector<ehs::Array<Token>> &lines, ehs::UInt_64 at, const ehs::Str_8 &full)
{
	ehs::Str_8 ns, name;
	SplitScope(full, ns, name);
	return LineDeclaresType(lines[at], name) && NamespaceOfLine(lines, at) == ns;
}

static void AppendNamespaceLines(Compiler *compiler, ehs::Vector<ehs::Array<Token>> &lines, const TemplateDef &def,
	const ehs::Str_8 &ns, bool open);

static void AppendOwnerStubLine(Compiler *compiler, ehs::Vector<ehs::Array<Token>> &lines, const TemplateDef &def,
	const ehs::Array<Token> &line)
{
	lines.Push(line);
	if (compiler)
		compiler->GetDebugInfo().MapConcatLine(def.debugFile, def.debugLine);
}

static bool FindOwnerClose(const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &owner, ehs::UInt_64 &closeAt);

/* Opens or closes ns around generated code. */
static void AppendNamespaceLines(Compiler *compiler, ehs::Vector<ehs::Array<Token>> &lines, const TemplateDef &def,
	const ehs::Str_8 &ns, bool open)
{
	const ehs::Vector<ehs::Str_8> parts = ScopeParts(ns);
	for (ehs::UInt_64 i = 0; i < parts.Size(); ++i)
	{
		ehs::Array<Token> brace;
		brace.Push(Token(TokenT::ENCAPSULATOR, ehs::Str_8(open ? "{" : "}")));
		if (open)
		{
			ehs::Array<Token> head;
			head.Push(Token(TokenT::KEYWORD, ehs::Str_8("Namespace")));
			head.Push(Token(TokenT::IDENTIFIER, parts[i]));
			AppendOwnerStubLine(compiler, lines, def, head);
		}
		AppendOwnerStubLine(compiler, lines, def, brace);
	}
}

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

	ehs::Str_8 ns, name;
	SplitScope(def.owner, ns, name);
	AppendNamespaceLines(compiler, lines, def, ns, true);
	ehs::Vector<Token> head;
	head.Push({TokenT::KEYWORD, ehs::Str_8("Class")});
	head.Push({TokenT::IDENTIFIER, name});
	AppendOwnerStubLine(compiler, lines, def, ehs::Array<Token>(&head[0], head.Size()));
	ehs::Vector<Token> open;
	open.Push({TokenT::ENCAPSULATOR, ehs::Str_8("{")});
	AppendOwnerStubLine(compiler, lines, def, ehs::Array<Token>(&open[0], open.Size()));
	ehs::Vector<Token> close;
	close.Push({TokenT::ENCAPSULATOR, ehs::Str_8("}")});
	AppendOwnerStubLine(compiler, lines, def, ehs::Array<Token>(&close[0], close.Size()));
	AppendNamespaceLines(compiler, lines, def, ns, false);
	return FindOwnerClose(lines, def.owner, closeAt);
}

static bool FindOwnerClose(const ehs::Vector<ehs::Array<Token>> &lines, const ehs::Str_8 &owner, ehs::UInt_64 &closeAt)
{
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
	{
		if (!DeclaresScopedType(lines, i, owner))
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
			if (DeclaresScopedType(*lines, i, name))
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
			ehs::Str_8 curNs, curName;
			SplitScope(cur, curNs, curName);
			for (ehs::UInt_64 i = 0; i < lines->Size(); ++i)
			{
				const ehs::Array<Token> &decl = (*lines)[i];
				if (decl.Size() < 4 || !DeclaresTypeName(decl[0]) || decl[1].GetValue() != curName ||
					decl[2].GetValue() != ":" || NamespaceOfLine(*lines, i) != curNs)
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
	return owners.Size() ? JoinScope(NamespaceOfLine(lines, lineIndex), owners[owners.Size() - 1]) : ehs::Str_8();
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
	ehs::Str_8 mangled(&argBase[prefix.Size()], argBase.Size() - prefix.Size());
	/* Only the first "$$" belongs to this argument. The others are inside its own arguments. */
	ehs::Str_8 rest;
	bool inArgs = false;
	for (ehs::UInt_64 i = 0; i < mangled.Size(); ++i)
	{
		if (!inArgs && mangled[i] == '$' && i + 1 < mangled.Size() && mangled[i + 1] == '$')
		{
			rest += "::";
			++i;
			continue;
		}
		if (mangled[i] == '$')
			inArgs = true;
		rest.Push(mangled[i]);
	}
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

/* A library stores the values of an enum, and each value names its enum. */
static bool IsEnumValue(const Symbol &sym)
{
	return sym.GetType() == SymbolType::VARIABLE && sym.GetAddress() == 18446744073709551615ull &&
		sym.GetParentName().Size();
}

bool ExpandTemplates(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<ehs::Array<Token>> &out, ehs::Vector<EnumType> &enums)
{
	out.Clear();
	enums.Clear();
	if (compiler)
		compiler->SetTemplateSource({});

	ehs::Vector<ehs::Array<Token>> work;
	for (ehs::UInt_64 i = 0; i < lines.Size(); ++i)
		work.Push(lines[i]);

	ehs::Vector<TemplateDef> defs;
	ehs::Vector<ehs::UInt_8> blank;
	for (ehs::UInt_64 i = 0; i < work.Size(); ++i)
		blank.Push(0);

	ehs::Vector<ehs::Vector<ehs::Array<Token>>> libraryLines;
	ehs::Vector<ehs::Vector<TemplateLine>> libraryMaps;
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
			}
			libraryMaps.Push(src.Size() ? ReadLineMarks(compiler, src) : ehs::Vector<TemplateLine>());
			libraryLines.Push((ehs::Vector<ehs::Array<Token>> &&)libLines);
		}
	}

	if (!RejectNestedTypes(work))
		return false;

	ScopedNames names;
	CollectScopedNames(work, names);
	for (ehs::UInt_64 li = 0; li < libraryLines.Size(); ++li)
		CollectScopedNames(libraryLines[li], names);
	const ehs::Array<Symbol> *imported = compiler ? compiler->GetSymbols() : nullptr;
	for (ehs::UInt_64 i = 0; imported && i < imported->Size(); ++i)
	{
		const Symbol &sym = (*imported)[i];
		const bool type = sym.GetType() == SymbolType::CLASS || sym.GetType() == SymbolType::STRUCTURE;
		ehs::Str_8 ns, name;
		if (type && !sym.GetName().Contains("."))
		{
			SplitScope(sym.GetName(), ns, name);
			names.Add(ns, name, ScopedNameKind::TYPE);
			std::vector<ScopedParent> &parents = names.parents[StdStr(sym.GetName())];
			if (sym.GetParentName().Size())
				parents.push_back({ehs::Str_8(), sym.GetParentName()});
			for (ehs::UInt_64 p = 0; p < sym.GetParams().Size(); ++p)
				parents.push_back({ehs::Str_8(), sym.GetParams()[p].typeName});
		}
	}
	/* The classes are known now, so an enum of a class is told apart from one of a namespace. */
	for (ehs::UInt_64 i = 0; imported && i < imported->Size(); ++i)
	{
		const Symbol &sym = (*imported)[i];
		if (!IsEnumValue(sym))
			continue;
		ehs::Str_8 owner, name;
		SplitScope(sym.GetParentName(), owner, name);
		names.enumBases.emplace(StdStr(sym.GetParentName()), sym.GetValueType());
		if (owner.Size() && names.parents.count(StdStr(owner)))
			names.AddTypeEnum(owner, name, sym.IsPrivate() ? EnumAccess::PRIVATE :
				sym.IsProtected() ? EnumAccess::PROTECTED : EnumAccess::PUBLIC);
		else
			names.Add(owner, name, ScopedNameKind::ENUM);
	}
	for (const auto &entry : names.names)
		if (entry.second == ScopedNameKind::ENUM)
			enums.Push({ehs::Str_8(entry.first.c_str(), entry.first.size()), names.enumBases[entry.first]});
	if (!QualifyNames(names, work, true))
		return false;
	for (ehs::UInt_64 li = 0; li < libraryLines.Size(); ++li)
		QualifyNames(names, libraryLines[li], false);

	if (!CollectTemplatesFromLines(compiler, work, defs, blank, false))
		return false;
	KeepTemplateEnums(work, blank);
	for (ehs::UInt_64 li = 0; li < libraryLines.Size(); ++li)
	{
		ehs::Vector<ehs::UInt_8> ignored;
		if (!CollectTemplatesFromLines(compiler, libraryLines[li], defs, ignored, true,
			libraryMaps[li].Size() == libraryLines[li].Size() ? &libraryMaps[li] : nullptr))
			return false;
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
			if (!def->isMethod)
				AppendNamespaceLines(compiler, out, *def, def->ns, true);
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
			if (!def->isMethod)
				AppendNamespaceLines(compiler, out, *def, def->ns, false);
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