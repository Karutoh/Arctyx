#include "symbol_fallback_unit.arc"

UInt_8 Main(Const Char_8 *args)
{
	If (FromTagged() != 2)
		Return 1
	If (FromBase() != 7)
		Return 2
	If (Overridden() != 9)
		Return 3
	Return 0
}
