#include "ehs/io/BaseFile.h"

namespace ehs
{
	BaseFile::BaseFile()
		: mode(Mode::READ_WRITE), disposition(Disposition::OPEN_PERSISTENT)
	{
	}

	BaseFile::BaseFile(const Str_8& filePath, const Mode mode, const Disposition disposition)
		: path(filePath), mode(mode), disposition(disposition)
	{
	}

	BaseFile::BaseFile(BaseFile&& file) noexcept
		: path(std::move(file.path)), mode(file.mode), disposition(file.disposition)
	{
		file.mode = Mode::READ_WRITE;
		file.disposition = Disposition::OPEN_PERSISTENT;
	}

	BaseFile& BaseFile::operator=(BaseFile&& file) noexcept
	{
		if (this == &file)
			return *this;

		path = std::move(file.path);
		mode = file.mode;
		disposition = file.disposition;

		file.mode = Mode::READ_WRITE;
		file.disposition = Disposition::OPEN_PERSISTENT;

		return *this;
	}

	void BaseFile::WriteStr_8(const Str_8& str)
	{
		if (!IsValid())
			return;

		UInt_64 total = 0;
		const UInt_64 size = str.Size(true);

		do
		{
			UInt_64 written = Write(&str.ToBytes()[total], size - total);
			if (!written)
			{
				EHS_LOG_INT(LogType::ERR, 0, "Failed to write all data (" + Str_8::FromNum(total) + "/" +
							Str_8::FromNum(str.Size()) + ").");
				break;
			}

			total += written;
		}
		while (total < size);
	}

	void BaseFile::WriteSerializer_64(const Serializer<UInt_64>& ser)
	{
		if (!IsValid())
			return;

		UInt_64 total = 0;

		do
		{
			UInt_64 written = Write(&ser[total], ser.Size() - total);
			if (!written)
			{
				EHS_LOG_INT(LogType::ERR, 0, "Failed to write all data (" + Str_8::FromNum(total) + "/" +
							Str_8::FromNum(ser.Size()) + ").");
				break;
			}

			total += written;
		}
		while (total < ser.Size());
	}

	Str_8 BaseFile::ReadStr_8(const UInt_64 size)
	{
		if (!IsValid())
			return {};

		Str_8 result(size);
		UInt_64 total = 0;

		do
		{
			UInt_64 read = Read((Byte*)&result[total], size - total);
			if (!read)
				break;

			total += read;
		}
		while (total < size);

		result.Resize(total);
		return result;
	}

	Array<Byte, UInt_64> BaseFile::ReadArray(const UInt_64 size)
	{
		if (!IsValid())
			return {};

		Array<Byte, UInt_64> result(size);
		UInt_64 total = 0;

		do
		{
			UInt_64 read = Read(&result[total], size - total);
			if (!read)
				break;

			total += read;
		}
		while (total < size);

		result.Resize(total);
		return result;
	}

	Serializer<UInt_64> BaseFile::ReadSerializer_64(const Endianness end, const UInt_64 size)
	{
		if (!IsValid())
			return {};

		Serializer<UInt_64> result(end, size);
		UInt_64 total = 0;

		do
		{
			UInt_64 read = Read(&result[total], size - total);
			if (!read)
				break;

			total += read;
		}
		while (total < size);

		result.Resize(total);
		return result;
	}
}
