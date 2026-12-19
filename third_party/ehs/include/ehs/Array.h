#pragma once

#include "Types.h"
#include "Util.h"

#include <initializer_list>
#include <algorithm>

namespace ehs
{
    /// A helper class for C-style arrays with amortized growth.
    /// @tparam T Array data type to use.
    /// @tparam N Number data type to use.
    /// @note Push no longer reallocates on every insert — capacity doubles as needed
    ///       so pointers into the buffer stay valid across bursts of Push (e.g. Symbol tables).
	template<typename T, typename N = UInt_64>
	class Array
    {
    protected:
        T* data;
        N size;
        N capacity;

		void EnsureCapacity(const N needed)
		{
			if (needed <= capacity)
				return;

			N newCap = capacity ? capacity : (N)8;
			while (newCap < needed)
			{
				N doubled = newCap * (N)2;
				if (doubled < newCap)
				{
					newCap = needed;
					break;
				}
				newCap = doubled;
			}

			T* result = new T[newCap];
			for (N i = 0; i < size; ++i)
				result[i] = std::move(data[i]);

			delete[] data;
			data = result;
			capacity = newCap;
		}

    public:
        /// Frees any data created on the heap.
        ~Array()
        {
            delete[] data;
        }

        /// Default members initialization.
        Array()
            : data(nullptr), size(0), capacity(0)
        {
        }

        /// Initializes an empty array with the given size.
        /// @note Data must be assigned manually using an index.
        explicit Array(const N size)
			: data(new T[size]), size(size), capacity(size)
        {
        }

        /// Initializes this array with an initializer list object.
        /// @param [in] list The given initializer list.
        Array(std::initializer_list<T> list)
			: data(new T[list.size()]), size(list.size()), capacity(list.size())
        {
            N i = 0;
            for (auto v = list.begin(); v != list.end(); ++v)
                data[i++] = std::move(*v);
        }

        /// Initializes members with given C-style array.
        /// @param [in] data The C-style array.
        /// @param [in] size The size of the given C-style array.
        Array(const T* const data, const N size)
			: data(new T[size]), size(size), capacity(size)
        {
            for (N i = 0; i < size; ++i)
                this->data[i] = data[i];
        }

		Array(Array&& array) noexcept
			: data(array.data), size(array.size), capacity(array.capacity)
		{
			array.data = nullptr;
			array.size = 0;
			array.capacity = 0;
		}

        /// Copies all members from the given array object.
        /// @param [in] array The array object to copy from.
        Array(const Array& array)
			: data(new T[array.size]), size(array.size), capacity(array.size)
        {
            for (N i = 0; i < size; ++i)
                data[i] = array.data[i];
        }

		Array<T, N>& operator=(Array&& array) noexcept
		{
			if (this == &array)
				return *this;

			delete[] data;
			data = array.data;
			size = array.size;
			capacity = array.capacity;

			array.data = nullptr;
			array.size = 0;
			array.capacity = 0;

			return *this;
		}

        /// Copies all members from the given array object.
        /// @param [in] array The array object to copy from.
        /// @returns The array that has been assigned to.
        Array<T, N>& operator=(const Array& array)
        {
            if (this == &array)
                return *this;

			delete[] data;
            data = new T[array.size];
            for (N i = 0; i < array.size; ++i)
                data[i] = array.data[i];

            size = array.size;
			capacity = array.size;

            return *this;
        }

        /// Copies all members from the given initializer list object.
        /// @param [in] list The initializer list object to copy from.
        /// @returns The array that has been assigned to.
        Array& operator=(std::initializer_list<T> list)
        {
			delete[] data;
            data = new T[list.size()];

            N i = 0;
            for (auto v = list.begin(); v != list.end(); ++v)
                data[i++] = std::move(*v);

            size = list.size();
			capacity = list.size();

            return *this;
        }

        /// Adds a given array object at the end of the array.
        /// @param [in] value The given array object to push to the end of the array.
        Array& operator+=(Array value)
        {
			EnsureCapacity(size + value.size);

            for (N i = 0; i < value.size; ++i)
                data[size + i] = std::move(value[i]);

            size += value.size;

            return *this;
        }

        bool operator==(const Array& in) const
        {
            if (size != in.size)
                return false;

            return Util::Compare(data, in.data, size);
        }

        bool operator!=(const Array& in) const
        {
            if (size != in.size)
                return true;

            return !Util::Compare(data, in.data, size);
        }

        /// Adds a given array object at the end of the array.
        /// @param [in] value The given initializer list to push to the end of the array.
        Array& operator+=(std::initializer_list<T> value)
        {
			EnsureCapacity(size + (N)value.size());

            N i = 0;
            for (auto v = value.begin(); v != value.end(); ++v)
                data[size + i++] = std::move(*v);

            size += (N)value.size();

            return *this;
        }

