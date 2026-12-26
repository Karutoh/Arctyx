Class Inner
{
	UInt_64 value

	Inner()
	{
		this->value = 4
	}
}

Class Outer
{
	Inner inner

	Outer()
	{
	}
}

Outer MakeOuter()
{
	Outer o
	Return o
}

Class Bag
{
	UInt_64 a
	UInt_64 b

	Bag()
	{
		this->a = 10
		this->b = 20
	}

	UInt_64 *[](UInt_64 i)
	{
		If (i == 0)
			Return &this->a
		Return &this->b
	}
}

Class RefBag
{
	UInt_64 a
	UInt_64 b

	RefBag()
	{
		this->a = 10
		this->b = 20
	}

	UInt_64 &[](UInt_64 i)
	{
		If (i == 0)
			Return this->a
		Return this->b
	}
}

UInt_64 Add(UInt_64 a, UInt_64 b = 5)
{
	Return a + b
}

Void Inc(UInt_64 &n)
{
	n = n + 1
}

Class Slot<UInt_64 N>
{
	UInt_64 Get()
	{
		Return N
	}
}

Interface Named
{
	Virt UInt_64 Id() = Null
}

Interface Tagged
{
	Virt UInt_64 Tag() = Null
}

Class Dog : Named, Tagged
{
	UInt_64 Id()
	{
		Return 9
	}

	UInt_64 Tag()
	{
		Return 3
	}
}

UInt_64 Twice(UInt_64 n)
{
	Return n + n
}

UInt_8 Main(Const Char_8 *args)
{
	If (0x10 != 16)
		Return 1
	If (0b1010 != 10)
		Return 2

	Char_8 ch = 'A'
	If (ch != 65)
		Return 3
	If (Add('A') != 70)
		Return 4

	If (Sizeof(UInt_64) != 8)
		Return 5
	If (Sizeof(Char_8) != 1)
		Return 6
	If (Sizeof(UInt_64 *) != 8)
		Return 7

	UInt_64 bits = 0
	If (~bits != 18446744073709551615)
		Return 8

	UInt_64 t = 1 ? 7 : 9
	If (t != 7)
		Return 9
	t = 0 ? 7 : 9
	If (t != 9)
		Return 10

	Char_8 *s = "hi"
	If (s[0] != 104)
		Return 11
	If (s[1] != 105)
		Return 12

	If (Add(4) != 9)
		Return 13
	If (Add(4, 1) != 5)
		Return 14

	Outer o
	If (o.inner.value != 4)
		Return 15
	o.inner.value = 8
	If (o.inner.value != 8)
		Return 16
	If (MakeOuter().inner.value != 4)
		Return 17

	Bag bag
	If (bag[0] != 10)
		Return 18
	If (bag[1] != 20)
		Return 19
	bag[1] = 33
	If (bag[1] != 33)
		Return 20

	Bag *heap = New Bag()
	If (heap->a != 10)
		Return 21
	Del heap

	UInt_64 nums[3] = {1, 2, 3}
	UInt_64 sum = 0
	For (UInt_64 n : nums)
	{
		sum = sum + n
	}
	If (sum != 6)
		Return 22
	If (Sizeof(nums) != 24)
		Return 29
	If (nums.Length != 3)
		Return 30

	Inner items[2]
	If (items[0].value != 4)
		Return 23
	items[1].value = 11
	If (items[1].value != 11)
		Return 24
	UInt_64 itemSum = 0
	For (Inner it : items)
		itemSum = itemSum + it.value
	If (itemSum != 15)
		Return 31

	UInt_64 x = 3
	Inc(x)
	If (x != 4)
		Return 25
	UInt_64 &r = x
	r = 12
	If (x != 12)
		Return 26

	Slot<7> slot
	If (slot.Get() != 7)
		Return 27

	Dog d
	Named *p = &d
	If (p->Id() != 9)
		Return 28
	Tagged *tp = &d
	If (tp->Tag() != 3)
		Return 32

	RefBag rb
	If (rb[0] != 10)
		Return 33
	rb[1] = 44
	If (rb[1] != 44)
		Return 34

	UInt_64 *heapNums = New UInt_64[3]
	heapNums[0] = 1
	heapNums[1] = 2
	heapNums[2] = 3
	If (heapNums.Length != 3)
		Return 35
	UInt_64 heapSum = 0
	For (UInt_64 n : heapNums)
		heapSum = heapSum + n
	DelArr heapNums
	If (heapSum != 6)
		Return 36

	UInt_64 fp = FnAddr(Twice)
	If (fp(4) != 8)
		Return 37
	UInt_64 (*typed)(UInt_64 n) = FnAddr(Twice)
	If (typed(5) != 10)
		Return 38

	Return 0
}
