#library "shared_lib.so"

#include "../std/Console.arc"

UInt_8 Main(Const Char_8 *args)
{
	If (Add(20, 22) != 42)
		Return 1
	If (Math::Mul(6, 7) != 42)
		Return 2
	Char_8 msg[] = "shared ok"
	ehs::Console::WriteLn(msg, 9)
	Return 0
}
