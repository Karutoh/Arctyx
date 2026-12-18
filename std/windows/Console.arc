Extern "kernel32.dll" UInt_64 GetStdHandle(UInt_32 nStdHandle)
Extern "kernel32.dll" UInt_32 WriteFile(UInt_64 handle, Char_8 *buffer, UInt_32 length, UInt_8 *written, UInt_64 overlapped)
Extern "kernel32.dll" UInt_32 ReadFile(UInt_64 handle, Char_8 *buffer, UInt_32 length, UInt_8 *read, UInt_64 overlapped)

Namespace ehs
{
	Namespace Console
	{
		UInt_64 Write(Char_8 *data, UInt_64 size)
		{
			UInt_64 handle = GetStdHandle(4294967285)
			UInt_8 written[4]
			UInt_32 ok = WriteFile(handle, data, size, written, 0)
			if (ok)
				Return size
			Return 0
		}

		UInt_64 Read(Char_8 *data, UInt_64 size)
		{
			UInt_64 handle = GetStdHandle(4294967286)
			UInt_8 read[4]
			UInt_32 ok = ReadFile(handle, data, size, read, 0)
			if (ok)
				Return size
			Return 0
		}

		UInt_64 WriteLn(Char_8 *data, UInt_64 size)
		{
			Write(data, size)
			Char_8 nl[2]
			nl[0] = 10
			Return Write(nl, 1)
		}
	}
}
