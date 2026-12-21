#library "templates_slot"

#include "../std/Console.arc"

UInt_8 Main(const Char_8 *args)
{
	Slot<UInt_64> s(11)
	if (s.Get() != 11)
		Return 1
	Char_8 msg[] = "template lib ok"
	ehs::Console::WriteLn(msg, 15)
	Return 0
}
