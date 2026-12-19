#pragma once

#if defined(NDEBUG)
	#define EHS_RELEASE
#else
	#define EHS_DEBUG
#endif

#include "Types.h"
#include "ehs/system/OS.h"
#include "Str.h"
#include "Version.h"
#include "Log.h"

namespace ehs
{
	EHS_LIB_IO void Initialize(Str_8 appName, Str_8 appVerId, const Version &appVer);

	EHS_LIB_IO void Uninitialize();

	EHS_LIB_IO Str_8 GetAppName_8();

	EHS_LIB_IO const Char_8* GetAcronym_8();
};
