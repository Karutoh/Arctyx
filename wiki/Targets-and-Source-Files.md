# Targets and Source Files

ArctyxTools is a cross compiler. The host that builds the toolchain may differ from the architecture and OS of the generated program.

## Supported combinations

| Architecture | Linux | Windows | macOS |
| --- | --- | --- | --- |
| x64 | yes | yes | yes |
| aarch64 | yes | yes | yes |

`--arch` selects the instruction set. `--target` selects the OS, object format, and ABI.

| `--target` | Object format | ABI |
| --- | --- | --- |
| `linux` | ELF | SysV on x64, AAPCS64 on AArch64 |
| `macos` | Mach-O | SysV on x64, AAPCS64 on AArch64 |
| `windows` | PE | Microsoft x64, AAPCS64 on AArch64 |

## Filename tags

Request an untagged `.arc` path. The compiler looks for the first existing file in this order:

1. `Name_X64_Linux.arc` (architecture and OS)
2. `Name_Linux.arc` (OS only)
3. `Name_X64.arc` (architecture only)
4. `Name.arc` (untagged base)

The same rule applies to `#include` paths and to `--heap`.

```text
#include "Unit.arc"
```

For `--arch x64 --target linux`, that include prefers `Unit_X64_Linux.arc`, then `Unit_Linux.arc`, then `Unit_X64.arc`, then `Unit.arc`.

Recognized tags, matched case-insensitively at the end of the stem:

| Tag | Architecture | OS |
| --- | --- | --- |
| `_AARCH64_Linux` | aarch64 | linux |
| `_AARCH64_Windows` | aarch64 | windows |
| `_AARCH64_MacOS` | aarch64 | macos |
| `_X64_Linux` | x64 | linux |
| `_X64_Windows` | x64 | windows |
| `_X64_MacOS` | x64 | macos |
| `_Linux` | any | linux |
| `_Windows` | any | windows |
| `_MacOS` | any | macos |
| `_AARCH64` | aarch64 | any |
| `_X64` | x64 | any |

## Tagged file plus base file

When a tagged file is selected, the compiler parses that file first. Symbols the tagged file does not declare are then taken from the untagged base file, if the base file exists.

Example:

```text
Unit.arc
Unit_X64_Linux.arc
```

`Unit_X64_Linux.arc` can override some functions. Remaining functions still come from `Unit.arc`.

A request that already includes a tag is loaded as written. That tagged name must match `--arch` and `--target`.

## OS path segments

A path that contains a `/linux/`, `/windows/`, or `/macos/` segment is treated as OS-specific. That unit must match `--target`.

## Cross compiling notes

- `Syscall` is available for `--target linux` and `--target macos`.
- Windows programs use `Extern` for system DLLs.
- Linking Windows or macOS output on a Linux host produces a binary for that target. Running it still needs the matching OS or an emulator.
