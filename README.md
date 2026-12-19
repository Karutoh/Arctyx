# ArctyxTools

ArctyxTools is the compiler and linker for the Arctyx language. It builds executables, static `.arclib` libraries, and shared libraries for x64 and AArch64 on Linux, Windows, and macOS.

## Requirements

- CMake 3.18.4 or newer
- A C++20 compiler

Linux and macOS builds use the system C++ compiler. Windows builds use MinGW-w64 UCRT64. MSVC is not supported.

The EHS sources used by the compiler are in `third_party/ehs`.

## Releases

[GitHub Releases](https://github.com/Karutoh/Arctyx/releases) contain prebuilt packages:

- `arctyx-linux-x64.tar.gz`
- `arctyx-linux-aarch64.tar.gz`
- `arctyx-windows-x64.zip`
- `arctyx-macos-arm64.tar.gz`
- `arctyx-macos-x64.tar.gz`

Each archive includes `ArctyxTools`, the compiler library, plugins, and `std/`. Windows packages also include the MinGW runtime DLLs those binaries need.

Extract the archive, then run the tool from that directory. Plugins load from the folder that contains `ArctyxTools`. Pass `--heap` with the packaged heap unit:

```bash
./ArctyxTools --heap "$PWD/std/Heap" path/to/Main.arc Main
```

A tag named `v*` publishes the packages. Pushes and pull requests to `main` build and test the same packages.

On macOS and Linux, Homebrew can install the matching release package:

```bash
brew install karutoh/tap/arctyx
```

That install puts `ArctyxTools` on `PATH`. If `--heap` is omitted, the wrapper uses the packaged heap unit.

## Build

From the repository root:

```bash
cmake -S . -B build
cmake --build build
```

On Windows, configure and build from an MSYS2 UCRT64 shell.

Linux outputs:

```
build/ArctyxTools
build/libArctyx.so
build/plugins/architectures/libx64Arch.so
build/plugins/architectures/libaarch64Arch.so
build/plugins/languages/libArctyxLang.so
```

Windows uses `ArctyxTools.exe`, `libArctyx.dll`, and `.dll` plugins. macOS uses `libArctyx.dylib` and `.dylib` plugins.

Plugins are loaded from the directory that contains `ArctyxTools`. Linux and macOS builds look for the compiler library next to that executable.

To assemble the same layout as a release package:

```bash
bash scripts/package-release.sh build dist/arctyx .
```

## Usage

Flags come before the input path. The output path is positional.

```text
ArctyxTools [options] <input> [output]
```

| Option | Meaning |
| --- | --- |
| `--arch x64\|aarch64` | Target architecture. Default is the host architecture. |
| `--target linux\|windows\|macos` | Target OS. Default is the host OS. |
| `--heap <path>` | Heap unit used by `New`, `Del`, and `DelArr`. Relative paths resolve from the source file. |
| `--library` | Write a static `.arclib` library. Default output is `out.arclib`. |
| `--shared` | Write a shared library. Default output is `out.so`, `out.dll`, or `out.dylib`. |
| `-g`, `--debug` | Emit debug information. |

With no arguments, the tool compiles `../Main.arc` to `Main`.

### Examples

Linux x64 executable:

```bash
./build/ArctyxTools --heap /path/to/Heap tests/dialect_limits.arc dialect_limits
```

Windows x64 executable:

```bash
./build/ArctyxTools --arch x64 --target windows --heap /path/to/Heap tests/dialect_limits.arc dialect_limits.exe
```

Static library, then a program that consumes it:

```bash
./build/ArctyxTools --library --heap /path/to/Heap tests/templates_lib.arc templates_slot.arclib
./build/ArctyxTools --heap /path/to/Heap tests/templates_use.arc templates_use
```

Shared library:

```bash
./build/ArctyxTools --shared --heap /path/to/Heap tests/shared_lib.arc shared_lib.so
```

An executable must have a `Main` function. `New` needs a heap unit, so pass `--heap` with a path the compiler can open. If `--heap` is omitted, the compiler looks for `std/Heap` relative to the source file.

Linux and macOS executables are marked runnable after linking. macOS outputs linked on a Mac host are also ad-hoc signed.

## Source layout and target files

Request an untagged `.arc` file. ArctyxTools picks the first existing match for the current `--arch` and `--target`:

1. `Name_X64_Linux.arc`
2. `Name_Linux.arc`
3. `Name_X64.arc`
4. `Name.arc`

A tagged file is compiled first. Any symbol that tagged file does not declare is taken from the untagged base file. A request that already includes a tag is loaded as written and must match `--arch` and `--target`.

The same rule applies to `#include` paths and to the heap unit. Pass an untagged heap name such as `--heap /path/to/Heap` and let the compiler select the tagged file.

## Wiki

Compiler usage and the language reference are in the [GitHub wiki](https://github.com/Karutoh/Arctyx/wiki). The standard support library is under development and is omitted from the wiki.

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

`Extern "lib"` calls a C ABI export. `Syscall` is available on Linux. macOS programs should call `/usr/lib/libSystem.B.dylib` through `Extern`; Darwin does not provide a stable syscall ABI.

## Tests

`tests/` contains language and library programs. Compile them from the repository root so `#include` and `--heap` resolve:

```bash
./build/ArctyxTools --heap "$PWD/std/Heap" tests/vis_static_const.arc vis_static_const
./vis_static_const
```

The tests currently include repository units under `std/`. The wiki omits that library while it is under development.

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
