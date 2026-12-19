# Compiler Usage

`ArctyxTools` compiles one translation unit, applies includes and libraries, generates machine code, and links the result.

## Command line

```text
ArctyxTools [options] <input> [output]
```

Flags come **before** the input path. The output path is positional. There is no `-o` flag.

With no arguments, the tool compiles `../Main.arc` to `Main`.

## Options

| Option | Meaning |
| --- | --- |
| `--arch x64` or `--arch aarch64` | Target architecture. Default is `x64`. |
| `--target linux`, `--target windows`, or `--target macos` | Target OS. Default is the host OS. Accepted aliases include `win`, `win64`, `mac`, `darwin`, and `osx`. |
| `--heap <path>` | Heap unit loaded for executables and shared libraries. Filename tags apply to this path. |
| `--library` | Write a static `.arclib`. Default output is `out.arclib`. |
| `--shared` | Write a shared library. Default output is `out.so`, `out.dll`, or `out.dylib`. |
| `-g` or `--debug` | Emit DWARF debug information. |

`--library` and `--shared` are compile modes. An ordinary invocation produces an executable.

## What each mode does

### Executable

1. Resolves the input with filename tags.
2. Loads the heap unit.
3. Expands `#include` and `#library`.
4. Compiles and links an executable for `--target`.
5. Requires a global `Main` declared outside any namespace.

`Main` may take no parameters or `const Char_8 *args`. The integer it returns becomes the process exit code.

### Static library (`--library`)

Writes an `.arclib` containing code, data, symbol metadata, relocations, and template source. Library mode skips the heap unit. `Main` is optional.

### Shared library (`--shared`)

Loads the heap unit, compiles the unit, and writes a native shared library with an Arctyx metadata section. `Main` is optional.

## Examples

Linux x64 executable:

```bash
./build/ArctyxTools --arch x64 --target linux --heap /path/to/Heap app.arc app
```

Windows x64 executable:

```bash
./build/ArctyxTools --arch x64 --target windows --heap /path/to/Heap app.arc app.exe
```

AArch64 Linux executable:

```bash
./build/ArctyxTools --arch aarch64 --target linux --heap /path/to/Heap app.arc app
```

Static library:

```bash
./build/ArctyxTools --library --arch x64 --target linux math.arc math.arclib
```

Shared library:

```bash
./build/ArctyxTools --shared --arch x64 --target linux math.arc math.so
```

Debug build:

```bash
./build/ArctyxTools -g --heap /path/to/Heap app.arc app
```

## Console output

The tool prints progress such as plugin loading, include processing, compilation, and the written path. Compile errors are logged through EHS. When stdout is not a TTY, redirecting that stream is the safer way to capture a failing compile.

## Default heap unit

Pass `--heap` with a path the compiler can open. Filename tags apply, so `--heap /path/to/Heap` selects the matching tagged heap file.

The heap unit must define:

- `OperatorNew(UInt_64 size)` returning the allocated address
- `OperatorDelete(UInt_64 ptr)`
- `OperatorDeleteArray(UInt_64 ptr)`

The compiler searches `ehs::Heap::`, `Heap::`, and the unqualified names. Allocation sizes passed to `OperatorNew` are rounded up to a multiple of 16. A requested size of 0 becomes 1 before that rounding.

See [Memory and Heap](Memory-and-Heap.md).
