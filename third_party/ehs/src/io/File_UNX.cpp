#include "ehs/io/File_UNX.h"

#include <cstring>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

#if defined(__APPLE__)
	#ifndef open64
		#define open64 open
	#endif
	#ifndef lseek64
		#define lseek64 lseek
	#endif
	#ifndef stat64
		#define stat64 stat
	#endif
	#ifndef fstat64
		#define fstat64 fstat
	#endif
#endif

namespace ehs
{
	File::~File()
	{
		if (hdl >= 0 && close(hdl) == -1)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to close file handle with error #" + Str_8::FromNum(errno) + ".");
	}

	File::File()
		: hdl(-1)
	{
	}

	File::File(const Str_8 &filePath, const Mode mode, const Disposition disposition)
		: BaseFile(filePath, mode, disposition), hdl(-1)
	{
		int linuxMode = 0;
		switch (mode)
		{
		case Mode::READ:
			linuxMode = O_RDONLY;
			break;
		case Mode::WRITE:
			linuxMode = O_WRONLY;
			break;
		case Mode::READ_WRITE:
			linuxMode = O_RDWR;
			break;
		}

		int linuxDisp = 0;
		switch (disposition)
		{
		case Disposition::CREATE_PERSISTENT:
			linuxDisp = O_CREAT | O_TRUNC;
			break;
		case Disposition::CREATE:
			linuxDisp = O_CREAT | O_EXCL;
			break;
		case Disposition::OPEN_PERSISTENT:
			linuxDisp = O_CREAT;
			break;
		case Disposition::OPEN:
			linuxDisp = 0;
			break;
		case Disposition::TRUNCATE:
			linuxDisp = O_TRUNC;
			break;
		}

		hdl = open64(path, linuxMode | linuxDisp, S_IRUSR | S_IWUSR);
		if (hdl == -1)
		{
			const SInt_32 code = errno;
			if (code == EEXIST && (disposition == Disposition::CREATE_PERSISTENT || disposition == Disposition::OPEN_PERSISTENT))
			{
				hdl = open64(path, linuxMode, S_IRUSR | S_IWUSR);
				if (hdl == -1)
				{
					EHS_LOG_INT(LogType::ERR, 1, strerror(errno));
					return;
				}
			}
			else
			{
				if (code == ENOENT)
					EHS_LOG_INT(LogType::ERR, 0, "File at filepath, \"" + filePath + "\" not found.");
				else
					EHS_LOG_INT(LogType::ERR, 1, strerror(code));

				return;
			}
		}

		EHS_LOG_SUCCESS();
	}

	File::File(File&& file) noexcept
		: BaseFile(std::move(file)), hdl(file.hdl)
	{
		file.hdl = -1;
	}

	File::File(const File &file)
		: BaseFile(file), hdl(-1)
	{
	}

	File& File::operator=(File&& file) noexcept
	{
		if (this == &file)
			return *this;

		BaseFile::operator=(std::move(file));
		hdl = file.hdl;
		file.hdl = -1;
		return *this;
	}

	File& File::operator=(const File &file)
	{
		if (this == &file)
			return *this;

		BaseFile::operator=(file);
		hdl = -1;
		return *this;
	}

	void File::Release()
	{
		if (IsValid() && close(hdl) == -1)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to close file handle with error #" + Str_8::FromNum(errno) + ".");
		hdl = -1;
	}

	UInt_64 File::Write(const Byte *const data, const UInt_64 size)
	{
		if (!IsValid())
			return 0;

		SInt_64 written = write(hdl, data, size);
		if (written == -1)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to write to file, \"" + path + "\", with error #" + Str_8::FromNum(errno) + ".");

		return (UInt_64)written;
	}

	UInt_64 File::Read(Byte *const data, const UInt_64 size)
	{
		if (!IsValid())
			return 0;

		SInt_64 read = ::read(hdl, data, (size_t)size);
		if (read == -1)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to read from file, \"" + path + "\", with error #" + Str_8::FromNum(errno) + ".");

		return (UInt_64)read;
	}

	void File::SeekBeginning()
	{
		if (!IsValid())
			return;

		if (lseek64(hdl, 0, SEEK_SET) == -1)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to seek with error #" + Str_8::FromNum(errno) + ".");
	}

	UInt_64 File::Size() const
	{
		struct stat64 info = {};

		if (fstat64(hdl, &info) == -1)
			EHS_LOG_INT(LogType::ERR, 0, "Failed to retrieve file size with error #" + Str_8::FromNum(errno) + ".");

		return info.st_size;
	}

	bool File::IsValid() const
	{
		return hdl >= 0;
	}
}
