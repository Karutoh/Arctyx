#library "alias_slot"

#include "../std/Console.arc"

UInt_8 Main(const Char_8 *args)
{
	Slot64 s(11)
	if (s.Get() != 11)
		Return 1
	Char_8 msg[] = "alias lib ok"
	ehs::Console::WriteLn(msg, 12)
	Return 0
}
