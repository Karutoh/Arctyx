UInt_64 hits = 0
UInt_64 order = 0

Class Box
{
	UInt_64 value

	Box(UInt_64 v)
	{
		this->value = v
	}

	~Box()
	{
		hits = hits + 1
	}
}

Void Mark(UInt_64 n)
{
	hits = hits + 1
	order = order * 10 + n
}

UInt_8 Early(Bool fail)
{
	Defer Mark(1)
	If (fail)
		Return 7
	Mark(2)
	Return 0
}

UInt_8 SkipUntilLater()
{
	If (False)
		Return 1
	Defer Mark(3)
	Return 0
}

UInt_8 Nested()
{
	Defer Mark(1)
	If (True)
	{
		Defer Mark(2)
		Mark(3)
	}
	Mark(4)
	Return 0
}

UInt_8 LoopBreak()
{
	UInt_64 i = 0
	While (i < 3)
	{
		Defer Mark(5)
		i = i + 1
		If (i == 2)
			Break
	}
	Return 0
}

UInt_8 LoopContinue()
{
	UInt_64 i = 0
	While (i < 3)
	{
		i = i + 1
		If (i == 2)
			Continue
		Defer Mark(6)
	}
	Return 0
}

UInt_8 HeapCleanup()
{
	Box *box = New Box(4)
	Defer Del box
	If (box == Null)
		Return 1
	Return 0
}

UInt_8 Main(Const Char_8 *args)
{
	If (Early(True) != 7)
		Return 1
	If (hits != 1)
		Return 2
	If (order != 1)
		Return 3

	hits = 0
	order = 0
	If (Early(False) != 0)
		Return 4
	If (hits != 2)
		Return 5
	If (order != 21)
		Return 6

	hits = 0
	order = 0
	If (SkipUntilLater() != 0)
		Return 7
	If (hits != 1)
		Return 8

	hits = 0
	order = 0
	If (Nested() != 0)
		Return 9
	If (order != 3241)
		Return 10

	hits = 0
	order = 0
	If (LoopBreak() != 0)
		Return 11
	If (hits != 2)
		Return 12

	hits = 0
	order = 0
	If (LoopContinue() != 0)
		Return 13
	If (hits != 2)
		Return 14

	hits = 0
	If (HeapCleanup() != 0)
		Return 15
	If (hits != 1)
		Return 16

	Return 0
}
