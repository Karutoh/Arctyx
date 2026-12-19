#include "ehs/system/Open_W32.h"
#include "ehs/Log.h"
#include "ehs/UTF.h"

namespace ehs
{
	Open::~Open()
	{
		if (!IsInitialize())
			return;

		if (!FreeLibrary((HMODULE)hdl))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to close.");
	}

	Open::Open()
		: hdl(nullptr)
	{
	}

	Open::Open(Str_8 filePath)
		: filePath((Str_8&&)filePath), hdl(nullptr)
	{
		Initialize();
	}

	Open::Open(Open&& o) noexcept
		: filePath((Str_8&&)o.filePath), hdl(o.hdl)
	{
		o.hdl = nullptr;
	}

	Open::Open(const Open& o)
		: filePath(o.filePath), hdl(nullptr)
	{
		Initialize();
	}

	Open& Open::operator=(Open&& o) noexcept
	{
		if (this == &o)
			return *this;

		Release();

		filePath = (Str_8&&)o.filePath;
		hdl = o.hdl;
		o.hdl = nullptr;

		return *this;
	}

	Open& Open::operator=(const Open& o)
	{
		if (this == &o)
			return *this;

		Release();

		filePath = o.filePath;
		hdl = nullptr;
		Initialize();

		return *this;
	}

	void Open::Initialize()
	{
		if (IsInitialize())
			return;

		hdl = LoadLibraryW(UTF::To_16(filePath));
		if (!hdl)
		{
			EHS_LOG_INT(LogType::ERR, 0, "Failed to open library, \"" + filePath + "\".");
			return;
		}
	}

	void Open::Release()
	{
		if (!IsInitialize())
			return;

		if (!FreeLibrary((HMODULE)hdl))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to close.");

		hdl = nullptr;
	}

	void* Open::Retrieve(Str_8 symbol)
	{
		if (!IsInitialize())
			return nullptr;

		void* func = (void*)GetProcAddress((HMODULE)hdl, &symbol[0]);
		if (!func)
		{
			EHS_LOG_INT(LogType::ERR, 0, "Undefined symbol, \"" + symbol + "\".");
			Release();
			return nullptr;
		}

		return func;
	}

	bool Open::IsInitialize() const
	{
		return hdl;
	}
}
