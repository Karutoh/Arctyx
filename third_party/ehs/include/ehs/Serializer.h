#pragma once

#include "Types.h"
#include "Util.h"
#include "Array.h"
#include "Vector.h"
#include "Str.h"
#include "Log.h"

namespace ehs
{
	template<typename N = UInt_64>
	class Serializer
	{
	private:
        Endianness endianness;
		Byte* data;
		N size;
        N offset;

	public:
        ~Serializer()
		{
            delete[] data;
		}

		Serializer()
			: endianness(Endianness::BE), data(nullptr), size(0), offset(0)
		{
		}

        Serializer(const Endianness endianness)
            : endianness(endianness), data(nullptr), size(0), offset(0)
        {
        }

        Serializer(const Endianness endianness, const N size)
            : endianness(endianness), data(new Byte[size]), size(size), offset(0)
        {
        }

		Serializer(const Endianness endianness, const Byte* const data, const N size, const N offset = 0)
			: endianness(endianness), data(new Byte[size]), size(size), offset(offset)
		{
			for (N i = 0; i < size; ++i)
				this->data[i] = data[i];
		}

		Serializer(Serializer&& serializer) noexcept
			: endianness(serializer.endianness), data(serializer.data),
			size(serializer.size), offset(serializer.offset)
		{
			serializer.data = nullptr;
			serializer.size = 0;
			serializer.offset = 0;
		}

		Serializer(const Serializer& serializer)
			: endianness(serializer.endianness), data(new Byte[serializer.size]),
			size(serializer.size), offset(serializer.offset)
		{
			for (N i = 0; i < serializer.size; ++i)
				data[i] = serializer.data[i];
		}

		Serializer& operator=(Serializer&& serializer) noexcept
		{
			if (this == &serializer)
				return *this;

			endianness = serializer.endianness;
			delete[] data;
			data = serializer.data;
			size = serializer.size;
			offset = serializer.offset;

			serializer.data = nullptr;
			serializer.size = 0;
			serializer.offset = 0;

			return *this;
		}

		Serializer& operator=(const Serializer& serializer)
		{
            if (this == &serializer)
                return *this;

            endianness = serializer.endianness;

			delete[] data;
			data = new Byte[serializer.size];
			for (N i = 0; i < serializer.size; ++i)
				data[i] = serializer.data[i];

			size = serializer.size;
            offset = serializer.offset;

			return *this;
		}

		bool operator==(const Serializer& in) const
        {
			if (size != in.size)
				return false;

        	return Util::Compare(data, in.data, size);
        }

		bool operator!=(const Serializer& in) const
        {
        	if (size != in.size)
        		return true;

        	return !Util::Compare(data, in.data, size);
        }

		Serializer& operator+=(const N size)
		{
			offset += size;
			return *this;
		}

		Serializer& operator-=(const N size)
		{
			offset -= size;
			return *this;
		}

		Serializer& operator*=(const N size)
		{
			offset *= size;
			return *this;
		}

		Serializer& operator/=(const N size)
		{
			offset /= size;
			return *this;
		}

		Serializer& operator%=(const N size)
		{
			offset %= size;
			return *this;
		}

		operator const Byte* () const
		{
			return data;
		}

		operator Byte* ()
		{
			return data;
		}

        void SetEndianness(const Endianness newEndianness)
        {
            endianness = newEndianness;
        }

        Endianness GetEndianness() const
        {
            return endianness;
        }

