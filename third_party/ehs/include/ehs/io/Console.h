#pragma once

#include "ehs/Str.h"
#include "ehs/Vector.h"

namespace ehs
{
    #if defined(EHS_OS_WINDOWS)
        typedef void* ConsoleHdl;
    #elif defined(EHS_OS_LINUX)
        typedef int ConsoleHdl;
    #endif

	class EHS_LIB_IO Console
	{
	private:
		static ConsoleHdl hdlOut;

        #if defined(EHS_OS_WINDOWS)
            static bool isConsole;
        #endif

	public:
        static void Attach();

		static void Write_8(const Str_8& str, const bool newLine = true);

        static Vector<Str_8> GetArgs_8(const UInt_64 bufferSize = 1024);
	};
}
