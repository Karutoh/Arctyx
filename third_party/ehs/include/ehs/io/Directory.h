#pragma once

#include "ehs/system/OS.h"

#if defined(EHS_OS_WINDOWS)
    #include "Directory_W32.h"
#elif defined(EHS_OS_LINUX)
    #include "Directory_LNX.h"
#endif