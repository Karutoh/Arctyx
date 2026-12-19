#include "ehs/EHS.h"
#include "ehs/Log.h"
#include "ehs/io/Console.h"

namespace ehs
{
    constexpr Char_8 acronym_8[] = "EHS";

	Str_8 appName;

	void Initialize(Str_8 appName, Str_8 appVerId, const Version &appVer)
	{
		ehs::appName = (Str_8 &&)appName;
		(void)appVerId;
		(void)appVer;

		ehs::Console::Attach();
	}

	void Uninitialize()
	{
		ehs::Log::OnExit();
	}

	Str_8 GetAppName_8()
	{
		return appName;
	}

    const Char_8* GetAcronym_8()
    {
        return acronym_8;
    }
}
