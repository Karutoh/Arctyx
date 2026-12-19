Namespace ehs
{
	Namespace Console
	{
		// Darwin AArch64: BSD syscall numbers in x16, svc #0x80.
		UInt_64 Write(Char_8 *data, UInt_64 size)
		{
			Return Syscall(4, 1, data, size)
		}

		UInt_64 Read(Char_8 *data, UInt_64 size)
		{
			Return Syscall(3, 0, data, size)
		}

		UInt_64 WriteLn(Char_8 *data, UInt_64 size)
		{
			Syscall(4, 1, data, size)
			Return Syscall(4, 1, "\n", 1)
		}
	}
}
