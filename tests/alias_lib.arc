Class Slot<T>
{
	T value

	Slot(T v)
	{
		this->value = v
	}

	T Get()
	{
		Return this->value
	}
}

Alias Slot64 = Slot<UInt_64>
