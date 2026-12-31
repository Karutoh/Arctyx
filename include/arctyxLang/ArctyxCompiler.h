#pragma once

#include "arctyx/compiler/Compiler.h"

/* Registers the Arctyx language. An architecture must already be loaded. */
bool RegisterArctyxLanguage();

void SetErrorCompiler(Compiler *compiler);
void SetErrorLine(ehs::UInt_64 lineIndex);
void ClearErrorLine();
void LangErr(const ehs::Str_8 &msg);
void LangErrAt(const ehs::Str_8 &filePath, ehs::UInt_32 line, const ehs::Str_8 &msg);

ehs::Vector<Token> CompileIntoTokens(Compiler *compiler, const Language *lang, const ehs::Str_8 &code);

ehs::Vector<Token> TokenizeArctyx(const Language *lang, const ehs::Str_8 &code);

ehs::Vector<ehs::Array<Token>> SplitArctyxLines(const ehs::Vector<Token> &tokens);

/* Spells the '::' of a type inside a mangled name. */
ehs::Str_8 MangleScope(const ehs::Str_8 &name);

/* An enum and the integer type that stores it, as in Enum State : UInt_8. */
struct EnumType
{
	ehs::Str_8 name;
	ehs::Str_8 base;
};

/* enums receives every enum of the program and its libraries, by full name. */
bool ExpandTemplates(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<ehs::Array<Token>> &out, ehs::Vector<EnumType> &enums);

ehs::Vector<ehs::Byte> CompileIntoMachineCode(Compiler *compiler, const Language *lang, const Architecture *arch, const ehs::Vector<Token> &tokens);