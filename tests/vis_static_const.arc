#include "../std/Console.arc"

Class Box
{
	Priv UInt_64 secret
	Prot UInt_64 guarded
	UInt_64 open
	Static UInt_64 count
	Static Const UInt_64 tag = 9

	Box()
	{
		this->secret = 3
		this->guarded = 4
		this->open = 5
		count = count + 1
	}

	UInt_64 Secret()
	{
		Return secret
	}

	Static UInt_64 Count()
	{
		Return count
	}

	Static UInt_64 Tag()
	{
		Return tag
	}
}

Class Kid : Box
{
	Kid()
	{
		this->guarded = 4
	}

	UInt_64 Guarded()
	{
		Return guarded
	}
}

UInt_64 Bump()
{
	Static UInt_64 n = 0
	n = n + 1
	Return n
}

UInt_64 Main()
{
	Box *b = New Box()
	If (b->Secret() != 3)
		Return 1
	If (b->open != 5)
		Return 2
	Kid *k = New Kid()
	If (k->Guarded() != 4)
		Return 3
	If (Box::Count() != 1)
		Return 4
	If (Box::Count() != 1)
		Return 5
	If (Box::Tag() != 9)
		Return 6
	If (Bump() != 1)
		Return 7
	If (Bump() != 2)
		Return 8
	Const UInt_64 c = 11
	If (c != 11)
		Return 9
	Del k
	Del b
	Char_8 ok[] = "vis ok"
	ehs::Console::WriteLn(ok, 6)
	Return 0
}
