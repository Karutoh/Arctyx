# Language Overview

Arctyx is a compiled systems language with classes, pointers, templates, and manual heap allocation.

## Source files

Source files use the `.arc` extension. A program is a set of declarations: functions, classes, structs, enums, namespaces, globals, and directives.

## Entry point

An executable starts at a global function named `Main`:

```text
UInt_8 Main()
{
	Return 0
}
```

or:

```text
UInt_8 Main(const Char_8 *args)
{
	Return 0
}
```

`Main` must be declared outside any namespace. The value it returns is the process exit code.

## Declarations

Declarations are public by default. Mark a declaration `Priv` or `Prot` to restrict access. `Pub` is rejected.

Function, method, class, struct, and namespace bodies open with `{` on the line after the header:

```text
UInt_64 Add(UInt_64 a, UInt_64 b)
{
	Return a + b
}
```

A function header must end with `)`. The body brace belongs on the following line.

## Values and memory

- Primitives have fixed widths.
- Pointers are written `T *`.
- Local arrays live on the stack.
- `New` allocates from the heap unit.
- `Del` and `DelArr` release heap objects.

See [Memory and Heap](Memory-and-Heap.md).

## Control flow

`If`, `Elif`, `Else`, `While`, `For`, `Break`, `Continue`, and `Return` are the control-flow keywords. Keywords are case-insensitive, so `if` and `If` are the same.

## Types with behavior

- `Class` supports methods, constructors, inheritance, reflection, and operator overloads.
- `Struct` groups fields.
- `Enum` defines named `UInt_64` constants.
- Templates generate classes, structs, and functions for concrete type arguments.
- `Alias` names a class template instantiation.

## Interop

- `Extern` declares a C ABI function from a native library.
- `Syscall` issues a kernel call on Linux and macOS.
- `FnAddr` and `DataAddr` produce absolute addresses.

## What the language leaves to the machine

Arctyx lets the CPU perform wrapping signed arithmetic, out-of-range indexing, shifts, and null dereference as the hardware does. Bounds checks and overflow traps are omitted so the generated code stays close to the instruction stream.

See [Current Limits](Current-Limits.md) for features that are still incomplete.
