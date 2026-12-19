# Runtime and ABI

Arctyx functions use the native calling convention of the target.

## x64 System V

Used by `--target linux` and `--target macos` with `--arch x64`.

| Role | Registers |
| --- | --- |
| Integer / pointer arguments | `rdi`, `rsi`, `rdx`, `rcx`, `r8`, `r9`, then the stack |
| First return value | `rax` |
| Further return values | `rdx`, `rcx`, `rsi`, `rdi`, `r8`, `r9`, `r10`, `r11` |
| Syscall number | `rax` |
| Syscall arguments | `rdi`, `rsi`, `rdx`, `r10`, `r8`, `r9` |

## x64 Microsoft

Used by `--target windows` with `--arch x64`.

| Role | Registers |
| --- | --- |
| Integer / pointer arguments | `rcx`, `rdx`, `r8`, `r9`, then the stack |
| Shadow space | 32 bytes reserved by the caller |
| First return value | `rax` |

Calls reserve the Win64 shadow space. `Extern` functions and Arctyx functions on Windows both use this convention.

## AArch64

Used by `--arch aarch64` on Linux, Windows, and macOS.

| Role | Registers |
| --- | --- |
| Integer / pointer arguments | `x0`–`x7`, then the stack |
| Return values | `x0`–`x7` |
| Linux syscall number | `x8` |
| Darwin syscall number | `x16` |

## Hidden arguments

- Instance methods and constructors receive `this` as an argument.
- A function that returns a class object receives a hidden result pointer.
- Multi-return values beyond the register set are written through a hidden buffer.

## Process start and exit

The linker writes a small entry stub:

1. Call `Main`.
2. Exit with the value `Main` returned.

Linux uses the `exit` syscall. macOS uses the Darwin `exit` syscall. Windows calls `ExitProcess`.

## Heap calls

`New` calls `OperatorNew` with the rounded size in the first argument register. `Del` and `DelArr` pass the pointer in the first argument register.

## Object format notes

Linux images use fixed virtual addresses for `.text` and `.data`. Windows x64 images use a preferred image base of `0x140000000` and emit base relocations when absolute addresses are present. macOS images use a fixed data base in the current linker.

See [Linker](Linker.md).
