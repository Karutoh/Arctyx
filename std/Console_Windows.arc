Extern "kernel32.dll" UInt_32 AttachConsole(UInt_32 processId)
Extern "kernel32.dll" UInt_32 AllocConsole()
Extern "kernel32.dll" UInt_32 GetLastError()
Extern "kernel32.dll" UInt_64 GetModuleHandleA(Char_8 *name)
Extern "kernel32.dll" UInt_64 GetStdHandle(UInt_32 nStdHandle)
Extern "kernel32.dll" UInt_32 GetConsoleMode(UInt_64 handle, UInt_32 *mode)
Extern "kernel32.dll" UInt_32 GetFileType(UInt_64 handle)
Extern "kernel32.dll" UInt_64 CreateFileA(Char_8 *name, UInt_32 access, UInt_32 share, UInt_64 security, UInt_32 disposition, UInt_32 flags, UInt_64 templateFile)
Extern "kernel32.dll" UInt_32 WriteConsoleA(UInt_64 handle, Char_8 *buffer, UInt_32 length, UInt_8 *written, UInt_64 reserved)
Extern "kernel32.dll" UInt_32 WriteFile(UInt_64 handle, Char_8 *buffer, UInt_32 length, UInt_8 *written, UInt_64 overlapped)
Extern "kernel32.dll" UInt_32 ReadFile(UInt_64 handle, Char_8 *buffer, UInt_32 length, UInt_8 *read, UInt_64 overlapped)

Namespace ehs
{
	Namespace Console
	{
		UInt_64 g_ready = 0
		UInt_64 g_out = 0
		UInt_64 g_in = 0
		UInt_64 g_console = 0

		UInt_64 HandleOk(UInt_64 handle)
		{
			if (handle == 0)
				Return 0
			if (handle == 18446744073709551615)
				Return 0
			if (handle == 4294967295)
				Return 0
			Return 1
		}

		UInt_64 Redirected(UInt_64 handle)
		{
			UInt_32 kind = 0
			if (HandleOk(handle) == 0)
				Return 0
			kind = GetFileType(handle)
			if (kind == 1)
				Return 1
			if (kind == 3)
				Return 1
			Return 0
		}

		UInt_64 ConsoleHandle(UInt_64 handle)
		{
			UInt_32 mode = 0
			UInt_32 ok = 0
			if (HandleOk(handle) == 0)
				Return 0
			ok = GetConsoleMode(handle, &mode)
			if (ok != 0)
				Return 1
			Return 0
		}

		/* PE32+ GUI subsystem. Those images must not allocate a console. */
		UInt_64 GuiImage()
		{
			UInt_64 base = GetModuleHandleA(0)
			if (base == 0)
				Return 0
			UInt_32 *dos = (UInt_32 *)base
			UInt_64 lfanew = dos[15]
			lfanew = lfanew & 4294967295
			UInt_64 pe = base + lfanew
			UInt_16 *opt = (UInt_16 *)(pe + 24)
			UInt_64 magic = opt[0]
			if (magic != 523)
				Return 0
			UInt_64 sub = opt[34]
			if (sub == 2)
				Return 1
			Return 0
		}

		UInt_64 OpenConOut()
		{
			Char_8 name[] = "CONOUT$"
			Return CreateFileA(name, 3221225472, 3, 0, 3, 0, 0)
		}

		UInt_64 OpenConIn()
		{
			Char_8 name[] = "CONIN$"
			Return CreateFileA(name, 3221225472, 3, 0, 3, 0, 0)
		}

		Void Attach()
		{
			UInt_32 mode = 0
			UInt_32 err = 0
			UInt_32 attached = 0
			UInt_32 allocated = 0
			UInt_32 modeOk = 0
			UInt_64 outh = 0
			UInt_64 inh = 0
			if (g_ready != 0)
				Return
			g_ready = 1

			outh = GetStdHandle(4294967285)
			inh = GetStdHandle(4294967286)
			if (Redirected(outh) != 0)
			{
				g_out = outh
				g_console = 0
			}
			elif (ConsoleHandle(outh) != 0)
			{
				g_out = outh
				g_console = 1
			}
			if (Redirected(inh) != 0)
				g_in = inh
			elif (ConsoleHandle(inh) != 0)
				g_in = inh
			if (g_out != 0)
			{
				if (g_in != 0)
					Return
			}

			attached = AttachConsole(4294967295)
			if (attached == 0)
			{
				err = GetLastError()
				if (err != 5)
				{
					if (GuiImage() == 0)
					{
						allocated = AllocConsole()
						if (allocated == 0)
							err = GetLastError()
					}
				}
			}

			if (g_out == 0)
			{
				g_out = OpenConOut()
				if (HandleOk(g_out) == 0)
					g_out = GetStdHandle(4294967285)
			}
			if (g_in == 0)
			{
				g_in = OpenConIn()
				if (HandleOk(g_in) == 0)
					g_in = GetStdHandle(4294967286)
			}

			mode = 0
			modeOk = GetConsoleMode(g_out, &mode)
			if (modeOk != 0)
				g_console = 1
			else
				g_console = 0
			Return
		}

		UInt_64 Write(Char_8 *data, UInt_64 size)
		{
			UInt_8 written[4]
			UInt_32 ok = 0
			Attach()
			if (HandleOk(g_out) == 0)
				Return 0
			written[0] = 0
			written[1] = 0
			written[2] = 0
			written[3] = 0
			if (g_console != 0)
				ok = WriteConsoleA(g_out, data, size, written, 0)
			else
				ok = WriteFile(g_out, data, size, written, 0)
			if (ok)
				Return size
			Return 0
		}

		UInt_64 Read(Char_8 *data, UInt_64 size)
		{
			UInt_8 got[4]
			UInt_32 ok = 0
			Attach()
			if (HandleOk(g_in) == 0)
				Return 0
			got[0] = 0
			got[1] = 0
			got[2] = 0
			got[3] = 0
			ok = ReadFile(g_in, data, size, got, 0)
			if (ok)
				Return size
			Return 0
		}

		UInt_64 WriteLn(Char_8 *data, UInt_64 size)
		{
			Write(data, size)
			Char_8 nl[2]
			nl[0] = 10
			Return Write(nl, 1)
		}
	}
}
