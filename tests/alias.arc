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
}

Alias Box64 = Box<UInt_64>
Alias Box8 = Box<UInt_8>

UInt_8 Main(Const Char_8 *args)
{
	Box64 n(4)
	If (n.Get() != 4)
		Return 1

	Box8 b(3)
	If (b.Get() != 3)
		Return 2

	Box<UInt_64> same(4)
	If (same.Get() != n.Get())
		Return 3

	Char_8 msg[] = "alias ok"
	ehs::Console::WriteLn(msg, 8)
	Return 0
}
