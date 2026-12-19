Namespace ehs
{
	Namespace Console
	{
		UInt_64 Write(Char_8 *data, UInt_64 size)
		{
			Return Syscall(64, 1, data, size)
		}

		UInt_64 Read(Char_8 *data, UInt_64 size)
		{
			Return Syscall(63, 0, data, size)
		}

		UInt_64 WriteLn(Char_8 *data, UInt_64 size)
		{
			Char_8 nl[] = "\n"
			Syscall(64, 1, data, size)
			Return Syscall(64, 1, nl, 1)
		}
	}
}
