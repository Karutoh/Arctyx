Class Buf
{
	UInt_64 len

	Buf(UInt_64 n)
	{
		this->len = n
	}

	Buf(Move Buf *src)
	{
		this->len = src->len
		src->len = 0
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Buf a(3)
	Buf b = a
	Return 0
}
