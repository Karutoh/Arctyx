Namespace ehs
{
	Namespace Console
	{
		// Darwin x86_64: class2 Unix syscalls (0x2000000 | number).
		UInt_64 Write(Char_8 *data, UInt_64 size)
		{
			Return Syscall(536870916, 1, data, size)
		}

		UInt_64 Read(Char_8 *data, UInt_64 size)
		{
			Return Syscall(536870915, 0, data, size)
		}

		UInt_64 WriteLn(Char_8 *data, UInt_64 size)
		{
			Syscall(536870916, 1, data, size)
			Return Syscall(536870916, 1, "\n", 1)
		}
	}
}
