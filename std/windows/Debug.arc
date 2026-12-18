Extern "kernel32.dll" UInt_32 DebugActiveProcess(UInt_32 pid)
Extern "kernel32.dll" UInt_32 DebugActiveProcessStop(UInt_32 pid)
Extern "kernel32.dll" UInt_32 WaitForDebugEvent(UInt_64 event, UInt_32 milliseconds)
Extern "kernel32.dll" UInt_32 ContinueDebugEvent(UInt_32 pid, UInt_32 tid, UInt_32 status)
Extern "kernel32.dll" UInt_32 ReadProcessMemory(UInt_64 process, UInt_64 address, UInt_64 buffer, UInt_64 size, UInt_64 *read)
Extern "kernel32.dll" UInt_32 WriteProcessMemory(UInt_64 process, UInt_64 address, UInt_64 buffer, UInt_64 size, UInt_64 *written)
Extern "kernel32.dll" UInt_64 OpenProcess(UInt_32 access, UInt_32 inherit, UInt_32 pid)
Extern "kernel32.dll" UInt_32 CloseHandle(UInt_64 handle)
Extern "kernel32.dll" UInt_32 GetThreadContext(UInt_64 thread, UInt_64 context)
Extern "kernel32.dll" UInt_32 SetThreadContext(UInt_64 thread, UInt_64 context)
Extern "kernel32.dll" UInt_64 OpenThread(UInt_32 access, UInt_32 inherit, UInt_32 tid)
Extern "kernel32.dll" UInt_32 FlushInstructionCache(UInt_64 process, UInt_64 address, UInt_64 size)

Namespace ehs
{
	Namespace Debug
	{
		// access: PROCESS_ALL_ACCESS ≈ 0x1F0FFF; DEBUG_ONLY_THIS_PROCESS = 2 in CreateProcess flags.
		UInt_64 Attach(UInt_64 pid)
		{
			UInt_32 ok = DebugActiveProcess(pid)
			if (ok)
				Return 0
			Return 1
		}

		UInt_64 Detach(UInt_64 pid)
		{
			UInt_32 ok = DebugActiveProcessStop(pid)
			if (ok)
				Return 0
			Return 1
		}

		// event points to DEBUG_EVENT (at least 96 bytes on x64).
		UInt_64 WaitEvent(UInt_64 event, UInt_32 timeoutMs)
		{
			UInt_32 ok = WaitForDebugEvent(event, timeoutMs)
			if (ok)
				Return 0
			Return 1
		}

		// status: DBG_CONTINUE = 0x00010002
		UInt_64 Cont(UInt_64 pid, UInt_64 tid, UInt_64 status)
		{
			UInt_32 ok = ContinueDebugEvent(pid, tid, status)
			if (ok)
				Return 0
			Return 1
		}

		UInt_64 ReadMemory(UInt_64 process, UInt_64 localBuf, UInt_64 remoteAddr, UInt_64 size)
		{
			UInt_64 read[1]
			read[0] = 0
			UInt_32 ok = ReadProcessMemory(process, remoteAddr, localBuf, size, read)
			if (ok)
				Return read[0]
			Return 0
		}

		UInt_64 WriteMemory(UInt_64 process, UInt_64 localBuf, UInt_64 remoteAddr, UInt_64 size)
		{
			UInt_64 written[1]
			written[0] = 0
			UInt_32 ok = WriteProcessMemory(process, remoteAddr, localBuf, size, written)
			if (ok)
			{
				FlushInstructionCache(process, remoteAddr, size)
				Return written[0]
			}
			Return 0
		}

		UInt_64 Open(UInt_64 pid)
		{
			Return OpenProcess(2035711, 0, pid)
		}

		UInt_64 Close(UInt_64 handle)
		{
			UInt_32 ok = CloseHandle(handle)
			if (ok)
				Return 0
			Return 1
		}

		UInt_64 GetRegisters(UInt_64 thread, UInt_64 context)
		{
			UInt_32 ok = GetThreadContext(thread, context)
			if (ok)
				Return 0
			Return 1
		}

		UInt_64 SetRegisters(UInt_64 thread, UInt_64 context)
		{
			UInt_32 ok = SetThreadContext(thread, context)
			if (ok)
				Return 0
			Return 1
		}

		UInt_64 OpenThr(UInt_64 tid)
		{
			Return OpenThread(2097151, 0, tid)
		}
	}
}
