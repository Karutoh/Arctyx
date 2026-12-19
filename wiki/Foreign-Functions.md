# Foreign Functions

## Extern

`Extern` declares a function implemented by a native library. The call uses the platform C ABI.

```text
Extern "kernel32.dll" UInt_64 GetStdHandle(UInt_32 nStdHandle)
Extern "libc.so.6" UInt_64 getpid()
Extern UInt_64 helper(UInt_64 n)
```

The optional string is the library name. On Linux that name is typically a `.so`. On Windows it is a DLL. On macOS it is a dylib.

After the optional library name, the declaration is an ordinary return type, name, and parameter list. The header ends with `)`. `Extern` declarations have no Arctyx body.

`Extern` functions return a single value. A multi-return `Extern` is an error.

Linux executables that contain library `Extern` imports are linked as dynamic ELF images. Windows and macOS executables import the named libraries.

## Syscall

```text
UInt_64 n = Syscall(1, 1, data, size)
```

The first argument is the syscall number. Up to six further arguments are passed. The result is the kernel return value.

`Syscall` is available for `--target linux` and `--target macos`. A Windows target rejects it:

```text
Syscall is only available for --target linux or macos.
```

Syscall numbers and argument meanings belong to the target kernel. Linux x64, Linux AArch64, and Darwin use different numbers.

On x64 Linux the compiler places the number and arguments in the Linux syscall registers. On AArch64 Linux the number goes in `x8`. On AArch64 Darwin the number goes in `x16`.

## FnAddr

```text
UInt_64 p = FnAddr(Add)
```

`FnAddr(FunctionName)` yields the absolute address of an Arctyx function. This is used for callbacks that expect a raw function pointer.

## DataAddr

```text
UInt_64 p = DataAddr(counter)
```

`DataAddr(global)` yields the absolute address of a `.data` variable.

## ABI summary

See [Runtime and ABI](Runtime-and-ABI.md) for argument registers and calling conventions.
