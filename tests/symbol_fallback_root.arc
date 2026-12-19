UInt_64 FromTagged()
{
	Return 1
}

UInt_64 FromBaseRoot()
{
	Return 5
}

UInt_8 Main(const Char_8 *args)
{
	if (FromTagged() != 4)
		Return 1
	if (FromBaseRoot() != 5)
		Return 2
	Return 0
}
