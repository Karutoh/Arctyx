Enum Color
{
	Red
	Green = 5
	Blue
}

UInt_8 Pick(UInt_64 n)
{
	Switch (n)
	{
		Case 1:
			Return 10
		Case 2:
			Return 20
		Default:
			Return 30
	}
	Return 40
}

UInt_8 Fall(UInt_64 n)
{
	UInt_64 hits = 0
	Switch (n)
	{
		Case 1:
			hits = hits + 1
		Case 2:
			hits = hits + 10
			Break
		Case 3:
			hits = hits + 100
			Break
		Default:
			hits = 7
	}
	Return hits
}

UInt_8 ColorPick(UInt_64 c)
{
	Switch (c)
	{
		Case Color::Red:
			Return 1
		Case Color::Green:
			Return 2
		Case Color::Blue:
			Return 3
		Default:
			Return 9
	}
	Return 8
}

UInt_8 CharPick(UInt_64 ch)
{
	Switch (ch)
	{
		Case 'A':
			Return 1
		Case 'B':
			Return 2
		Default:
			Return 0
	}
	Return 3
}

UInt_8 LoopSwitch()
{
	UInt_64 i = 0
	UInt_64 hits = 0
	While (i < 3)
	{
		i = i + 1
		Switch (i)
		{
			Case 2:
				Break
			Default:
				hits = hits + 1
		}
		If (i == 2)
			Continue
		hits = hits + 10
	}
	Return hits
}

UInt_8 Main(Const Char_8 *args)
{
	If (Pick(1) != 10)
		Return 1
	If (Pick(2) != 20)
		Return 2
	If (Pick(9) != 30)
		Return 3

	If (Fall(1) != 11)
		Return 4
	If (Fall(2) != 10)
		Return 5
	If (Fall(3) != 100)
		Return 6
	If (Fall(8) != 7)
		Return 7

	If (ColorPick(Color::Red) != 1)
		Return 8
	If (ColorPick(Color::Green) != 2)
		Return 9
	If (ColorPick(Color::Blue) != 3)
		Return 10
	If (ColorPick(4) != 9)
		Return 11

	If (CharPick(65) != 1)
		Return 12
	If (CharPick(66) != 2)
		Return 13
	If (CharPick(67) != 0)
		Return 14

	If (LoopSwitch() != 22)
		Return 15

	Return 0
}
