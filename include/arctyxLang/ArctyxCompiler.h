#pragma once

#include "arctyx/compiler/Compiler.h"

void SetErrorCompiler(Compiler *compiler);
void SetErrorLine(ehs::UInt_64 lineIndex);
void ClearErrorLine();
void LangErr(const ehs::Str_8 &msg);
void LangWarn(const ehs::Str_8 &msg);
void LangErrAt(const ehs::Str_8 &filePath, ehs::UInt_32 line, const ehs::Str_8 &msg);

ehs::Vector<Token> CompileIntoTokens(Compiler *compiler, const Language *lang, const ehs::Str_8 &code);

ehs::Vector<Token> TokenizeArctyx(const Language *lang, const ehs::Str_8 &code);

ehs::Vector<ehs::Array<Token>> SplitArctyxLines(const ehs::Vector<Token> &tokens);

bool ExpandTemplates(Compiler *compiler, const Language *lang, const ehs::Vector<ehs::Array<Token>> &lines,
	ehs::Vector<ehs::Array<Token>> &out);

ehs::Vector<ehs::Byte> CompileIntoMachineCode(Compiler *compiler, const Language *lang, const Architecture *arch, const ehs::Vector<Token> &tokens);