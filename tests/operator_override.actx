Class Num
{
	UInt_64 v

	Num()
	{
		this->v = 0
	}

	Num(UInt_64 x)
	{
		this->v = x
	}

	Virt UInt_64 +(Num *o)
	{
		Return this->v + o->v
	}

	UInt_64 -(Num *o)
	{
		Return this->v - o->v
	}

	Virt Void =(Num *src)
	{
		this->v = src->v
	}

	Virt Void +=(Num *o)
	{
		this->v = this->v + o->v
	}

	Virt Void ++()
	{
		this->v = this->v + 1
	}

	Virt UInt_64()
	{
		Return this->v
	}

	UInt_64 Get()
	{
		Return this->v
	}
}

Class Twice : Num
{
	Twice()
	{
	}

	Twice(UInt_64 x)
	{
		Num(x)
	}

	UInt_64 +(Num *o)
	{
		Return this->v + o->v + 100
	}

	UInt_64 -(Num *o)
	{
		Return this->v - o->v + 50
	}

	Void =(Num *src)
	{
		this->v = src->v + 1
	}

	Void +=(Num *o)
	{
		this->v = this->v + o->v + 10
	}

	Void ++()
	{
		this->v = this->v + 2
	}

	UInt_64()
	{
		Return this->v * 2
	}
}

Class Hidden : Num
{
	Hidden(UInt_64 x)
	{
		Num(x)
	}

	UInt_64 -(Num *o)
	{
		Return this->v - o->v + 7
	}
}

Class Shape
{
	Virt UInt_64 Area() = Null
	Virt UInt_64 +(Shape *o) = Null
	Virt UInt_64() = Null
}

Class Square : Shape
{
	UInt_64 side

	Square(UInt_64 s)
	{
		this->side = s
	}

	UInt_64 Area()
	{
		Return this->side * this->side
	}

	UInt_64 +(Shape *o)
	{
		Return this->side + 1
	}

	UInt_64()
	{
		Return this->side
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Num a(2)
	Num b(3)
	If (a + b != 5)
		Return 1
	If (a - b != 18446744073709551615)
		Return 2

	Twice t(2)
	If (t + b != 105)
		Return 3
	If (t - b != 49)
		Return 4

	Num *p = &t
	If (*p + b != 105)
		Return 5
	If (*p - b != 18446744073709551615)
		Return 6

	UInt_64 n = t
	If (n != 4)
		Return 7
	n = *p
	If (n != 4)
		Return 8

	Num c(9)
	t = c
	If (t.Get() != 10)
		Return 9
	p = &t
	*p = b
	If (t.Get() != 4)
		Return 10

	t += b
	If (t.Get() != 17)
		Return 11
	p = &t
	*p += b
	If (t.Get() != 30)
		Return 12

	++t
	If (t.Get() != 32)
		Return 13
	p = &t
	++*p
	If (t.Get() != 34)
		Return 14

	Num *moved = p
	++p
	If (p == moved)
		Return 24
	If (t.Get() != 34)
		Return 25
	p = moved

	Hidden h(8)
	If (h - b != 12)
		Return 15
	Num *hp = &h
	If (*hp - b != 5)
		Return 16
	If (*hp + b != 11)
		Return 17

	Twice *heap = New Twice(4)
	Num *np = heap
	If (*np + b != 107)
		Return 18
	n = *np
	If (n != 8)
		Return 19
	Del heap

	Square sq(5)
	If (sq.Area() != 25)
		Return 20
	Shape *sh = &sq
	If (sh->Area() != 25)
		Return 21
	n = *sh
	If (n != 5)
		Return 22
	Shape *heapSh = New Square(6)
	n = *heapSh
	If (n != 6)
		Return 23
	Del heapSh

	Return 0
}
