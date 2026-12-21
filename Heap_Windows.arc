Extern "kernel32.dll" UInt_64 VirtualAlloc(UInt_64 address, UInt_64 size, UInt_32 type, UInt_32 protect)
Extern "kernel32.dll" UInt_32 VirtualFree(UInt_64 address, UInt_64 size, UInt_32 type)

Namespace ehs
{
	Namespace Heap
	{
		// MEM_COMMIT|MEM_RESERVE = 0x3000, PAGE_READWRITE = 0x04, MEM_RELEASE = 0x8000
		UInt_64 OperatorNew(UInt_64 size)
		{
			Return VirtualAlloc(0, size, 12288, 4)
		}

		Void OperatorDelete(UInt_64 ptr)
		{
			VirtualFree(ptr, 0, 32768)
			Return
		}

		Void OperatorDeleteArray(UInt_64 ptr)
		{
			VirtualFree(ptr, 0, 32768)
			Return
		}
	}
}