        template<typename T, typename O = UInt_64>
        void WriteArray(const T* const value, const O size)
        {
            if (sizeof(N) + size * sizeof(T) > this->size - offset)
            {
                N remainder = sizeof(N) + size * sizeof(T) - (this->size - offset);

                Byte* r = new Byte[this->size + remainder];

				Util::Copy(r, data, this->size);

                delete[] data;
                data = r;
                this->size += remainder;
            }

            if (HostEndianness() == Endianness::LE)
            {
                if (endianness == Endianness::LE)
                {
                    *(N*)&data[offset] = (N)size;

                    offset += sizeof(N);

                    for (N i = 0; i < size; ++i)
                        *(T*)&data[offset + i * sizeof(T)] = value[i];
                }
                else
                {
                    N tmp = (N)size;

                    for (N i = 0; i < sizeof(N); ++i)
                        data[offset + i] = ((Byte*)&tmp)[sizeof(N) - i - 1];

                    offset += sizeof(N);

                    for (N i = 0; i < size; ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + i * sizeof(T) + b] = ((Byte*)&value[i])[sizeof(T) - i - 1];
                }
            }
            else
            {
                if (endianness == Endianness::LE)
                {
                    N tmp = (N)size;

                    for (N i = 0; i < sizeof(N); ++i)
                        data[offset + i] = ((Byte*)&tmp)[sizeof(N) - i - 1];

                    offset += sizeof(N);

                    for (N i = 0; i < size; ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + i * sizeof(T) + b] = ((Byte*)&value[i])[sizeof(T) - i - 1];
                }
                else
                {
                    *(N*)&data[offset] = (N)size;

                    offset += sizeof(N);

                    for (N i = 0; i < size; ++i)
                        *(T*)&data[offset + i * sizeof(T)] = value[i];
                }
            }

            offset += sizeof(T) * size;
        }

        template<typename T, typename O = UInt_64>
        void WriteArray(const Array<T, O>& value)
        {
            if (sizeof(N) + value.Size() * sizeof(T) > size - offset)
            {
                N remainder = sizeof(N) + value.Size() * sizeof(T) - (size - offset);

                Byte* r = new Byte[size + remainder];

				Util::Copy(r, data, size);

                delete[] data;
                data = r;
                size += remainder;
            }

            if (HostEndianness() == Endianness::LE)
            {
                if (endianness == Endianness::LE)
                {
                    *(N*)&data[offset] = (N)value.Size();

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        *(T*)&data[offset + i * sizeof(T)] = value[i];
                }
                else
                {
                    N tmpSize = (N)value.Size();

                    for (N i = 0; i < sizeof(N); ++i)
                        data[offset + i] = ((Byte*)&tmpSize)[sizeof(N) - i - 1];

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + i * sizeof(T) + b] = ((Byte*)&value[i])[sizeof(T) - i - 1];
                }
            }
            else
            {
                if (endianness == Endianness::LE)
                {
                    N tmpSize = (N)value.Size();

                    for (N i = 0; i < sizeof(N); ++i)
                        data[offset + i] = ((Byte*)&tmpSize)[sizeof(N) - i - 1];

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + i * sizeof(T) + b] = ((Byte*)&value[i])[sizeof(T) - i - 1];
                }
                else
                {
                    *(N*)&data[offset] = (N)value.Size();

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        *(T*)&data[offset + i * sizeof(T)] = value[i];
                }
            }

