Float_64 g64 = 1.5
Float_32 g32 = 2.5
Float_64 gneg = -1.5

Float_64 Add64(Float_64 a, Float_64 b)
{
	Return a + b
}

Float_32 Add32(Float_32 a, Float_32 b)
{
	Return a + b
}

UInt_8 Main(const Char_8 *args)
{
	Float_64 a = 1.5
	Float_64 b = 2.5
	if (a + b != 4.0)
		Return 1

	Float_64 d = 4
	if (d != 4.0)
		Return 2

	UInt_64 n = 4
	Float_64 e = n
	if (e != 4.0)
		Return 3

	Float_64 f = -1.5
	if (f >= 0.0)
		Return 4

	Float_32 x = 1.5
	Float_32 y = 2.5
	if (x + y != 4.0)
		Return 5

	Float_32 xi = 4
	if (xi != 4.0)
		Return 6

	if (Add64(1.5, 2.5) != 4.0)
		Return 7
	if (Add32(1.5, 2.5) != 4.0)
		Return 8

	if (g64 != 1.5)
		Return 9
	g64 = g64 + 2.5
	if (g64 != 4.0)
		Return 10
	if (g32 != 2.5)
		Return 11
	if (gneg >= 0.0)
		Return 12

	UInt_64 u = (UInt_64)3.9
	if (u != 3)
		Return 13

	Float_64 w = 1.0
	++w
	if (w != 2.0)
		Return 14

	SInt_32 sn = 0 - 3
	Float_64 sf = sn
	if (sf != 0.0 - 3.0)
		Return 15

	Float_64 px = 3.9
	Float_64 *p = &px
	if (*p != 3.9)
		Return 16

	Return 0
}
