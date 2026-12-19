# Memory and Heap

Arctyx uses manual allocation. `New` asks the heap unit for storage. `Del` and `DelArr` return that storage.

## Heap unit contract

The compiler loads a heap unit for executables and shared libraries. That unit must define:

```text
UInt_64 OperatorNew(UInt_64 size)
{
	...
}

Void OperatorDelete(UInt_64 ptr)
{
	...
}

Void OperatorDeleteArray(UInt_64 ptr)
{
	...
}
```

The compiler looks up those functions as `ehs::Heap::OperatorNew`, `Heap::OperatorNew`, or `OperatorNew`, and the same pattern for the delete operators.

`--heap` selects the unit. Filename tags apply. See [Compiler Usage](Compiler-Usage.md).

If `OperatorNew` is missing, compilation fails with `Heap OperatorNew not found.` The same form is used for the delete operators.

Library mode (`--library`) skips the heap unit.

## New

```text
UInt_64 *n = New UInt_64
UInt_64 *z = New UInt_64(1)
UInt_8 *buf = New UInt_8[4]
UInt_8 *filled = New UInt_8[] = {1, 2, 3}
Box *box = New Box()
Box *made = New Box(4)
```

`New Type` allocates one object. `New Type(value)` allocates a primitive and stores the initializer. `New Type[count]` allocates an array. `New Class(...)` allocates a class, writes the type id, and runs the constructor.

The size passed to `OperatorNew` is the object or array size, rounded up to a multiple of 16.

## Del and DelArr

```text
Del n
Del box
DelArr buf
```

`Del` calls `OperatorDelete`. `DelArr` calls `OperatorDeleteArray`. The operand must be a local pointer.

`Del` and `DelArr` do not clear the pointer. Using the pointer after release is left as ordinary memory access.

## Stack allocation

Locals, parameters, and local arrays live on the stack for the lifetime of the function. Returning the address of an ordinary stack local is unsafe. String-initialized local arrays are an exception because they live in `.data`.

## Globals

Globals live in `.data` for the lifetime of the program.

## What the heap unit owns

The language does not prescribe the allocator algorithm. The heap unit implements `OperatorNew` and the delete operators for the target OS. Allocation failure is reported by whatever value that unit returns, typically 0.
