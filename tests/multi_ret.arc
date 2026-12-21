#include "../std/Console.arc"

UInt_64, UInt_64 Pair(UInt_64 a, UInt_64 b)
{
	Return a, b
}

UInt_64, Bool Peekish(UInt_64 v)
{
	if (v == 0)
		Return 0, False
	Return v, True
}

Float_64, UInt_64 Mixed(Float_64 x, UInt_64 n)
{
	Return x, n
}

UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64 Ten()
{
	Return 1, 2, 3, 4, 5, 6, 7, 8, 9, 10
}

UInt_64, UInt_64 Forward(UInt_64 a, UInt_64 b)
{
	Return Pair(a, b)
}

UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64, UInt_64 TenPlus(UInt_64 base)
{
	Return base + 1, base + 2, base + 3, base + 4, base + 5, base + 6, base + 7, base + 8, base + 9, base + 10
}

UInt_8 Main(const Char_8 *args)
{
	UInt_64 x, y = Pair(10, 20)
	if (x != 10)
		Return 1
	if (y != 20)
		Return 2

	UInt_64 a = 0
	UInt_64 b = 0
	a, b = Pair(3, 4)
	if (a != 3)
		Return 3
	if (b != 4)
		Return 4

	UInt_64 word, Bool ok = Peekish(7)
	if (ok == False)
		Return 5
	if (word != 7)
		Return 6

	UInt_64 z, Bool bad = Peekish(0)
	if (bad == True)
		Return 7
	if (z != 0)
		Return 8

	Float_64 f, UInt_64 n = Mixed(1.5, 9)
	if (f != 1.5)
		Return 9
	if (n != 9)
		Return 10

	UInt_64 r1, r2, r3, r4, r5, r6, r7, r8, r9, r10 = Ten()
	if (r1 != 1)
		Return 11
	if (r9 != 9)
		Return 12
	if (r10 != 10)
		Return 13

	UInt_64 p, q = Forward(8, 9)
	if (p != 8)
		Return 14
	if (q != 9)
		Return 15

	UInt_64 first = Pair(11, 12)
	if (first != 11)
		Return 16

	UInt_64 p1, p2, p3, p4, p5, p6, p7, p8, p9, p10 = TenPlus(20)
	if (p1 != 21)
		Return 17
	if (p10 != 30)
		Return 18

	Char_8 done[] = "multiret ok"
	ehs::Console::WriteLn(done, 11)
	Return 0
}
