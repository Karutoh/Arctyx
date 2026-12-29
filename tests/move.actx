Class Buf
{
	UInt_64 len

	Buf(UInt_64 n)
	{
		this->len = n
	}

	Buf(Mv Buf &src)
	{
		this->len = src.len
		src.len = 0
	}

	Void =(Mv Buf &src)
	{
		this->len = src.len
		src.len = 0
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Buf a(3)
	Buf b(Mv a)
	If (b.len != 3)
		Return 1
	If (a.len != 0)
		Return 2

	Buf c(7)
	b = Mv c
	If (b.len != 7)
		Return 3
	If (c.len != 0)
		Return 4

	Return 0
}
