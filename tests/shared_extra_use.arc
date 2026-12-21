#library "shared_extra.so"

#include "../std/Console.arc"

UInt_8 Main(Const Char_8 *args)
{
	Counter c(9)
	If (c.Get() != 9)
		Return 1

	Slot<UInt_64> s(11)
	If (s.Get() != 11)
		Return 2

	Char_8 *tag = Tag()
	UInt_64 c0 = tag[0]
	c0 = c0 & 255
	UInt_64 c1 = tag[1]
	c1 = c1 & 255
	If (c0 != 115)
		Return 3
	If (c1 != 111)
		Return 4

	If (Pid() == 0)
		Return 5

	Char_8 msg[] = "shared extra ok"
	ehs::Console::WriteLn(msg, 15)
	Return 0
}
