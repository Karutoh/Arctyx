UInt_64 WriteThrough(UInt_64 *p, UInt_64 v)
{
	*p = v
	Return *p
}

UInt_64 ReadThrough(Const UInt_64 *p)
{
	Return *p
}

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
}

UInt_8 Main(Const Char_8 *args)
{
	UInt_64 a = 3
	UInt_64 b = 9
	Const UInt_64 *p = &a
	If (*p != 3)
		Return 1
	p = &b
	If (*p != 9)
		Return 2
	If (ReadThrough(p) != 9)
		Return 3
	If (WriteThrough(&a, 4) != 4)
		Return 4

	Box box(5)
	Const Box *bp = &box
	If (bp->Get() != 5)
		Return 5
	bp = &box
	Box other(8)
	bp = &other
	If (bp->Get() != 8)
		Return 6

	Return 0
}
