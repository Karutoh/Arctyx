#include <ehs/Str.h>
#include <ehs/Version.h>

#include "arctyx/Arctyx.h"
#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/Language.h"
#include "arctyx/compiler/Stack.h"
#include "arctyx/compiler/Symbol.h"
#include "arctyx/compiler/Compiler.h"

#include "arctyxLang/ArctyxCompiler.h"
#include "arctyx/PluginApi.h"

ARCTYX_PLUGIN_API ehs::Version GetPluginVersion();

ARCTYX_PLUGIN_API bool InitializePlugin()
{
    // Language plugin requires at least one architecture plugin to be loaded first.
    if (!Architecture::Names().Size())
        return false;

    Language arctyx("Arctyx", GetPluginVersion());

    arctyx.AddEOL('\n');
    arctyx.AddEOL(';');

    arctyx.AddPrimitive({"Bool", 1, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"Byte", 1, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"Char_8", 1, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"Char_16", 2, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"Char_32", 4, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"UInt_8", 1, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"UInt_16", 2, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"UInt_32", 4, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"UInt_64", 8, Signedness::UNSIGNED});
    arctyx.AddPrimitive({"SInt_8", 1, Signedness::SIGNED});
    arctyx.AddPrimitive({"SInt_16", 2, Signedness::SIGNED});
    arctyx.AddPrimitive({"SInt_32", 4, Signedness::SIGNED});
    arctyx.AddPrimitive({"SInt_64", 8, Signedness::SIGNED});
    arctyx.AddPrimitive({"Float_32", 4, Signedness::SIGNED});
    arctyx.AddPrimitive({"Float_64", 8, Signedness::SIGNED});
    arctyx.AddPrimitive({"Void", 0, Signedness::UNSIGNED});

    arctyx.AddOperator({"=", "Assign"});
    arctyx.AddOperator({"+", "Add"});
    arctyx.AddOperator({"-", "Subtract"});
    arctyx.AddOperator({"++", "Increment"});
    arctyx.AddOperator({"--", "Decrement"});
    arctyx.AddOperator({"*", "Multiply"});
    arctyx.AddOperator({"/", "Divide"});
    arctyx.AddOperator({"%", "Mod"});
    arctyx.AddOperator({"<", "Less Than"});
    arctyx.AddOperator({">", "Greater Than"});
    arctyx.AddOperator({"<=", "Less Than or Equal"});
    arctyx.AddOperator({">=", "Greater Than or Equal"});
    arctyx.AddOperator({"==", "Equal"});
    arctyx.AddOperator({"!=", "Not Equal"});
    arctyx.AddOperator({"!", "Logical Not"});
    arctyx.AddOperator({"&&", "Logical And"});
    arctyx.AddOperator({"||", "Logical Or"});
    arctyx.AddOperator({"&", "Bitwise And"});
    arctyx.AddOperator({"|", "Bitwise Or"});
    arctyx.AddOperator({"^", "Bitwise Xor"});
    arctyx.AddOperator({"<<", "Shift Left"});
    arctyx.AddOperator({">>", "Shift Right"});
    arctyx.AddOperator({"~", "Bitwise Not"});
    arctyx.AddOperator({"?", "Conditional"});
    arctyx.AddOperator({"[]", "Index"});

    arctyx.AddKeyword("If");
    arctyx.AddKeyword("Elif");
    arctyx.AddKeyword("Else");
    arctyx.AddKeyword("While");
    arctyx.AddKeyword("For");
    arctyx.AddKeyword("Switch");
    arctyx.AddKeyword("Case");
    arctyx.AddKeyword("Default");
    arctyx.AddKeyword("Return");
    arctyx.AddKeyword("Break");
    arctyx.AddKeyword("Continue");
    arctyx.AddKeyword("Defer");
    arctyx.AddKeyword("Const");
    arctyx.AddKeyword("Class");
	arctyx.AddKeyword("Struct");
    arctyx.AddKeyword("Prot");
    arctyx.AddKeyword("Priv");
    arctyx.AddKeyword("Static");
    arctyx.AddKeyword("Virt");
    arctyx.AddKeyword("New");
    arctyx.AddKeyword("Del");
    arctyx.AddKeyword("DelArr");
    arctyx.AddKeyword("Enum");
	arctyx.AddKeyword("Namespace");
	arctyx.AddKeyword("Syscall");
	arctyx.AddKeyword("Extern");
	arctyx.AddKeyword("IsA");
	arctyx.AddKeyword("TypeOf");
	arctyx.AddKeyword("FnAddr");
	arctyx.AddKeyword("DataAddr");
	arctyx.AddKeyword("Mv");
	arctyx.AddKeyword("Alias");
	arctyx.AddKeyword("Sizeof");
	arctyx.AddKeyword("Interface");

    arctyx.SetCompileIntoTokensCb(CompileIntoTokens);

    arctyx.SetCompileIntoMachineCodeCb(CompileIntoMachineCode);

    Language::Add((Language &&)arctyx);

    return true;
}

ARCTYX_PLUGIN_API ehs::Str_8 GetPluginName()
{
    return "Arctyx Language";
}

ARCTYX_PLUGIN_API ehs::Version GetPluginVersion()
{
    return {1, 0, 0};
}

ARCTYX_PLUGIN_API bool ShutdownPlugin()
{
    return true;
}