            offset += sizeof(T) * value.Size();
        }

        template<typename T, typename O = UInt_64>
        void WriteVector(const Vector<T, O>& value)
        {
            if (sizeof(N) + value.Size() * sizeof(T) > size - offset)
            {
                N remainder = sizeof(N) + value.Size() * sizeof(T) - (size - offset);

                Byte* r = new Byte[size + remainder];

				Util::Copy(r, data, size);

                delete[] data;
                data = r;
                size += remainder;
            }

            if (HostEndianness() == Endianness::LE)
            {
                if (endianness == Endianness::LE)
                {
                    *(N*)&data[offset] = (N)value.Size();

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        *(T*)&data[offset + i * sizeof(T)] = value[i];
                }
                else
                {
                    N tmpSize = (N)value.Size();

                    for (N i = 0; i < sizeof(N); ++i)
                        data[offset + i] = ((Byte*)&tmpSize)[sizeof(N) - i - 1];

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + i * sizeof(T) + b] = ((Byte*)&value[i])[sizeof(T) - i - 1];
                }
            }
            else
            {
                if (endianness == Endianness::LE)
                {
                    N tmpSize = (N)value.Size();

                    for (N i = 0; i < sizeof(N); ++i)
                        data[offset + i] = ((Byte*)&tmpSize)[sizeof(N) - i - 1];

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + i * sizeof(T) + b] = ((Byte*)&value[i])[sizeof(T) - i - 1];
                }
                else
                {
                    *(N*)&data[offset] = (N)value.Size();

                    offset += sizeof(N);

                    for (N i = 0; i < value.Size(); ++i)
                        *(T*)&data[offset + i * sizeof(T)] = value[i];
                }
            }

            offset += sizeof(T) * value.Size();
        }

		template<typename T, typename O = UInt_64>
		void WriteStr(const T* str, N inSize = 0)
		{
			bool sizeKnown = inSize;

			if (!sizeKnown)
				while (str[inSize])
					inSize++;

			N bSize = sizeof(T) * inSize;
			N bSizeN = bSize;
			if (!sizeKnown)
				bSizeN += sizeof(T);

			if (bSizeN > size - offset)
			{
				N remainder = bSizeN - (size - offset);

				Byte* r = new Byte[size + remainder];

				Util::Copy(r, data, size);

				delete[] data;
				data = r;
				size += remainder;
			}

			if (HostEndianness() == Endianness::LE)
			{
				if (endianness == Endianness::LE)
				{
					Util::Copy(&data[offset], &str[0], bSize);

					if (!sizeKnown)
						*(T*)&data[offset + inSize] = 0;
				}
				else
				{
					for (N i = 0; i < inSize; ++i)
						for (N b = 0; b < sizeof(T); ++b)
							data[offset + sizeof(T) * i + b] = ((Byte*)&str[i])[sizeof(T) - i - 1];

					if (!sizeKnown)
						*(T*)&data[offset + bSize] = 0;
				}
			}
			else
			{
				if (endianness == Endianness::LE)
				{
					for (N i = 0; i < inSize; ++i)
						for (N b = 0; b < sizeof(T); ++b)
							data[offset + sizeof(T) * i + b] = ((Byte*)&str[i])[sizeof(T) - i - 1];

					if (!sizeKnown)
						*(T*)&data[offset + bSize] = 0;
				}
				else
				{
					Util::Copy(&data[offset], &str[0], bSize);

					if (!sizeKnown)
						*(T*)&data[offset + bSize] = 0;
				}
			}

			offset += bSizeN;
		}

        template<typename T, typename O = UInt_64>
        void WriteStr(const Str<T, O>& str)
        {
			N inSize = sizeof(T) * (str.Size() + 1);

            if (inSize > size - offset)
            {
                N remainder = inSize - (size - offset);

                Byte* r = new Byte[size + remainder];

				Util::Copy(r, data, size);

                delete[] data;
                data = r;
                size += remainder;
            }

            if (HostEndianness() == Endianness::LE)
            {
                if (endianness == Endianness::LE)
                {
					Util::Copy(&data[offset], &str[0], str.Size(true));

					*(T*)&data[offset + str.Size(true)] = 0;
                }
                else
                {
                    for (N i = 0; i < str.Size(); ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + sizeof(T) * i + b] = ((Byte*)&str[i])[sizeof(T) - i - 1];

					*(T*)&data[offset + str.Size(true)] = 0;
                }
            }
            else
            {
                if (endianness == Endianness::LE)
                {
                    for (N i = 0; i < str.Size(); ++i)
                        for (N b = 0; b < sizeof(T); ++b)
                            data[offset + sizeof(T) * i + b] = ((Byte*)&str[i])[sizeof(T) - i - 1];

					*(T*)&data[offset + str.Size(true)] = 0;
                }
                else
                {
					Util::Copy(&data[offset], &str[0], str.Size(true));

					*(T*)&data[offset + str.Size(true)] = 0;
                }
            }

            offset += inSize;
        }

		void WriteSer(const Serializer& ser)
		{
            if (ser.endianness != endianness)
                return;

			if (ser.Size() > size - offset)
			{
				N remainder = ser.Size() - (size - offset);

				Byte* result = new Byte[size + remainder];

                Util::Copy(result, data, size);

				delete[] data;
				data = result;
				size += remainder;
			}

            Util::Copy(&data[offset], &ser[0], ser.Size());

			offset += ser.Size();
		}

		void WritePadding(const N size)
		{
			if (size > this->size - offset)
			{
				N remainder = size - (this->size - offset);

				Byte* r = new Byte[this->size + remainder];

				Util::Copy(r, data, this->size);

				delete[] data;
				data = r;
				this->size += remainder;
			}

			Util::Zero(&data[offset], size);

			offset += size;
		}

        template<typename T>
        void Write(const T value)
        {
            if (sizeof(T) > size - offset)
            {
                N remainder = sizeof(T) - (size - offset);

                Byte* r = new Byte[size + remainder];

				Util::Copy(r, data, size);

                delete[] data;
                data = r;
                size += remainder;
            }

            if (HostEndianness() == Endianness::LE)
            {
                if (endianness == Endianness::LE)
                    *(T*)&data[offset] = value;
                else
                    for (N i = 0; i < sizeof(T); ++i)
                        data[offset + i] = ((Byte*)&value)[sizeof(T) - i - 1];
            }
            else
            {
                if (endianness == Endianness::LE)
                    for (N i = 0; i < sizeof(T); ++i)
                        data[offset + i] = ((Byte*)&value)[sizeof(T) - i - 1];
                else
                    *(T*)&data[offset] = value;
            }

            offset += sizeof(T);
        }

        template<typename T, typename O>
        void ReadArray(T* const value, O* const size)
        {
            if (!*size)
            {
	            *size = (O)Read<N>();
            	return;
            }

            for (N i = 0; i < *size; ++i)
                value[i] = Read<T>();
        }

        template<typename T, typename O>
        Array<T, O> ReadArray(const O size = 0)
        {
            Array<T, O> result(size ? size : (O)Read<N>());

            for (O i = 0; i < result.Size(); ++i)
                result[i] = Read<T>();

            return result;
        }

        template<typename T, typename O>
        Vector<T, O> ReadVector(const O size = 0)
        {
            Vector<T, O> result(size ? size : (O)Read<N>());

            for (O i = 0; i < result.Size(); ++i)
                result[i] = Read<T>();

            return result;
        }

        template<typename T = Char_8, typename O = UInt_64>
        Str<T, O> ReadStr(O size = 0)
        {
			bool sizeKnown = size;

			if (!sizeKnown)
				while (((T*)&data[offset])[size])
					++size;

            Str<T, O> result(size);

			if (HostEndianness() == Endianness::LE)
			{
				if (endianness == Endianness::LE)
					Util::Copy(&result[0], &data[offset], result.Size(true));
				else
					for (N i = 0; i < size; ++i)
						for (N b = 0; b < sizeof(T); ++b)
							((Byte*)&result[i])[b] = data[offset + sizeof(T) * i + b];
			}
			else
			{
				if (endianness == Endianness::LE)
					for (N i = 0; i < size; ++i)
						for (N b = 0; b < sizeof(T); ++b)
							((Byte*)&result[i])[b] = data[offset + sizeof(T) * i + b];
				else
					Util::Copy(&result[0], &data[offset], result.Size(true));
			}

			offset += result.Size(true);

			if (!sizeKnown)
				offset++;

            return result;
        }

        template<typename T>
        T Read()
        {
            T value = (T)0;

            if (HostEndianness() == Endianness::LE)
            {
                if (endianness == Endianness::LE)
                    value = *(T*)&data[offset];
                else
                    for (N i = 0; i < sizeof(T); ++i)
                        ((Byte*)&value)[sizeof(T) - i - 1] = data[offset + i];
            }
            else
            {
                if (endianness == Endianness::LE)
                    for (N i = 0; i < sizeof(T); ++i)
                        ((Byte*)&value)[sizeof(T) - i - 1] = data[offset + i];
                else
                    value = *(T*)&data[offset];
            }

            offset += sizeof(T);

            return value;
        }

        void SetOffset(const N offset)
        {
            this->offset = offset;
        }

        N GetOffset() const
        {
            return offset;
        }

		void Resize(const N newSize)
		{
			Byte* result = new Byte[newSize];
            Util::Copy(result, data, newSize >= size ? size : newSize);
			delete[] data;
			data = result;
			size = newSize;
		}

		N Size() const
		{
			return size;
		}
	};
}