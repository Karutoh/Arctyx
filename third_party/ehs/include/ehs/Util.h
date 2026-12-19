#pragma once

#include "Types.h"

namespace ehs
{
	class EHS_LIB_IO Util
	{
	public:
		static bool Compare(const void* a, const void* b, UInt_64 size);

		static void Copy(void* out, const void* in, UInt_64 size);

		static void Zero(void* in, UInt_64 size);
	};
}
