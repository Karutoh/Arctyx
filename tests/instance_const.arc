#include "../std/Console.arc"

Class Box
{
	Const UInt_64 tag

	Box()
	{
		this->tag = 9
	}

	UInt_64 Tag()
	{
		Return tag
	}
}

UInt_64 Main()
{
	Box *b = New Box()
	If (b->Tag() != 9)
		Return 1
	Del b
	Char_8 ok[] = "iconst ok"
	ehs::Console::WriteLn(ok, 9)
	Return 0
}
