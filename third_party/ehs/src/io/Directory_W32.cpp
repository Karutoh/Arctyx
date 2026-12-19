#include "ehs/io/Directory_W32.h"
#include "ehs/UTF.h"
#include "ehs/Log.h"

namespace ehs
{
    Array<Str_8> Directory::GetAllFiles(const Str_8 &dir)
    {
        Array<Str_8> result;

		if (!dir.Size())
		{
			EHS_LOG_INT(LogType::WARN, 1, "The given directory was empty.");
			return result;
		}

        WIN32_FIND_DATAW fData;
        HANDLE hFind = FindFirstFileW(UTF::To_16(dir) + L"\\*", &fData);

        if (hFind == INVALID_HANDLE_VALUE)
        {
			EHS_LOG_INT(LogType::ERR, 2, "Failed to open directory, \"" + dir + "\".");
            return result;
        }

        do
        {
            Str_8 fName = UTF::To_8(fData.cFileName);
            if (fName == "." || fName == "..")
                continue;

            result.Push(fName);
        }
        while (FindNextFileW(hFind, &fData) != 0);

        if (!FindClose(hFind))
        {
			EHS_LOG_INT(LogType::ERR, 3, "Failed to close directory, \"" + dir + "\".");
            return result;
        }

        EHS_LOG_SUCCESS();

        return result;
    }
}
