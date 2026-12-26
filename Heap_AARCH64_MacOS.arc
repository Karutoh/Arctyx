Extern "/usr/lib/libSystem.B.dylib" UInt_64 mmap(UInt_64 addr, UInt_64 size, UInt_64 protect, UInt_64 flags, UInt_64 fd, UInt_64 offset)

Namespace ehs
{
	Namespace Heap
	{
		// mmap(NULL, size, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON, -1, 0)
		UInt_64 OperatorNew(UInt_64 size)
		{
			UInt_64 none = 0
			none = none - 1
			UInt_64 pages = size + 16383
			pages = pages / 16384
			pages = pages * 16384
			Return mmap(0, pages, 3, 4098, none, 0)
		}

		Void OperatorDelete(UInt_64 ptr)
		{
			Return
		}

		Void OperatorDeleteArray(UInt_64 ptr)
		{
			Return
		}
	}
}
