# Arctyx Wiki

This wiki documents **ArctyxTools**, the Arctyx compiler and linker, and the **Arctyx language**.

The standard support library is under development and is omitted from this wiki.

## Toolchain

- [Building](Building.md)
- [Compiler Usage](Compiler-Usage.md)
- [Targets and Source Files](Targets-and-Source-Files.md)
- [Includes and Libraries](Includes-and-Libraries.md)
- [Linker](Linker.md)

## Language

- [Language Overview](Language-Overview.md)
- [Lexical Structure](Lexical-Structure.md)
- [Types](Types.md)
- [Variables, Pointers, and Arrays](Variables-Pointers-and-Arrays.md)
- [Operators and Expressions](Operators-and-Expressions.md)
- [Control Flow](Control-Flow.md)
- [Functions](Functions.md)
- [Classes](Classes.md)
- [Structs](Structs.md)
- [Visibility, Static, and Const](Visibility-Static-and-Const.md)
- [Memory and Heap](Memory-and-Heap.md)
- [Templates and Aliases](Templates-and-Aliases.md)
- [Move, Copy, and Operator Overloads](Move-Copy-and-Operators.md)
- [Namespaces and Enums](Namespaces-and-Enums.md)
- [Reflection](Reflection.md)
- [Foreign Functions](Foreign-Functions.md)
- [Runtime and ABI](Runtime-and-ABI.md)
- [Diagnostics](Diagnostics.md)
- [Current Limits](Current-Limits.md)

## Quick compile

Flags come before the input path. The output path is positional.

```bash
export LD_LIBRARY_PATH="$PWD/build:$LD_LIBRARY_PATH"
./build/ArctyxTools --arch x64 --target linux --heap /path/to/Heap Main.arc Main
```

An executable needs a global `Main` function. Programs that use `New`, `Del`, or `DelArr` need a heap unit that defines `OperatorNew`, `OperatorDelete`, and `OperatorDeleteArray`.
