#include "std/Console.arc"

Namespace ehs
{
	Namespace test
	{
		UInt_64 c = 100

		Class Animal
		{
			Bool alive

			Animal(Const Bool alive)
			{
				this->alive = alive
			}
		}

		Class Dog : Animal
		{
			Bool loyal

			Dog(Const Bool loyal)
			{
				this->loyal = loyal
				this->alive = True
			}
		}

		Class Bar
		{
			Bool enabled

			Bar(Const Bool enabled)
			{
				this->enabled = enabled
			}
		}

		Bool IsTrue()
		{
			Return True
		}

		Bool a = True
		Bool b = False

		Struct Test
		{
			Bool a;
			Bool b;
		}
	}
}

UInt_8 Main(Const Char_8 *args)
{
	Char_8 hello[] = "Hello, fucking world!"
	ehs::Console::WriteLn(hello, 21)

	Dog *dog = New Dog(true)
	Animal *animal = dog
	Bool isAnimal = IsA(animal, Animal)
	Bool isDog = IsA(animal, Dog)
	Bool isBar = IsA(animal, Bar)
	UInt_64 dogType = TypeOf(dog)

	UInt_8 poly = 0
	If (isAnimal)
		++poly
	If (isDog)
		++poly
	If (isBar)
		++poly

	Del dog

	UInt_8 *buf = New UInt_8[4]
	*buf = 10
	buf[1] = 0
	buf[2] = 20
	buf[3] = 0
	UInt_8 b0 = *buf
	UInt_8 b1 = buf[2]
	UInt_8 sum = b0 + b1
	UInt_8 prod = b0 * 2
	Bool cmp = sum >= 30 && prod == 20

	UInt_16 *words = (UInt_16 *)buf
	UInt_16 w0 = *words
	UInt_16 w1 = words[1]
	UInt_8 castOk = 0
	If (w0 == 10)
		++castOk
	If (w1 == 20)
		++castOk

	UInt_8 i = 0
	While (i < 3)
	{
		++i
		sum = sum + 1
	}

	DelArr buf

	Bar bar(true)
	bar.enabled = False

	UInt_8 test = 5, a = 2
	test = test + 25
	test = test + a
	++test
	a++

	If (test < a || cmp)
		++test

	test = test + castOk

	Char_8 prompt[] = "Enter text: "
	ehs::Console::Write(prompt, 12)

	Char_8 input[32]
	UInt_64 n = ehs::Console::Read(input, 31)

	Char_8 prefix[] = "You wrote: "
	ehs::Console::Write(prefix, 11)
	ehs::Console::WriteLn(input, n)

	Return test
}
