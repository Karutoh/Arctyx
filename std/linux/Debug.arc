Extern "libc.so.6" UInt_64 malloc(UInt_64 size)
Extern "libc.so.6" Void free(UInt_64 ptr)
/* Glibc wrapper: PEEK* returns the word in the return value; other requests
   return 0 on success. Prefer this over raw SYS_ptrace for PEEK/POKE — the
   raw data-pointer ABI was failing to plant INT3s from Studio. */
Extern "libc.so.6" UInt_64 ptrace(UInt_64 request, UInt_64 pid, UInt_64 addr, UInt_64 data)

Namespace ehs
{
	Namespace Debug
	{
		// ptrace request codes (x86_64 Linux)
		// 0 TRACEME, 1 PEEKTEXT, 2 PEEKDATA, 4 POKETEXT, 5 POKEDATA
		// 7 CONT, 9 SINGLESTEP, 12 GETREGS, 13 SETREGS, 16 ATTACH, 17 DETACH
		// Note: at the raw syscall ABI, PEEKTEXT/PEEKDATA/PEEKUSER write the
		// peeked word through the `data` pointer and return 0/-errno. Glibc's
		// ptrace() wrapper returns the word instead — we must match the kernel.

		UInt_64 Ptrace(UInt_64 request, UInt_64 pid, UInt_64 addr, UInt_64 data)
		{
			Return Syscall(101, request, pid, addr, data)
		}

		/* Glibc ptrace — use for PEEK/POKE. */
		UInt_64 PtraceLibc(UInt_64 request, UInt_64 pid, UInt_64 addr, UInt_64 data)
		{
			Return ptrace(request, pid, addr, data)
		}

		/* statusAddr: raw pointer to an int/u32/u64 slot (heap — stack locals are unreliable). */
		UInt_64 WaitPid(UInt_64 pid, UInt_64 statusAddr, UInt_64 options)
		{
			Return Syscall(61, pid, statusAddr, options, 0)
		}

		UInt_64 Fork()
		{
			Return Syscall(57)
		}

		UInt_64 Execve(Char_8 *path, UInt_64 argv, UInt_64 envp)
		{
			Return Syscall(59, path, argv, envp)
		}

		UInt_64 Kill(UInt_64 pid, UInt_64 sig)
		{
			Return Syscall(62, pid, sig)
		}

		UInt_64 Attach(UInt_64 pid)
		{
			UInt_64 rc = Ptrace(16, pid, 0, 0)
			if (rc)
				Return rc
			/* status unused — NULL is valid for wait4. */
			WaitPid(pid, 0, 0)
			Return 0
		}

		UInt_64 Detach(UInt_64 pid)
		{
			Return Ptrace(17, pid, 0, 0)
		}

		UInt_64 Cont(UInt_64 pid, UInt_64 signal)
		{
			Return Ptrace(7, pid, 0, signal)
		}

		UInt_64 SingleStep(UInt_64 pid)
		{
			Return Ptrace(9, pid, 0, 0)
		}

		/* PEEKDATA via raw syscall: kernel writes the full unsigned long into
		   *data. Glibc's return-value ABI was truncated to 32 bits through
		   Arctyx Extern, so INT3 plant/restore zeroed the next instructions
		   and the debuggee SIGSEGV'd right after the breakpoint. */
		UInt_64 PeekDataOk(UInt_64 pid, UInt_64 addr, UInt_64 okOut)
		{
			if (okOut != 0)
			{
				UInt_64 *ok = (UInt_64 *)okOut
				ok[0] = 0
			}
			UInt_64 wordBuf = malloc(8)
			if (wordBuf == 0)
				Return 0
			UInt_64 *wp = (UInt_64 *)wordBuf
			wp[0] = 0
			UInt_64 rc = Ptrace(2, pid, addr, wordBuf)
			UInt_64 got = wp[0]
			free(wordBuf)
			if (rc != 0)
				Return 0
			if (okOut != 0)
			{
				UInt_64 *ok2 = (UInt_64 *)okOut
				ok2[0] = 1
			}
			Return got
		}

		UInt_64 PeekData(UInt_64 pid, UInt_64 addr)
		{
			UInt_64 okBuf = malloc(8)
			if (okBuf == 0)
				Return 0
			UInt_64 *ok = (UInt_64 *)okBuf
			ok[0] = 0
			UInt_64 word = PeekDataOk(pid, addr, okBuf)
			UInt_64 fine = ok[0]
			free(okBuf)
			if (fine == 0)
				Return 0
			Return word
		}

		UInt_64 PokeData(UInt_64 pid, UInt_64 addr, UInt_64 value)
		{
			/* Raw POKE: data is the value (full 64-bit word). */
			UInt_64 rc = Ptrace(5, pid, addr, value)
			if (rc != 0)
				Return 1
			Return 0
		}

		UInt_64 ReadMemory(UInt_64 pid, UInt_64 localBuf, UInt_64 remoteAddr, UInt_64 size)
		{
			UInt_64 localIov = malloc(16)
			UInt_64 remoteIov = malloc(16)
			if (localIov == 0)
				Return 18446744073709551615
			if (remoteIov == 0)
			{
				free(localIov)
				Return 18446744073709551615
			}
			UInt_64 *l = (UInt_64 *)localIov
			UInt_64 *r = (UInt_64 *)remoteIov
			l[0] = localBuf
			l[1] = size
			r[0] = remoteAddr
			r[1] = size
			UInt_64 rc = Syscall(310, pid, localIov, 1, remoteIov, 1, 0)
			free(localIov)
			free(remoteIov)
			Return rc
		}

		UInt_64 WriteMemory(UInt_64 pid, UInt_64 localBuf, UInt_64 remoteAddr, UInt_64 size)
		{
			UInt_64 localIov = malloc(16)
			UInt_64 remoteIov = malloc(16)
			if (localIov == 0)
				Return 18446744073709551615
			if (remoteIov == 0)
			{
				free(localIov)
				Return 18446744073709551615
			}
			UInt_64 *l = (UInt_64 *)localIov
			UInt_64 *r = (UInt_64 *)remoteIov
			l[0] = localBuf
			l[1] = size
			r[0] = remoteAddr
			r[1] = size
			UInt_64 rc = Syscall(311, pid, localIov, 1, remoteIov, 1, 0)
			free(localIov)
			free(remoteIov)
			Return rc
		}

		// Soft breakpoint helpers: caller peeks the word, then pokes 0xCC in the low byte.
		// SetBreakpoint returns the original machine word at addr (use with ClearBreakpoint).
		UInt_64 SetBreakpoint(UInt_64 pid, UInt_64 addr)
		{
			UInt_64 word = PeekData(pid, addr)
			/* Avoid (word/256)*256 — Arctyx emits 32-bit imul and truncates. */
			UInt_64 patched = word - (word & 255)
			patched = patched + 204
			PokeData(pid, addr, patched)
			Return word
		}

		UInt_64 ClearBreakpoint(UInt_64 pid, UInt_64 addr, UInt_64 originalWord)
		{
			Return PokeData(pid, addr, originalWord)
		}

		// regs must point to a buffer at least 216 bytes (struct user_regs_struct).
		UInt_64 GetRegisters(UInt_64 pid, UInt_64 regs)
		{
			Return Ptrace(12, pid, 0, regs)
		}

		UInt_64 SetRegisters(UInt_64 pid, UInt_64 regs)
		{
			Return Ptrace(13, pid, 0, regs)
		}
	}
}
