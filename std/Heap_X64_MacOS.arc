Namespace ehs
{
	Namespace Heap
	{
		// mmap(NULL, size, PROT_READ|PROT_WRITE, MAP_PRIVATE|MAP_ANON, -1, 0)
		UInt_64 OperatorNew(UInt_64 size)
		{
			UInt_64 none = 0
			none = none - 1
			UInt_64 pages = size + 4095
			pages = pages / 4096
			pages = pages * 4096
			Return Syscall(536871109, 0, pages, 3, 4098, none, 0)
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
