# ArctyxTools

ArctyxTools is the compiler and linker for the Arctyx language. It builds executables, static `.arclib` libraries, and shared libraries for x64 and AArch64 on Linux, Windows, and macOS.

## Requirements

- CMake 3.18.4 or newer
- A C++20 compiler
- [Event Horizon Suite](https://gitea.eventhorizonstudio.io/SilverMoonStudio/EHS)

On Linux, CMake looks for EHS under `~/.local`. The Linux build also links `xcb`, `xcb-cursor`, `xcb-xfixes`, `xcb-xinput`, `z`, and `asound`.

On Windows, CMake looks for EHS under `%USERPROFILE%/EHS`.

## Build

From the repository root:

```bash
cmake -S . -B build
cmake --build build
```

The binaries and plugins land next to each other:

```
build/ArctyxTools
build/libArctyx.so
build/plugins/architectures/libx64Arch.so
build/plugins/architectures/libaarch64Arch.so
build/plugins/languages/libArctyxLang.so
```

Plugins are loaded from the directory that contains `ArctyxTools`. On Linux, put that directory on `LD_LIBRARY_PATH`:

```bash
export LD_LIBRARY_PATH="$PWD/build:$LD_LIBRARY_PATH"
```

## Usage

Flags come before the input path. The output path is positional.

```text
ArctyxTools [options] <input> [output]
```

| Option | Meaning |
| --- | --- |
| `--arch x64\|aarch64` | Target architecture. Default is `x64`. |
| `--target linux\|windows\|macos` | Target OS. Default is the host OS. |
| `--heap <path>` | Heap unit used by `New`, `Del`, and `DelArr`. Default is `std/Heap`. |
| `--library` | Write a static `.arclib` library. Default output is `out.arclib`. |
| `--shared` | Write a shared library. Default output is `out.so`, `out.dll`, or `out.dylib`. |
| `-g`, `--debug` | Emit debug information. |

With no arguments, the tool compiles `../Main.arc` to `Main`.

### Examples

Linux x64 executable:

```bash
./build/ArctyxTools --heap "$PWD/std/Heap" tests/dialect_limits.arc dialect_limits
```

Windows x64 executable:

```bash
./build/ArctyxTools --arch x64 --target windows --heap "$PWD/std/Heap" tests/dialect_limits.arc dialect_limits.exe
```

Static library, then a program that consumes it:

```bash
./build/ArctyxTools --library --heap "$PWD/std/Heap" tests/templates_lib.arc templates_slot.arclib
./build/ArctyxTools --heap "$PWD/std/Heap" tests/templates_use.arc templates_use
```

Shared library:

```bash
./build/ArctyxTools --shared --heap "$PWD/std/Heap" tests/shared_lib.arc shared_lib.so
```

An executable must have a `Main` function. `New` needs a heap unit, so pass `--heap` with a path the compiler can open.

## Source layout and target files

Request an untagged `.arc` file. ArctyxTools picks the first existing match for the current `--arch` and `--target`:

1. `Name_X64_Linux.arc`
2. `Name_Linux.arc`
3. `Name_X64.arc`
4. `Name.arc`

A tagged file is compiled first. Any symbol that tagged file does not declare is taken from the untagged base file. A request that already includes a tag is loaded as written and must match `--arch` and `--target`.

The same rule applies to `#include` paths and to the heap unit. Compile the tagged std files through the untagged name:

```text
#include "../std/Console.arc"
```

```bash
--heap /path/to/std/Heap
```

`std/` currently provides:

- `Console` — host console I/O
- `Heap` — `OperatorNew`, `OperatorDelete`, and `OperatorDeleteArray`
- `Debug` — debugger helpers for Studio

Windows AArch64 std units still need to be added.

## Directives

```text
#include "path/to/unit.arc"
#library "path/to/unit"
#library "path/to/unit.so"
```

`#include` splices source. `#library` loads a compiled `.arclib`, `.so`, `.dll`, or `.dylib`. Paths are resolved relative to the file that contains the directive. `.arc` and `.arclib` extensions may be omitted.

## Language

Arctyx is an object-oriented systems language with manual heap allocation, classes, templates, and pointer types.

Declarations are public by default. `Priv` is visible in the same class, struct, or translation unit. `Prot` is visible in the class and its derived classes.

### Entry point

```text
UInt_8 Main(const Char_8 *args)
{
	Return 0
}
```

Function and class bodies open with `{` on the next line.

### Types

Primitives: `Bool`, `Byte`, `Char_8`, `Char_16`, `Char_32`, `UInt_8`, `UInt_16`, `UInt_32`, `UInt_64`, `SInt_8`, `SInt_16`, `SInt_32`, `SInt_64`, `Float_32`, `Float_64`, `Void`.

Pointers use `T *`. Arrays use `T name[N]` or `New T[N]`.

### Keywords

`If`, `Elif`, `Else`, `While`, `For`, `Return`, `Break`, `Continue`, `Const`, `Class`, `Struct`, `Prot`, `Priv`, `Static`, `New`, `Del`, `DelArr`, `Enum`, `Namespace`, `Syscall`, `Extern`, `IsA`, `TypeOf`, `FnAddr`, `DataAddr`, `Move`, `Alias`.

Statements end at a newline or `;`. Comments are `//` and `/* */`.

### Classes, heap, and move

```text
Class Box
{
	UInt_64 value

	Box(UInt_64 v)
	{
		this->value = v
	}

	UInt_64 Get()
	{
		Return this->value
	}
}

Box *box = New Box(4)
Del box
```

`Move` marks a move constructor or move-assignment source. Classes may overload operators. `Static` locals persist across calls. `Static` members belong to the class. `Const` values cannot be assigned after initialization. Instance `Const` fields may be set in a constructor.

### Templates and aliases

```text
Class Box<T>
{
	T value
}

T Max<T>(T a, T b)
{
	If (a > b)
		Return a
	Return b
}

Alias Box64 = Box<UInt_64>
```

`Alias` names a template instantiation. Use it only for templates, and declare the alias with the owning template. Static libraries store template source so a consumer can instantiate new type arguments.

### Multi-return

```text
UInt_64, UInt_64 Pair(UInt_64 a, UInt_64 b)
{
	Return a, b
}

UInt_64 x, y = Pair(10, 20)
```

### Libraries and FFI

`--library` writes `.arclib`. `--shared` writes a native shared library and embeds Arctyx metadata so another Arctyx program can `#library` it.

`Extern "lib"` calls a C ABI export. `Syscall` is available on Linux and macOS.

## Tests

`tests/` contains language and library programs. Compile them from the repository root so `#include` and `--heap` resolve:

```bash
./build/ArctyxTools --heap "$PWD/std/Heap" tests/vis_static_const.arc vis_static_const
./vis_static_const
```

`tests/alias_bad_prim.arc` and `tests/move_copy_error.arc` check that invalid programs are rejected at compile time.

## Layout

```text
include/     Public headers
src/         Compiler, linker, architecture plugins, language plugin
std/         Standard library sources
tests/       Language and library tests
Main.arc     Sample program
```

## License

This project is licensed under the GNU General Public License v3. See [LICENSE](LICENSE).
