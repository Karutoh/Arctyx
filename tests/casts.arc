#include "../std/Console.arc"

Class Text
{
	Priv Char_8 *data
	Priv UInt_64 len

	Text(Const Char_8 *src)
	{
		UInt_64 n = 0
		While (src[n])
			++n
		len = n
		data = New Char_8[len + 1]
		For (UInt_64 i = 0; i < len + 1; ++i)
			data[i] = src[i]
	}

	~Text()
	{
		DelArr data
	}

	UInt_64 Len()
	{
		Return this->len
	}

	Const Char_8 *()
	{
		Return this->data
	}

	UInt_64()
	{
		Return this->len
	}

	Char_8 *CStr()
	{
		Return this
	}
}

Class Count
{
	UInt_64 n

	Count(UInt_64 v)
	{
		this->n = v
	}

	UInt_64()
	{
		Return this->n
	}
}

Class Box<T>
{
	T value

	Box(T v)
	{
		this->value = v
	}

	T()
	{
		Return this->value
	}
}

UInt_64 FirstIsH(Char_8 *s)
{
	If (s[0] == 72)
		Return 1
	Return 0
}

UInt_64 AddCount(UInt_64 a, UInt_64 b)
{
	Return a + b
}

UInt_8 Main(Const Char_8 *args)
{
	Text t("Hi")
	Char_8 *p = t
	If (p[0] != 72)
		Return 1
	If (p[1] != 105)
		Return 2
	If (FirstIsH(t) != 1)
		Return 3

	p = t
	If (p[0] != 72)
		Return 4

	Char_8 *q = (Const Char_8 *)t
	If (q[1] != 105)
		Return 5

	UInt_64 n = t
	If (n != 2)
		Return 6
	UInt_64 castN = (UInt_64)t
	If (castN != 2)
		Return 11

	Char_8 *fromMethod = t.CStr()
	If (fromMethod[0] != 72)
		Return 7

	Count c(9)
	UInt_64 got = c
	If (got != 9)
		Return 8
	If (AddCount(c, 1) != 10)
		Return 9

	Box<UInt_64> b(11)
	UInt_64 boxed = b
	If (boxed != 11)
		Return 10

	Char_8 ok[] = "casts ok"
	ehs::Console::WriteLn(ok, 8)
	Return 0
}
