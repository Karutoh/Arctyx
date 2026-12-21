#pragma once

#include <ehs/Array.h>
#include <ehs/Types.h>

/// Open-addressed map from 64-bit keys to values. EHS HashMap is unfinished, so
/// the compiler uses this table for symbol indexes.
template<typename V>
class UIntMap
{
	struct Slot
	{
		ehs::UInt_64 key;
		V value;
		ehs::UInt_8 state;

		Slot()
			: key(0), state(0)
		{
		}
	};

	ehs::Array<Slot> slots;
	ehs::UInt_64 used;

	static ehs::UInt_64 Mix(ehs::UInt_64 key)
	{
		key ^= key >> 30;
		key *= 0xbf58476d1ce4e5b9ULL;
		key ^= key >> 27;
		key *= 0x94d049bb133111ebULL;
		key ^= key >> 31;
		return key;
	}

	void Grow()
	{
		ehs::UInt_64 newCap = slots.Size() ? slots.Size() * 2 : 64;
		ehs::Array<Slot> old((ehs::Array<Slot> &&)slots);
		slots = ehs::Array<Slot>(newCap);
		used = 0;
		for (ehs::UInt_64 i = 0; i < old.Size(); ++i)
		{
			if (old[i].state)
				Insert(old[i].key, (V &&)old[i].value);
		}
	}

public:
	UIntMap()
		: used(0)
	{
	}

	void Clear()
	{
		slots.Clear();
		used = 0;
	}

	V *Find(ehs::UInt_64 key)
	{
		if (!slots.Size())
			return nullptr;

		ehs::UInt_64 mask = slots.Size() - 1;
		ehs::UInt_64 i = Mix(key) & mask;
		for (ehs::UInt_64 n = 0; n < slots.Size(); ++n)
		{
			Slot &slot = slots[i];
			if (!slot.state)
				return nullptr;
			if (slot.key == key)
				return &slot.value;
			i = (i + 1) & mask;
		}
		return nullptr;
	}

	const V *Find(ehs::UInt_64 key) const
	{
		return const_cast<UIntMap *>(this)->Find(key);
	}

	V &Insert(ehs::UInt_64 key, V value)
	{
		if (!slots.Size() || (used + 1) * 2 >= slots.Size())
			Grow();

		ehs::UInt_64 mask = slots.Size() - 1;
		ehs::UInt_64 i = Mix(key) & mask;
		for (;;)
		{
			Slot &slot = slots[i];
			if (!slot.state)
			{
				slot.key = key;
				slot.value = (V &&)value;
				slot.state = 1;
				++used;
				return slot.value;
			}
			if (slot.key == key)
			{
				slot.value = (V &&)value;
				return slot.value;
			}
			i = (i + 1) & mask;
		}
	}

	V &GetOrInsert(ehs::UInt_64 key)
	{
		V *found = Find(key);
		if (found)
			return *found;
		return Insert(key, V{});
	}
};
