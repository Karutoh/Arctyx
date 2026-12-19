# Variables, Pointers, and Arrays

## Locals

```text
UInt_64 n = 4
UInt_64 m
Float_64 x = 1.5
Bool ok = True
```

A local may be declared with or without an initializer. Locals are scoped to the block that declares them. A later local with the same name in an outer block is a different slot.

Several locals of the same type may share a declaration:

```text
UInt_8 test = 5, a = 2
```

## Globals

```text
UInt_64 counter = 0
Float_64 g = 1.5
UInt_8 table[4] = {10, 20, 30, 40}
```

Globals live in `.data`. A `Const` global with a literal initializer becomes an immediate constant.

## Pointers

```text
UInt_64 value = 10
UInt_64 *p = &value
UInt_64 n = *p
*p = 20
```

`&` takes the address of a local or global. `*` loads or stores through a pointer.

Member access on a pointer uses `->`. Member access on an object uses `.`:

```text
Box *heap = New Box()
heap->value = 4
Box local(4)
local.value = 4
```

## Arrays and indexing

```text
Char_8 buf[4]
buf[0] = 65
UInt_64 idx = 0
buf[idx + 1] = 66
UInt_8 b = buf[2]
```

The index may be an expression. Indexing scales by the element size.

A pointer also supports indexing:

```text
UInt_8 *heap = New UInt_8[4]
heap[1] = 7
```

## Address of a local for out-parameters

```text
Void Fill(UInt_64 *out)
{
	*out = 300
	Return
}

UInt_64 Addr()
{
	UInt_64 x = 0
	Fill(&x)
	Return x
}
```

## Uninitialized storage

A declaration without an initializer leaves the storage as the stack or `.data` provides it. The compiler currently emits no implicit zeroing for ordinary uninitialized locals.

## Lifetime of string-initialized locals

```text
Char_8 *Name()
{
	Char_8 text[] = "x64"
	Return text
}
```

String-initialized local arrays are stored in `.data`, so returning their address remains valid after the function returns.
