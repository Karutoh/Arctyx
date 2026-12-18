Namespace ehs
{
	Namespace Heap
	{
		// Default bump allocator via brk(2). Replace with --heap <file> for a custom heap.
		UInt_64 OperatorNew(UInt_64 size)
		{
			UInt_64 cur = Syscall(12, 0)
			UInt_64 next = 0
			next = cur + size
			Syscall(12, next)
			Return cur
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
