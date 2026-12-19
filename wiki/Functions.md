# Functions

## Declaration and definition

```text
UInt_64 Add(UInt_64 a, UInt_64 b)
{
	Return a + b
}

Void Clear()
{
	Return
}

UInt_64 *Make()
{
	UInt_64 *n = New UInt_64(1)
	Return n
}
```

The header ends with `)`. The body brace is on the next line.

A function may be called before its definition in the same unit. The compiler registers declarations first, then compiles bodies.

## Parameters

```text
UInt_64 Sum(UInt_64 a, UInt_64 b, UInt_64 *out)
{
	*out = a + b
	Return a + b
}
```

Parameters may be primitives, pointers, class types, or `Move` sources. `const` may precede a parameter type.

Arguments past the register limit are passed on the stack. Methods and constructors also receive `this`.

## Return values

A function returns one type, a pointer, `Void`, a class object, or several values.

Class returns use a hidden result object. The caller receives the constructed value.

## Multiple return values

```text
UInt_64, UInt_64 Pair(UInt_64 a, UInt_64 b)
{
	Return a, b
}

UInt_64 x, y = Pair(10, 20)
a, b = Pair(3, 4)
```

The right-hand side of a multi-value assignment must be a function call. The destination count must match the function's return count.

A multi-return function can forward another multi-return call:

```text
UInt_64, UInt_64 Forward(UInt_64 a, UInt_64 b)
{
	Return Pair(a, b)
}
```

Return values may mix types:

```text
Float_64, UInt_64 Mixed(Float_64 x, UInt_64 n)
{
	Return x, n
}

UInt_64, Bool Peekish(UInt_64 v)
{
	If (v == 0)
		Return 0, False
	Return v, True
}

UInt_64 word, Bool ok = Peekish(7)
```

On x64, up to 9 return values travel in registers. Further values use a hidden result buffer. On AArch64 the register count is 8.

`Extern` functions use the platform ABI and return a single value.

## Static locals

```text
UInt_64 Bump()
{
	Static UInt_64 n = 0
	n = n + 1
	Return n
}
```

A `Static` local is initialized once and keeps its value across calls. See [Visibility, Static, and Const](Visibility-Static-and-Const.md).

## Recursion and nested calls

Calls may nest. Arguments are evaluated and spilled so later argument evaluation can reuse registers safely.

## Function addresses

```text
UInt_64 addr = FnAddr(Add)
```

`FnAddr` yields the absolute address of a function. See [Foreign Functions](Foreign-Functions.md).

## Visibility

A file-scope function is public by default. `Priv` keeps it inside the defining unit. See [Visibility, Static, and Const](Visibility-Static-and-Const.md).
