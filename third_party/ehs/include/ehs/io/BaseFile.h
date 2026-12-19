#pragma once

#include "ehs/EHS.h"
#include "ehs/Str.h"
#include "ehs/Array.h"
#include "ehs/Serializer.h"

namespace ehs
{
	enum class Mode
	{
		READ,
		WRITE,
		READ_WRITE
	};

	enum class Disposition
	{
		CREATE_PERSISTENT,
		CREATE,
		OPEN_PERSISTENT,
		OPEN,
		TRUNCATE
	};

	class EHS_LIB_IO BaseFile
	{
	protected:
		Str_8 path;
		Mode mode;
		Disposition disposition;

	public:
		virtual ~BaseFile() = default;

		BaseFile();

		BaseFile(const Str_8& filePath, const Mode mode, const Disposition disposition);

		BaseFile(BaseFile&& file) noexcept;

		BaseFile(const BaseFile& file) = default;

		BaseFile& operator=(BaseFile&& file) noexcept;

		BaseFile& operator=(const BaseFile& file) = default;

		virtual void Release() = 0;

		virtual UInt_64 Write(const Byte* const data, const UInt_64 size) = 0;

		void WriteStr_8(const Str_8& str);

		void WriteSerializer_64(const Serializer<UInt_64>& ser);

		virtual UInt_64 Read(Byte* const buffer, const UInt_64 size) = 0;

		Str_8 ReadStr_8(const UInt_64 size);

		Array<Byte, UInt_64> ReadArray(const UInt_64 size);

		Serializer<UInt_64> ReadSerializer_64(const Endianness end, const UInt_64 size);

		virtual void SeekBeginning() = 0;

		virtual UInt_64 Size() const = 0;

		virtual bool IsValid() const = 0;
	};
}
