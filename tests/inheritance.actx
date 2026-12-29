UInt_64 constructed = 0
UInt_64 destroyed = 0

Class Animal
{
	UInt_64 tag

	Animal()
	{
		this->tag = 7
		constructed = constructed + 1
	}

	Animal(UInt_64 v)
	{
		this->tag = v
		constructed = constructed + 10
	}

	~Animal()
	{
		destroyed = destroyed + 1
	}

	Virt UInt_64 Eat()
	{
		Return 1
	}

	Virt UInt_64 Eat(UInt_64 n)
	{
		Return n + 10
	}

	Virt UInt_64 Tag()
	{
		Return this->tag
	}

	UInt_64 Name()
	{
		Return 1
	}
}

Class Dog : Animal
{
	UInt_64 loyal

	Dog()
	{
		this->loyal = 3
	}

	Dog(UInt_64 v)
	{
		Animal(v)
		this->loyal = 4
	}

	~Dog()
	{
		destroyed = destroyed + 10
	}

	UInt_64 Eat()
	{
		Return 9
	}

	UInt_64 Eat(UInt_64 a, UInt_64 b)
	{
		Return a + b
	}

	Virt UInt_64 Tag()
	{
		Return this->tag + this->loyal
	}

	UInt_64 Name()
	{
		Return 2
	}

	UInt_64 InheritedEat()
	{
		Return Eat()
	}

	UInt_64 BaseEat()
	{
		Return Animal::Eat()
	}
}

Class Pup : Dog
{
}

Class Beast
{
	Virt UInt_64 Eat() = Null
}

Class Hound : Beast
{
	UInt_64 Eat()
	{
		Return 4
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Dog d()
	If (constructed != 1)
		Return 1
	If (d.tag != 7)
		Return 2
	If (d.loyal != 3)
		Return 3
	If (d.Eat() != 9)
		Return 4
	If (d.Eat(2) != 12)
		Return 5
	If (d.Eat(2, 3) != 5)
		Return 6
	If (d.Tag() != 10)
		Return 7
	If (d.Name() != 2)
		Return 27
	If (d.InheritedEat() != 9)
		Return 18
	If (d.BaseEat() != 1)
		Return 19

	Dog *dp = &d
	Animal *a = dp
	If (a->Eat() != 9)
		Return 8
	If (a->Tag() != 10)
		Return 9
	If (a->Name() != 1)
		Return 28
	If (a->tag != 7)
		Return 10
	If (a->Eat(2) != 12)
		Return 21

	Animal *jake = New Dog()
	If (jake->Eat() != 9)
		Return 22
	If (jake->Eat(2) != 12)
		Return 23
	If (jake->Tag() != 10)
		Return 24
	Del jake

	constructed = 0
	Dog e(9)
	If (constructed != 10)
		Return 11
	If (e.tag != 9)
		Return 12
	If (e.loyal != 4)
		Return 13

	constructed = 0
	Pup p()
	If (constructed != 1)
		Return 14
	If (p.tag != 7)
		Return 15
	If (p.Eat() != 9)
		Return 16
	If (p.Eat(2, 3) != 5)
		Return 17

	Pup *pp = &p
	Animal *pa = pp
	If (pa->Eat() != 9)
		Return 25
	If (pa->Tag() != 10)
		Return 26

	Hound hound()
	If (hound.Eat() != 4)
		Return 29
	Beast *beast = &hound
	If (beast->Eat() != 4)
		Return 30
	Beast *heapBeast = New Hound()
	If (heapBeast->Eat() != 4)
		Return 31
	Del heapBeast

	Return 0
}
