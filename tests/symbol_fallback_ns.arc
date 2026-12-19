#include "symbol_fallback_ns_unit.arc"

UInt_8 Main(const Char_8 *args)
{
	if (Console.FromTagged() != 2)
		Return 1
	if (Console.FromBase() != 7)
		Return 2
	if (Console.Overridden() != 9)
		Return 3
	Return 0
}
