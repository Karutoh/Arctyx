#pragma once

#include "ehs/Str.h"

namespace ehs
{
	class EHS_LIB_IO Open
	{
	private:
		Str_8 filePath;
		void* hdl;

	public:
		~Open();

		Open();

		Open(Str_8 filePath);

		Open(Open&& o) noexcept;

		Open(const Open& o);

		Open& operator=(Open&& o) noexcept;

		Open& operator=(const Open& o);

		void Initialize();

		void Release();

		void* Retrieve(Str_8 symbol);

		bool IsInitialize() const;
	};
}
