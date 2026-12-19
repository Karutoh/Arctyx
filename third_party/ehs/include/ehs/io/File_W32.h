#pragma once

#include "ehs/EHS.h"
#include "ehs/Str.h"
#include "ehs/UTF.h"
#include "BaseFile.h"

namespace ehs
{
	class EHS_LIB_IO File : public BaseFile
	{
	private:
		HANDLE hdl;

	public:
		~File() override;

		File();

		File(const Str_8& filePath, const Mode mode, const Disposition disposition);

		File(File&& file) noexcept;

		File(const File& file);

		File& operator=(File&& file) noexcept;

		File& operator=(const File& file);

		void Release() override;

		UInt_64 Write(const Byte* const data, const UInt_64 size) override;

		UInt_64 Read(Byte* const buffer, const UInt_64 size) override;

		void SeekBeginning() override;

		UInt_64 Size() const override;

		bool IsValid() const override;
	};
}
