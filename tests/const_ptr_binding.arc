UInt_64 WriteThrough(UInt_64 * Const p, UInt_64 v)
{
	*p = v
	Return *p
}

UInt_64 ReadConstPtr(Const UInt_64 * Const p)
{
	Return *p
}

UInt_64 AddOne(UInt_64 * Const p)
{
	p[0] = *p + 1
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

Class Holder
{
	UInt_64 * Const slot
	Const UInt_64 * frozen

	Holder(UInt_64 * p, Const UInt_64 * c)
	{
		this->slot = p
		this->frozen = c
	}

	UInt_64 GetSlot()
	{
		UInt_64 * p = this->slot
		Return *p
	}

	Void BumpSlot()
	{
		UInt_64 * p = this->slot
		*p = *p + 1
		Return
	}

	UInt_64 GetFrozen()
	{
		Const UInt_64 * p = this->frozen
		Return *p
	}
}

UInt_8 Main(Const Char_8 *args)
{
	UInt_64 a = 3
	UInt_64 b = 9
	UInt_64 * Const p = &a
	If (*p != 3)
		Return 1
	*p = 4
	If (a != 4)
		Return 2
	If (WriteThrough(p, 5) != 5)
		Return 3
	If (AddOne(p) != 6)
		Return 4

	Const UInt_64 * Const cp = &b
	If (*cp != 9)
		Return 5
	If (ReadConstPtr(cp) != 9)
		Return 6

	Box box(7)
	Box * Const bp = &box
	If (bp->Get() != 7)
		Return 7
	bp->Set(8)
	If (box.Get() != 8)
		Return 8
	Box other(11)
	Const Box * Const cbp = &other
	If (cbp->Get() != 11)
		Return 9

	UInt_64 * ap = &a
	Const UInt_64 * bp = &b
	Holder h(ap, bp)
	If (h.GetSlot() != 6)
		Return 10
	h.BumpSlot()
	If (a != 7)
		Return 11
	If (h.GetFrozen() != 9)
		Return 12

	Static UInt_64 * Const sp = &a
	If (*sp != 7)
		Return 13
	*sp = 12
	If (a != 12)
		Return 14

	Return 0
}
