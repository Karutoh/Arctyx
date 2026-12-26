Class Item
{
	UInt_64 value
	Bool flag

	Item()
	{
		this->value = 0
		this->flag = False
	}

	UInt_64 Get()
	{
		Return this->value
	}

	Void Set(UInt_64 v)
	{
		this->value = v
	}
}

Class Holder
{
	Item *items

	Holder()
	{
		this->items = New Item[2]
	}

	~Holder()
	{
		DelArr this->items
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Item *items = New Item[3]
	items[0].value = 7
	items[1].value = 11
	items[2].flag = True

	If (items[0].value != 7)
		Return 1
	If (items[1].value != 11)
		Return 2
	If (!items[2].flag)
		Return 3
	If (items[0].flag)
		Return 4

	UInt_64 i = 1
	items[i].value = items[0].value + 5
	If (items[1].value != 12)
		Return 5

	items[1].value += 3
	If (items[1].value != 15)
		Return 6

	If (items[1].Get() != 15)
		Return 7
	items[2].Set(21)
	If (items[2].Get() != 21)
		Return 8

	Holder h
	h.items[0].value = 4
	h.items[1].value = 8
	If (h.items[0].value != 4)
		Return 9
	If (h.items[1].Get() != 8)
		Return 10

	DelArr items
	Return 0
}
