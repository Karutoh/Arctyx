Bool Invert(Bool flag)
{
	Return !flag
}

UInt_8 Main(Const Char_8 *args)
{
	If (!False != True)
		Return 1
	If (!True != False)
		Return 2
	If (!0 != True)
		Return 3
	If (!1 != False)
		Return 4

	UInt_64 n = 0
	If (!n != True)
		Return 5
	n = 9
	If (!n != False)
		Return 6

	If (Invert(False) != True)
		Return 7
	If (Invert(True) != False)
		Return 8

	If (!False == False)
		Return 9
	If (!(1 == 0) != True)
		Return 10

	UInt_64 *p = Null
	If (!p != True)
		Return 11

	p = New UInt_64
	*p = 3
	If (!p != False)
		Return 12
	Del p

	If (!!True != True)
		Return 13

	Return 0
}
