#include "symbol_fallback_ns_unit.arc"

UInt_8 Main(Const Char_8 *args)
{
	If (ehs::Console::FromTagged() != 2)
		Return 1
	If (ehs::Console::FromBase() != 7)
		Return 2
	If (ehs::Console::Overridden() != 9)
		Return 3
	Return 0
}
