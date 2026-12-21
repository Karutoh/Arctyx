Namespace ehs
{
	Namespace Heap
	{
		// mmap/munmap heap. Each block stores its mapped length in a 16-byte header.
		UInt_64 OperatorNew(UInt_64 size)
		{
			UInt_64 none = 0
			none = none - 1
			UInt_64 bytes = size + 16
			UInt_64 pages = bytes + 4095
			pages = pages / 4096
			pages = pages * 4096
			UInt_64 raw = Syscall(222, 0, pages, 3, 34, none, 0)
			if (raw > 18446744073709547520)
			{
				Return 0
			}
			UInt_64 *hdr = (UInt_64 *)raw
			*hdr = pages
			Return raw + 16
		}

		Void Release(UInt_64 ptr)
		{
			if (ptr == 0)
			{
				Return
			}
			UInt_64 raw = ptr - 16
			UInt_64 *hdr = (UInt_64 *)raw
			UInt_64 pages = *hdr
			Syscall(215, raw, pages)
			Return
		}

		Void OperatorDelete(UInt_64 ptr)
		{
			Release(ptr)
			Return
		}

		Void OperatorDeleteArray(UInt_64 ptr)
		{
			Release(ptr)
			Return
		}
	}
}
