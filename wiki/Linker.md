# Linker

After compilation, ArctyxTools links the unit. The linker is built into the same executable. There is no separate link step for ordinary use.

## Executables

| Target | Output |
| --- | --- |
| Linux | ELF64 executable. Static when the program has no `Extern` imports. Dynamic when it imports from a shared library. |
| Windows | PE32+ executable. Always imports `ExitProcess` from `kernel32.dll`. Other `Extern` DLLs are imported as needed. |
| macOS | Mach-O 64-bit executable. `Extern` dylibs are imported as needed. |

Linux executables without `Extern` imports are freestanding ELF images. They use syscalls for process exit after `Main` returns.

Windows executables call `Main`, then `ExitProcess` with the returned code.

macOS executables call `Main`, then the Darwin exit syscall.

## Shared libraries

`--shared` writes:

| Target | Output |
| --- | --- |
| Linux | ELF shared object with exported symbols and an `.arctyx` metadata section |
| Windows | PE DLL with exports and Arctyx metadata |
| macOS | Mach-O dylib with exported symbols and an `__arctyx` metadata section |

## Static libraries

`--library` writes an `.arclib` file. See [Includes and Libraries](Includes-and-Libraries.md).

## Relocations

The compiler records:

- `CALL_REL32` for calls
- `ABS64` for absolute addresses used by globals, `FnAddr`, and `DataAddr`

The linker patches those sites after it assigns final addresses.

x64 Windows PE files that contain `ABS64` sites also receive a `.reloc` section and PE base relocations, so the image can load with ASLR.

AArch64 Windows PE files patch absolute addresses as `MOVZ`/`MOVK` sequences. Those images load at the preferred image base.

## Fixed data addresses

Generated code uses a platform data base:

| Target | Data base |
| --- | --- |
| Linux | `0x402000` plus any linked library data |
| Windows | `0x140005000` plus any linked library data |
| macOS | `0x100002000` plus any linked library data |

Windows PE keeps `.data` at RVA `0x5000`. If `.text` and `.rdata` grow past that RVA, the linker reports that the image is too large for the fixed data layout.

## Debug information

`-g` / `--debug` adds DWARF sections:

- `.debug_abbrev`
- `.debug_info`
- `.debug_str`
- `.debug_line`

Line maps follow `#include` expansion back to the original files.

## Common linker errors

| Message | Meaning |
| --- | --- |
| `Linker Error: .text section is empty.` | No code was generated. |
| `Linker Error: unresolved symbol "...".` | A call or address refers to a symbol that was never defined or imported. |
| `Linker Error: Windows PE requires at least ExitProcess / kernel32 imports.` | The Windows runtime import table is missing. |
| `Linker Error: PE .text/.rdata too large for fixed .data RVA 0x5000.` | The Windows image exceeded the current PE layout. |
| `ArctyxLib: bad magic.` | The `.arclib` file is not an Arctyx library. |
| `ArctyxLib: unsupported version.` | The `.arclib` version is newer than the reader. |
