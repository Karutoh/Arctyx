#include "../std/Console.arc"

Enum Color
{
	Red
	Green = 5
	Blue
}

UInt_8 Main(const Char_8 *args)
{
	/* Braces inside strings must not break parsing. */
	Char_8 brace[] = "{ ok }"
	ehs::Console::WriteLn(brace, 6)

	/* Empty string literal + buffer. */
	Char_8 empty[] = ""
	if (empty[0] == 0)
	{
		Char_8 msg[] = "empty ok"
		ehs::Console::WriteLn(msg, 8)
	}

	/* Else / Elif */
	UInt_64 n = 2
	if (n == 1)
	{
		Char_8 a[] = "one"
		ehs::Console::WriteLn(a, 3)
	}
	elif (n == 2)
	{
		Char_8 b[] = "two"
		ehs::Console::WriteLn(b, 3)
	}
	else
	{
		Char_8 c[] = "other"
		ehs::Console::WriteLn(c, 5)
	}

	/* For + Break / Continue */
	UInt_64 sum = 0
	For (UInt_64 i = 0; i < 10; ++i)
	{
		if (i == 3)
			Continue
		if (i == 8)
			Break
		sum = sum + i
	}

	/* Nested if depth */
	if (sum > 0)
	{
		if (sum > 10)
		{
			if (sum > 15)
			{
				Char_8 deep[] = "nested ok"
				ehs::Console::WriteLn(deep, 9)
			}
		}
	}

	/* Expression index */
	Char_8 buf[4]
	buf[0] = 65
	UInt_64 idx = 0
	buf[idx + 1] = 66

	/* Floats */
	Float_64 x = 1.5
	Float_64 y = 2.5
	Float_64 z = x + y

	/* Const locals are immutable after initialization. */
	Const UInt_64 k = 7
	sum = sum + k

	/* Enum constant */
	UInt_64 c = Color::Green
	sum = sum + c

	Char_8 done[] = "dialect ok"
	ehs::Console::WriteLn(done, 10)
	Return 0
}
