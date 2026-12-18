Namespace ehs
{
	Namespace Debug
	{
		// Darwin x86_64: class2 Unix syscalls (0x2000000 | number).
		// ptrace = 26, wait4 = 7, fork = 2, execve = 59, kill = 37
		// PT_ATTACH=10, PT_DETACH=11, PT_CONTINUE=7, PT_STEP=9, PT_READ_D=2, PT_WRITE_D=5

		UInt_64 Ptrace(UInt_64 request, UInt_64 pid, UInt_64 addr, UInt_64 data)
		{
			Return Syscall(536870942, request, pid, addr, data)
		}

		UInt_64 WaitPid(UInt_64 pid, UInt_32 *status, UInt_64 options)
		{
			Return Syscall(536870919, pid, status, options, 0)
		}

		UInt_64 Fork()
		{
			Return Syscall(536870914)
		}

		UInt_64 Execve(Char_8 *path, UInt_64 argv, UInt_64 envp)
		{
			Return Syscall(536870971, path, argv, envp)
		}

		UInt_64 Kill(UInt_64 pid, UInt_64 sig)
		{
			Return Syscall(536870949, pid, sig)
		}

		UInt_64 Attach(UInt_64 pid)
		{
			UInt_64 rc = Ptrace(10, pid, 0, 0)
			if (rc)
				Return rc
			UInt_32 status[1]
			WaitPid(pid, status, 0)
			Return 0
		}

		UInt_64 Detach(UInt_64 pid)
		{
			Return Ptrace(11, pid, 0, 0)
		}

		UInt_64 Cont(UInt_64 pid, UInt_64 signal)
		{
			Return Ptrace(7, pid, 1, signal)
		}

		UInt_64 SingleStep(UInt_64 pid)
		{
			Return Ptrace(9, pid, 1, 0)
		}

		UInt_64 PeekData(UInt_64 pid, UInt_64 addr)
		{
			Return Ptrace(2, pid, addr, 0)
		}

		UInt_64 PokeData(UInt_64 pid, UInt_64 addr, UInt_64 value)
		{
			Return Ptrace(5, pid, addr, value)
		}

		UInt_64 SetBreakpoint(UInt_64 pid, UInt_64 addr)
		{
			UInt_64 word = PeekData(pid, addr)
			PokeData(pid, addr, 204)
			Return word
		}

		UInt_64 ClearBreakpoint(UInt_64 pid, UInt_64 addr, UInt_64 originalWord)
		{
			Return PokeData(pid, addr, originalWord)
		}

		// Word-sized transfer (8 bytes). Higher layers loop for larger regions.
		UInt_64 ReadMemory(UInt_64 pid, UInt_64 localBuf, UInt_64 remoteAddr, UInt_64 size)
		{
			UInt_64 word = PeekData(pid, remoteAddr)
			UInt_64 *dst = (UInt_64 *)localBuf
			*dst = word
			Return 8
		}

		UInt_64 WriteMemory(UInt_64 pid, UInt_64 localBuf, UInt_64 remoteAddr, UInt_64 size)
		{
			UInt_64 *src = (UInt_64 *)localBuf
			PokeData(pid, remoteAddr, *src)
			Return 8
		}
	}
}
