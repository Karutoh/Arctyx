#include "ehs/io/File_W32.h"

namespace ehs
{
	File::~File()
	{
		if (hdl != INVALID_HANDLE_VALUE && !CloseHandle(hdl))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to close file handle with error #" + Str_8::FromNum(GetLastError()) + ".");
	}

	File::File()
		: hdl(INVALID_HANDLE_VALUE)
	{
	}

	File::File(const Str_8 &filePath, const Mode mode, const Disposition disposition)
		: BaseFile(filePath, mode, disposition), hdl(INVALID_HANDLE_VALUE)
	{
		DWORD winMode = 0;
		switch (mode)
		{
			case Mode::READ:
				winMode = GENERIC_READ;
				break;
			case Mode::WRITE:
				winMode = GENERIC_WRITE;
				break;
			case Mode::READ_WRITE:
				winMode = GENERIC_READ | GENERIC_WRITE;
				break;
		}

		DWORD winDisp = 0;
		switch (disposition)
		{
			case Disposition::CREATE_PERSISTENT:
				winDisp = CREATE_ALWAYS;
				break;
			case Disposition::CREATE:
				winDisp = CREATE_NEW;
				break;
			case Disposition::OPEN_PERSISTENT:
				winDisp = OPEN_ALWAYS;
				break;
			case Disposition::OPEN:
				winDisp = OPEN_EXISTING;
				break;
			case Disposition::TRUNCATE:
				winDisp = TRUNCATE_EXISTING;
				break;
		}

		hdl = CreateFileW(UTF::To_16(path), winMode, 0, nullptr, winDisp, FILE_ATTRIBUTE_NORMAL, nullptr);
		if (hdl == INVALID_HANDLE_VALUE)
		{
			DWORD code = GetLastError();
			if (code == ERROR_FILE_NOT_FOUND)
				EHS_LOG_INT(LogType::ERR, 0, "File not found at path, \"" + path + "\".");
			else if (code != ERROR_SUCCESS)
				EHS_LOG_INT(LogType::ERR, 1, "Failed to create handle for file, \"" + path + "\", with error #" + Str_8::FromNum(code) + ".");

			return;
		}

		EHS_LOG_SUCCESS();
	}

	File::File(File&& file) noexcept
		: BaseFile(std::move(file)), hdl(file.hdl)
	{
		file.hdl = INVALID_HANDLE_VALUE;
	}

	File::File(const File& file)
		: BaseFile(file), hdl(INVALID_HANDLE_VALUE)
	{
	}

	File& File::operator=(File&& file) noexcept
	{
		if (this == &file)
			return *this;

		BaseFile::operator=(std::move(file));
		hdl = file.hdl;
		file.hdl = INVALID_HANDLE_VALUE;
		return *this;
	}

	File& File::operator=(const File& file)
	{
		if (this == &file)
			return *this;

		BaseFile::operator=(file);
		hdl = INVALID_HANDLE_VALUE;
		return *this;
	}

	void File::Release()
	{
		if (IsValid() && !CloseHandle(hdl))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to close file handle with error #" + Str_8::FromNum(GetLastError()) + ".");
		hdl = INVALID_HANDLE_VALUE;
	}

	UInt_64 File::Write(const Byte *const data, const UInt_64 size)
	{
		if (!IsValid())
			return 0;

		SInt_64 written = 0;

		if (!WriteFile(hdl, data, (DWORD)size, (DWORD*)&written, nullptr))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to write to file, \"" + path + "\", with error #" + Str_8::FromNum(GetLastError()) + ".");

		return (UInt_64)written;
	}

	UInt_64 File::Read(Byte *const data, const UInt_64 size)
	{
		if (!IsValid())
			return 0;

		SInt_64 read = 0;

		if (!ReadFile(hdl, data, (DWORD)size, (DWORD*)&read, nullptr))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to read from file, \"" + path + "\", with error #" + Str_8::FromNum(GetLastError()) + ".");

		return (UInt_64)read;
	}

	void File::SeekBeginning()
	{
		if (!IsValid())
			return;

		if (SetFilePointer(hdl, 0, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to seek with error #" + Str_8::FromNum(GetLastError()) + ".");
	}

	UInt_64 File::Size() const
	{
		if (!IsValid())
			return 0;

		LARGE_INTEGER size = {};

		if (!GetFileSizeEx(hdl, &size))
			EHS_LOG_INT(LogType::ERR, 0, "Failed to retrieve file size with error #" + Str_8::FromNum(GetLastError()) + ".");

		return (UInt_64)size.QuadPart;
	}

	bool File::IsValid() const
	{
		return hdl != INVALID_HANDLE_VALUE;
	}
}
