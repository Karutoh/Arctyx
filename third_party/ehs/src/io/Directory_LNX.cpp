#include "ehs/io/Directory_LNX.h"
#include "ehs/Log.h"

#include <dirent.h>

namespace ehs
{
	Array<Str_8> Directory::GetAllFiles(const Str_8& dir)
	{
		Array<Str_8> result;

		if (!dir.Size())
		{
			EHS_LOG_INT(LogType::WARN, 1, "The given directory was empty.");
			return result;
		}

		DIR* hdl = opendir(dir);
		if (!hdl)
		{
			EHS_LOG_INT(LogType::ERR, 2, "Failed to open directory, \"" + dir + "\".");
			return result;
		}

		dirent* entry;
		while ((entry = readdir(hdl)))
			if (entry->d_type == DT_REG)
				result.Push(entry->d_name);

		if (closedir(hdl) == -1)
		{
			EHS_LOG_INT(LogType::ERR, 3, "Failed to close directory, \"" + dir + "\".");
			return result;
		}

		EHS_LOG_SUCCESS();

		return result;
	}
}
