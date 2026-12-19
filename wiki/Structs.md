# Structs

A struct groups fields:

```text
Struct Point
{
	UInt_64 x
	UInt_64 y
}
```

The struct header is followed by `{` on the next line.

Structs do not receive the class type-id word. Field layout follows size alignment.

`Priv` and `Prot` may be written on struct members. `Prot` is valid only on class or struct members.

Class features such as constructors, methods, inheritance, `IsA`, and operator overloads belong to `Class`. Prefer `Class` when the type needs behavior.

Struct support is narrower than class support. See [Current Limits](Current-Limits.md).
