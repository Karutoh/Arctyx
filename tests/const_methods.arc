#include "../std/Console.arc"

Class Box
{
	UInt_64 value

	Box(UInt_64 v)
	{
		this->value = v
	}

	UInt_64 Get() Const
	{
		Return this->value
	}

	Void Set(UInt_64 v)
	{
		this->value = v
		Return
	}

	UInt_64() Const
	{
		Return this->value
	}
}

UInt_8 Main(const Char_8 *args)
{
	Box live(4)
	if (live.Get() != 4)
		Return 1
	live.Set(5)
	if (live.Get() != 5)
		Return 2

	Const Box frozen(7)
	if (frozen.Get() != 7)
		Return 3
	UInt_64 n = frozen
	if (n != 7)
		Return 4

	Char_8 ok[] = "const methods ok"
	ehs::Console::WriteLn(ok, 16)
	Return 0
}
