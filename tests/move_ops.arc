#include "../std/Console.arc"

Class Buf
{
	UInt_64 len
	UInt_64 tag

	Buf(UInt_64 n)
	{
		this->len = n
		this->tag = n + 1
	}

	Buf(Move Buf *src)
	{
		this->len = src->len
		this->tag = src->tag
		src->len = 0
		src->tag = 0
	}

	Void =(Move Buf *src)
	{
		this->len = src->len
		this->tag = src->tag
		src->len = 0
		src->tag = 0
	}

	UInt_64 Len()
	{
		Return this->len
	}

	UInt_64 Tag()
	{
		Return this->tag
	}

	UInt_64 +(Buf *other)
	{
		Return this->len + other->len
	}

	Bool ==(Buf *other)
	{
		If (this->len == other->len)
			Return True
		Return False
	}
}

Buf Make(UInt_64 n)
{
	Buf t(n)
	Return t
}

Class Pair
{
	UInt_64 a
	UInt_64 b

	Pair(UInt_64 x, UInt_64 y)
	{
		this->a = x
		this->b = y
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Buf a(4)
	If (a.Len() != 4)
		Return 1
	If (a.Tag() != 5)
		Return 2

	Buf b(Move a)
	If (b.Len() != 4)
		Return 3
	If (a.Len() != 0)
		Return 4

	Buf c(1)
	c = Move b
	If (c.Len() != 4)
		Return 5
	If (b.Len() != 0)
		Return 6

	Buf d = Make(7)
	If (d.Len() != 7)
		Return 7

	d = Make(9)
	If (d.Len() != 9)
		Return 8

	If (c + d != 13)
		Return 9
	If (c == d)
		Return 10

	Pair p(2, 3)
	Pair q(Move p)
	If (q.a != 2)
		Return 11
	If (q.b != 3)
		Return 12
	If (p.a != 0)
		Return 13

	Pair r(8, 9)
	Pair s(1, 1)
	s = Move r
	If (s.a != 8)
		Return 14
	If (r.a != 0)
		Return 15

	Pair t = s
	If (t.a != 8)
		Return 16
	If (s.a != 8)
		Return 17

	Char_8 ok[] = "move ok"
	ehs::Console::WriteLn(ok, 7)
	Return 0
}