        /// Adds a given value at the end of the array.
        /// @param [in] value The given value to push to the end of the array.
        Array& operator+=(T value)
        {
			EnsureCapacity(size + 1);
            data[size++] = std::move(value);

            return *this;
        }

        /// Retrieves the raw C-style array from casting an array object.
        operator T* () const
        {
            return data;
        }

        /// Swaps two values in the array.
        /// @param a The first index to swap with.
        /// @param b The second index to swap with.
        void Swap(N a, N b) const
        {
            T tmp = std::move(data[a]);

            data[a] = std::move(data[b]);
            data[b] = std::move(tmp);
        }

		/// Inserts a value at the specified index.
		/// @param [in] index The index to insert the value at.
		/// @param [in] value The value to add.
	    void Insert(const N index, T value)
        {
            N newSize = 0;
            if (size == 0 || index > size - 1)
                newSize = index + 1;
            else
                newSize = size + 1;

			EnsureCapacity(newSize);

			if (index < size)
			{
				for (N i = size; i > index; --i)
					data[i] = std::move(data[i - 1]);
			}
			else
			{
				for (N i = size; i < index; ++i)
					data[i] = T{};
			}

            data[index] = std::move(value);
            size = newSize;
        }

		/// Removes a value at the specified index.
		/// @param [in] index The index to remove a value.
		/// @returns The value that was removed.
	    T Remove(const N index)
        {
            T popped = {};

            if (!size || index >= size)
                return popped;

            popped = std::move(data[index]);

            for (N i = index + 1; i < size; ++i)
                data[i - 1] = std::move(data[i]);

            --size;
            return popped;
        }

        /// Adds a given C-style array at the end of the array.
        /// @param [in] value The given C-style array to push to the end of the array.
        /// @param [in] size The size of the given C-style array.
        void Push(const T* const value, const N size)
        {
			EnsureCapacity(this->size + size);

            for (N i = 0; i < size; ++i)
                this->data[this->size + i] = value[i];

            this->size += size;
        }

        /// Adds a given array object at the end of the array.
        /// @param [in] value The given array object to push to the end of the array.
        void Push(Array value)
        {
			EnsureCapacity(size + value.size);

            for (N i = 0; i < value.size; ++i)
                data[size + i] = std::move(value[i]);

            size += value.size;
        }

        /// Adds a given array object at the end of the array.
        /// @param [in] value The given initializer list to push to the end of the array.
        void Push(std::initializer_list<T> value)
        {
			EnsureCapacity(size + (N)value.size());

            N i = 0;
            for (auto v = value.begin(); v != value.end(); ++v)
                data[size + i++] = std::move(*v);

            size += (N)value.size();
        }

        /// Adds a given value at the end of the array.
        /// @param [in] value The given value to push to the end of the array.
        void Push(T value)
        {
			EnsureCapacity(size + 1);
            data[size++] = std::move(value);
        }

		/// Pre-allocates capacity without changing size (pointers stay valid until exceeded).
		void Reserve(const N newCapacity)
		{
			EnsureCapacity(newCapacity);
		}

        /// Removes a value at the end of the array.
        /// @returns The value that was popped.
        T Pop()
        {
			if (!size)
				return {};

            T popped = std::move(data[--size]);
            return popped;
        }

		/// Will swap the value at the given index with the value at the end of the array and pops it.
		/// @param [in] index The index of the value to swap with.
		/// @returns The removed value.
		T Pop(const N index)
		{
			if (!size)
				return {};

			N lastIndex = size - 1;

			if (index < lastIndex)
				Swap(index, lastIndex);

			return Pop();
		}

		/// Releases the resources of the array.
        void Clear()
        {
            if (!data)
                return;

            delete[] data;
            data = nullptr;
            size = 0;
			capacity = 0;
        }

        /// Resizes the array.
        /// @param [in] newSize The size to change to.
		void Resize(const N newSize)
		{
			if (size == newSize)
				return;

			if (newSize > capacity)
				EnsureCapacity(newSize);
			else if (newSize < size)
			{
				/* Keep capacity; just shrink logical size. */
			}

			for (N i = size; i < newSize; ++i)
				data[i] = T{};

			size = newSize;
		}

        /// Retrieves the size of the array.
        /// @returns The resulting size.
		N Size() const
		{
			return size;
		}

		/// Retrieves allocated capacity (may exceed Size).
		N Capacity() const
		{
			return capacity;
		}

		/// Retrieves the index at the end of the array.
		/// @returns The index.
		N End() const
		{
			return size - 1;
		}
	};
}
