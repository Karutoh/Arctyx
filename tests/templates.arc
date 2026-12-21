#include "../std/Console.arc"

Class Box<T>
{
	T value

	Box(T v)
	{
		this->value = v
	}

	T Get()
	{
		Return this->value
	}

	Void Set(T v)
	{
		this->value = v
		Return
	}
}

T Max<T>(T a, T b)
{
	If (a > b)
		Return a
	Return b
}

UInt_8 Main(Const Char_8 *args)
{
	Box<UInt_64> n(4)
	If (n.Get() != 4)
		Return 1
	n.Set(9)
	If (n.Get() != 9)
		Return 2

	Box<UInt_8> b(3)
	If (b.Get() != 3)
		Return 3

	UInt_64 m = Max<UInt_64>(3, 8)
	If (m != 8)
		Return 4

	Char_8 msg[] = "templates ok"
	ehs::Console::WriteLn(msg, 12)
	Return 0
}
