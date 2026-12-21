UInt_64 hits = 0
UInt_64 order = 0

Class Box
{
	UInt_64 value

	Box(UInt_64 v)
	{
		this->value = v
	}

	~Box()
	{
		hits = hits + 1
		order = order * 10 + this->value
	}
}

Class Animal
{
	UInt_64 tag

	Animal()
	{
		this->tag = 1
	}

	~Animal()
	{
		hits = hits + 10
	}
}

Class Dog : Animal
{
	Dog()
	{
		this->tag = 2
	}

	~Dog()
	{
		hits = hits + 100
	}
}

Class Holder
{
	Box inner

	Holder()
	{
		this->inner.value = 4
	}
}

Class Slot<T>
{
	T value

	Slot(T v)
	{
		this->value = v
	}

	~Slot()
	{
		hits = hits + 1
	}
}

Void UseStack()
{
	Box a(1)
	Box b(2)
}

Void UseDog()
{
	Dog d()
}

Void UseHolder()
{
	Holder h()
}

Void UseSlot()
{
	Slot<UInt_64> s(8)
}

Class Buf
{
	UInt_8 *data

	Buf()
	{
		data = New UInt_8[4]
		data[0] = 7
	}

	~Buf()
	{
		DelArr this->data
		hits = hits + 1
	}
}

Class Raw
{
	UInt_8 *data

	Raw()
	{
		data = New UInt_8[2]
	}

	~Raw()
	{
		DelArr data
	}
}

Void UseBuf()
{
	Buf b()
	Raw r()
}

UInt_8 Main(Const Char_8 *args)
{
	UseStack()
	If (hits != 2)
		Return 1
	If (order != 21)
		Return 2

	hits = 0
	Box *heap = New Box(3)
	Del heap
	If (hits != 1)
		Return 3

	hits = 0
	UseDog()
	If (hits != 110)
		Return 4

	hits = 0
	Box live(5)
	Box next(6)
	live = next
	If (hits != 1)
		Return 5

	hits = 0
	UseHolder()
	If (hits != 1)
		Return 6

	hits = 0
	UseSlot()
	If (hits != 1)
		Return 7

	hits = 0
	UInt_64 i = 0
	While (i < 1)
	{
		Box looped(9)
		Break
	}
	If (hits != 1)
		Return 8

	hits = 0
	UseBuf()
	If (hits != 1)
		Return 9

	Return 0
}
