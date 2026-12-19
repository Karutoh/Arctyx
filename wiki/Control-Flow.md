# Control Flow

Keywords are case-insensitive.

## If, Elif, Else

```text
If (n == 1)
{
	Return 1
}
Elif (n == 2)
{
	Return 2
}
Else
{
	Return 0
}
```

The condition is written in parentheses. The body may be a braced block or a single following statement:

```text
If (n == 0)
	Return 1
```

`Elif` and `Else` attach to the preceding `If` or `Elif`. Nested `If` statements are allowed.

## While

```text
UInt_64 i = 0
While (i < 3)
{
	++i
}
```

The body may also be a single statement.

## For

```text
UInt_64 sum = 0
For (UInt_64 i = 0; i < 10; ++i)
{
	If (i == 3)
		Continue
	If (i == 8)
		Break
	sum = sum + i
}
```

A `For` header has three clauses separated by `;` inside the parentheses:

1. initializer
2. condition
3. step

Any clause may be empty in the usual C-style pattern, as long as the two `;` separators remain.

## Break and Continue

`Break` leaves the nearest `While` or `For`. `Continue` skips to the next iteration. `Continue` in a `For` loop runs the step clause before the next condition check.

`Break` or `Continue` outside a loop is an error.

## Return

```text
Return
Return 0
Return a, b
```

`Return` with no value is for `Void` functions. `Return` with one value is the ordinary function result. `Return` with several values matches a multi-return signature.

A function that returns several values must return that same count. A function with one return type rejects a multi-value `Return`.
