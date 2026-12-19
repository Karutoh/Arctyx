Extern "/usr/lib/libSystem.B.dylib" UInt_64 write(UInt_64 fd, Char_8 *data, UInt_64 size)
Extern "/usr/lib/libSystem.B.dylib" UInt_64 read(UInt_64 fd, Char_8 *data, UInt_64 size)

Namespace ehs
{
	Namespace Console
	{
		UInt_64 Write(Char_8 *data, UInt_64 size)
		{
			Return write(1, data, size)
		}

		UInt_64 Read(Char_8 *data, UInt_64 size)
		{
			Return read(0, data, size)
		}

		UInt_64 WriteLn(Char_8 *data, UInt_64 size)
		{
			write(1, data, size)
			Char_8 nl[2]
			nl[0] = 10
			Return write(1, nl, 1)
		}
	}
}
