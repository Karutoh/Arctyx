# Classes

## Declaration

```text
Class Box
{
	UInt_64 value

	Box(UInt_64 v)
	{
		this->value = v
	}

	UInt_64 Get()
	{
		Return this->value
	}
}
```

The class header is followed by `{` on the next line. Members, constructors, methods, and operator overloads live in the class body.

## Object layout

A class object begins with an 8-byte type id. Fields follow, aligned to their size. Inherited fields keep the parent layout, including the parent's type-id word, and derived fields are appended.

`New Box(...)` allocates the class size, stores the type id, and runs the matching constructor.

A stack object is constructed with the class name as the type:

```text
Box local(4)
```

The compiler zeros the object, stores the type id, and calls the constructor.

## Constructors

A constructor has the class name and a parameter list. Overloads are distinguished by parameter types and by `Move`.

```text
Box()
{
}

Box(UInt_64 v)
{
	this->value = v
}

Box(Move Box *src)
{
	this->value = src->value
	src->value = 0
}
```

If no constructor matches the arguments, compilation fails.

`this` is a pointer to the object. Fields are written as `this->field` or, inside the class, by the field name.

## Methods

```text
UInt_64 Get()
{
	Return this->value
}

Static UInt_64 Count()
{
	Return count
}
```

An instance method receives `this`. A `Static` method has no `this` and is called on the class or on an object:

```text
Box.Count()
box->Count()
```

A method call needs an object, except for `Static` methods called through the class name.

## Inheritance

```text
Class Animal
{
	Bool alive
}

Class Dog : Animal
{
	Bool loyal

	Dog()
	{
		this->alive = True
		this->loyal = True
	}
}
```

A derived class has one parent. A derived pointer may be stored in a parent pointer. `IsA` walks the type id against the class and its descendants. See [Reflection](Reflection.md).

## Access

Members are public by default. `Priv` is visible only inside the class. `Prot` is visible inside the class and its derived classes. See [Visibility, Static, and Const](Visibility-Static-and-Const.md).

## Heap and stack

```text
Box *heap = New Box(4)
heap->Get()
Del heap

Box stack(4)
stack.Get()
```

`Del` releases a heap object through the heap unit. Stack objects end with the function.

## Class values

A class object can be initialized from another object, from `Move`, or from a function that returns the class:

```text
Buf a(4)
Buf b(Move a)
Buf c = Make(7)
c = Make(9)
```

See [Move, Copy, and Operator Overloads](Move-Copy-and-Operators.md).
