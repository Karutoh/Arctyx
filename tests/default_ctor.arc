#include "../std/Console.arc"

Class Box
{
	UInt_64 value

	Box()
	{
		this->value = 3
	}

	UInt_64 Get() Const
	{
		Return this->value
	}
}

UInt_8 Main(const Char_8 *args)
{
	Box a
	if (a.Get() != 3)
		Return 1

	Box b()
	if (b.Get() != 3)
		Return 2

	Const Box c
	if (c.Get() != 3)
		Return 3

	Box *p = New Box
	if (p->Get() != 3)
		Return 4
	Del p

	Box *q = New Box()
	if (q->Get() != 3)
		Return 5
	Del q

	Char_8 ok[] = "default ctor ok"
	ehs::Console::WriteLn(ok, 15)
	Return 0
}
