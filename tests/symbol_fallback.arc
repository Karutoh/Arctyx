#include "symbol_fallback_unit.arc"

UInt_8 Main(const Char_8 *args)
{
	if (FromTagged() != 2)
		Return 1
	if (FromBase() != 7)
		Return 2
	if (Overridden() != 9)
		Return 3
	Return 0
}
