#include "ehs/io/Console.h"
#include "ehs/Log.h"
#include "ehs/io/File.h"

#if defined(EHS_OS_WINDOWS)
    #include "ehs/UTF.h"
#elif defined(EHS_OS_MACOS)
    #include <crt_externs.h>
    #include <fcntl.h>
    #include <unistd.h>
    #include <cerrno>
#elif defined(EHS_OS_LINUX)
    #include <fcntl.h>
    #include <unistd.h>
    #include <cerrno>
#endif

namespace ehs
{
    ConsoleHdl Console::hdlOut = 0;

    #if defined(EHS_OS_WINDOWS)
        bool Console::isConsole = true;
    #endif

    void Console::Attach()
    {
		#if defined(EHS_OS_WINDOWS)
			if (!AttachConsole(ATTACH_PARENT_PROCESS))
			{
				DWORD code = GetLastError();
				if (code == ERROR_INVALID_HANDLE)
					return;
			}

			hdlOut = GetStdHandle(STD_OUTPUT_HANDLE);

			DWORD mode = 0;

			if (!GetConsoleMode(hdlOut, &mode))
			{
				if (GetLastError() == ERROR_INVALID_HANDLE)
					isConsole = false;
			}
			else
			{
				isConsole = true;
			}
		#elif defined(EHS_OS_LINUX)
			// Opening /dev/stdout again would write a redirected log from its own position.
			hdlOut = STDOUT_FILENO;
		#endif
    }

    void Console::Write_8(const Str_8& str, const bool newLine)
    {
        #if defined(EHS_OS_WINDOWS)
            if (isConsole)
            {
                Str_16 r = UTF::To_16(str);
                if (newLine)
                    r += L"\r\n";

                DWORD offset = 0;

                do
                {
                    DWORD written = 0;
                    if (!WriteConsoleW(hdlOut, &r[offset], (DWORD)r.Size() - offset, &written, nullptr))
                    {
                        EHS_LOG_INT(LogType::ERR, 0, "Failed with error #" + Str_8::FromNum(GetLastError()) + ".");
                        return;
                    }

                    offset += written;
                }
                while (offset < r.Size());
            }
            else
            {
                Str_8 r = str;
                if (newLine)
                    r += "\r\n";

                DWORD offset = 0;

                do
                {
                    DWORD written = 0;
                    if (!WriteFile(hdlOut, &r[offset], (DWORD)r.Size() - offset, &written, nullptr))
                    {
                        EHS_LOG_INT(LogType::ERR, 0, "Failed with error #" + Str_8::FromNum(GetLastError()) + ".");
                        return;
                    }

					offset += written;
                }
                while (offset < r.Size());
            }
        #elif defined(EHS_OS_LINUX)
            Str_8 result = str;
            if (newLine)
                result += "\n";

            UInt_64 offset = 0;
            do {
                ssize_t written = write(hdlOut, &result[offset], result.Size() - offset);
                if (written == -1)
                {
                    if (errno == EINTR)
                        continue;

                    EHS_LOG_INT(LogType::ERR, 0, "Failed to write to console with error #" + Str_8::FromNum(errno) + ".");
                    return;
                }
                offset += written;
            }
            while (offset < result.Size());
        #endif
    }

    Vector<Str_8> Console::GetArgs_8(const UInt_64 bufferSize)
    {
        #if defined(EHS_OS_WINDOWS)
            return UTF::To_8(GetCommandLineW()).ParseArgs();
        #elif defined(EHS_OS_MACOS)
			int argc = *_NSGetArgc();
			char** argv = *_NSGetArgv();
			Vector<Str_8> args;

			for (int i = 0; i < argc; ++i)
				args.Push(Str_8(argv[i]));

			return args;
        #elif defined(EHS_OS_LINUX)
			File cmdFile("/proc/self/cmdline", Mode::READ, Disposition::OPEN);
			Array<Byte> data = cmdFile.ReadArray(bufferSize);
			cmdFile.Release();

			Vector<Str_8> args;

			UInt_64 o = 0;
			for (UInt_64 i = 0; i < data.Size() - 1; i += sizeof(Char_8))
			{
				if (data[i] != '\0')
					continue;

				args.Push(Str_8((Char_8*)&data[o], i - o));
				o = i + sizeof(Char_8);
			}

			if (o < data.Size())
				args.Push(Str_8((Char_8*)&data[o], data.Size() - o - 1));

			return args;
        #else
            return {};
        #endif
    }
}
