# Move, Copy, and Operator Overloads

## Copy

If a class has no user-defined move, assigning or initializing one object from another copies the object bytes, unless a copy constructor or copy assignment is defined.

```text
Pair t = s
```

## Move constructors

A move constructor takes `Move` and the class pointer. `Move` supplies the address of the source object. The constructor receives that address as a pointer and dereferences it:

```text
Class Buf
{
	UInt_64 len

	Buf(UInt_64 n)
	{
		this->len = n
	}

	Buf(Move Buf *src)
	{
		this->len = src->len
		src->len = 0
	}
}

Buf a(4)
Buf b(Move a)
```

After the move, `a` is left in the state the constructor wrote. The usual pattern zeros the source fields.

`Move` in a constructor call is explicit:

```text
Buf b(Move a)
```

## Move assignment

```text
Void =(Move Buf *src)
{
	this->len = src->len
	src->len = 0
}

c = Move b
```

## Implicit move

The compiler moves when it can prove the source is a temporary:

```text
Buf Make(UInt_64 n)
{
	Buf t(n)
	Return t
}

Buf d = Make(7)
d = Make(9)
```

Returning a class object and assigning from a call both use move when a move constructor or move assignment exists. If the class has no user move, the compiler moves by copying the bytes and zeroing the source.

## Copy after a user move

If a class defines a move and defines no copy constructor or copy assignment, copying a named object is an error:

```text
Cannot copy Buf; the class defines a move and no copy.
Cannot copy-assign Buf; the class defines a move and no copy.
```

Use `Move` for named objects, or add a copy constructor and copy assignment.

## Default move

`Buf z(Move y)` works even when the class has no move constructor. The compiler transfers the bytes and zeros the source.

## Operator overloads

A class may overload these operators:

`=`, `+`, `-`, `*`, `/`, `%`, `<`, `>`, `<=`, `>=`, `==`, `!=`, `&&`, `||`, `&`, `|`, `^`, `<<`, `>>`, `++`, `--`

```text
Class Buf
{
	UInt_64 Len()
	{
		Return this->len
	}

	UInt_64 +(Buf *other)
	{
		Return this->len + other->len
	}

	Bool ==(Buf *other)
	{
		If (this->len == other->len)
			Return True
		Return False
	}
}

If (c + d == 13)
	Return 0
```

The method name is the operator. The left operand is `this`. The right operand is the parameter, typically a pointer to the other object.

Assignment may be overloaded in both copy and move form:

```text
Void =(Buf *src)
{
	...
}

Void =(Move Buf *src)
{
	...
}
```

## Overload selection

A named right-hand object uses the copy operator when one exists. `Move` or a temporary uses the move operator. If only one assignment operator exists, the compiler uses the available match when the rules above allow it.
