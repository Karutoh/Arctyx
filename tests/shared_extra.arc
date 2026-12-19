Extern "libc.so.6" UInt_64 getpid()

Class Counter
{
	UInt_64 n

	Counter(UInt_64 v)
	{
		this->n = v
	}

	UInt_64 Get()
	{
		Return this->n
	}
}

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

Char_8 *Tag()
{
	Char_8 name[] = "so"
	Return name
}

UInt_64 Pid()
{
	Return getpid()
}
