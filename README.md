# ArctyxTools

ArctyxTools is the compiler and linker for the Arctyx language. It builds executables, static `.arclib` libraries, and shared libraries for x64 and AArch64 on Linux, Windows, and macOS.

## Requirements

- CMake 3.18.4 or newer
- A C++20 compiler

Linux and macOS builds use the system C++ compiler. Windows builds use MSVC.

The EHS sources used by the compiler are in `third_party/ehs`.

## Releases

[GitHub Releases](https://github.com/Karutoh/Arctyx/releases) contain prebuilt packages:

- `arctyx-linux-x64.tar.gz`
- `arctyx-linux-aarch64.tar.gz`
- `arctyx-windows-x64.zip`
- `arctyx-macos-arm64.tar.gz`
- `arctyx-macos-x64.tar.gz`

Each archive includes `ArctyxTools`, the compiler library, plugins, and the heap units. Windows packages also include the MSVC runtime DLLs those binaries need.

Extract the archive, then run the tool from that directory. Plugins load from the folder that contains `ArctyxTools`. The heap unit loads from that same Arctyx root when `--heap` is omitted:

```bash
./ArctyxTools path/to/Main.actx Main
```

A tag named `v*`, `alpha-v*`, or `beta-v*` publishes the packages. Pushes and pull requests to `main` build and test the same packages.

## Build

From the repository root:

```bash
cmake -S . -B build
cmake --build build
```

The build also runs `scripts/run-tests.sh` whenever the compiler, a test or the script changed, and it fails when a test fails. The full output is in `build/tests.log`. The script needs `bash`, which comes with Git on Windows. Configure with `-DARCTYX_RUN_TESTS=OFF` to build without the tests.

On Windows, configure and build from a Visual Studio x64 developer shell, or from CLion with the Visual Studio toolchain.

Linux outputs:

```
build/ArctyxTools
build/libArctyx.so
build/plugins/architectures/libx64Arch.so
build/plugins/architectures/libaarch64Arch.so
```

Windows uses `ArctyxTools.exe`, `Arctyx.dll`, and `.dll` architecture plugins. A Visual Studio generator writes those files under `build/Release` or `build/Debug`. CLion Ninja builds write them into the CLion build directory, with architecture plugins in `<build>/plugins`. macOS uses `libArctyx.dylib` and `.dylib` plugins.

The Arctyx language is part of the compiler library. Architecture plugins are loaded from the directory that contains `ArctyxTools`. Linux and macOS builds look for the compiler library next to that executable.

To assemble the same layout as a release package:

```bash
bash scripts/package-release.sh build dist/arctyx .
```

### Arch Linux package

```bash
cd packaging/arch
makepkg -si
```

This builds the release named by `pkgver` in the `PKGBUILD`, not the checkout. Files go in `/usr/lib/arctyx`, and `/usr/bin/ArctyxTools` links there. For a new release, set `pkgver` and run `updpkgsums`.

## Usage

Flags come before the input path. Libraries are listed before the source. `-o` names the output.

```text
ArctyxTools [options] [-o output] [library ...] <input>
```

`<input>` may be an `.actx` source file or an `.arctyx` project file. A project file supplies `entry`, `output`, `arch`, `target`, `mode`, and `kind`. `mode=debug` enables debug information. `kind=library` writes a static library and `kind=shared` writes a shared library. Optional `gui=1` selects the Windows GUI subsystem, optional `heap=` names a heap unit relative to the project file, and `library=` lists link libraries. Name a shared library without its extension, such as `library=../math/math`; the compiler adds `.so`, `.dll`, or `.dylib` for the target. A static library keeps `.arclib`. Flags on the command line override the matching project values.

| Option | Meaning |
| --- | --- |
| `--arch x64\|aarch64` | Target architecture. Default is the host architecture. |
| `--target linux\|windows\|macos` | Target OS. Default is the host OS. |
| `--heap <path>` | Heap unit used by `New`, `Del`, and `DelArr`. Relative paths resolve from the source file. Omit this flag to load `Heap` next to `ArctyxTools`. A project build copies the `Heap_*.actx` units into the build directory. |
| `--entry <path>` | Project entry source. Relative paths resolve from the project file. |
| `--executable` | Write an executable. Overrides a project `kind`. |
| `--library` | Write a static `.arclib` library. Default output is `out.arclib`. |
| `--shared` | Write a shared library. Default output is `out.so`, `out.dll`, or `out.dylib`. |
| `-o <path>`, `--output <path>` | Output path. |
| `--link <path>` | Link against a compiled `.arclib`, `.so`, `.dll`, or `.dylib`. Repeat for each library. A library may also be listed as an input before the source. CLI libraries replace a project's `library=` list. |
| `-g`, `--debug` | Emit debug information. Overrides project `mode=release`. |
| `--release` | Omit debug information. Overrides project `mode=debug`. |
| `--gui` | Windows GUI subsystem. The process does not inherit or allocate a console. Overrides project `gui=0`. |
| `--console` | Windows console subsystem. Overrides project `gui=1`. |

With no arguments, the tool compiles `../Main.actx` to `Main`.

### Examples

Linux x64 executable:

```bash
./build/ArctyxTools tests/destructors.actx destructors
```

Windows x64 executable:

```bash
./build/ArctyxTools --arch x64 --target windows tests/destructors.actx destructors.exe
```

Project file:

```bash
./build/ArctyxTools path/to/ASL.arctyx
./build/ArctyxTools --target linux --release -o /tmp/ASL path/to/ASL.arctyx
```

Windows executables use the console subsystem with a detached allocation policy, so launching them does not create a console window and Command Prompt waits for them to finish. `ehs::Console` writes to inherited console handles, attaches to a parent terminal, or calls `AllocConsole` when the process has no console. `--gui` selects the GUI subsystem; those programs use the same attach and allocate path. Shared libraries keep the console subsystem.

Static library, then a program that consumes it:

```bash
./build/ArctyxTools --library path/to/lib.actx lib.arclib
./build/ArctyxTools -o program lib.arclib path/to/use.actx
```

Shared library:

```bash
./build/ArctyxTools --shared path/to/lib.actx lib.so
```

An executable must have a `Main` function. `New` needs a heap unit. If `--heap` is omitted, the compiler loads `Heap` from the folder that contains `ArctyxTools`. A project build copies the `Heap_*.actx` units into that build directory. The compiler also checks the parent folder when the tool sits in a `build` directory. Pass `--heap` to use a different unit.

Linux and macOS executables are marked runnable after linking. macOS outputs linked on a Mac host are also ad-hoc signed.

## Source layout and target files

Request an untagged `.actx` file. ArctyxTools picks the first existing match for the current `--arch` and `--target`:

1. `Name_X64_Linux.actx`
2. `Name_Linux.actx`
3. `Name_X64.actx`
4. `Name.actx`

A tagged file is compiled first. Any symbol that tagged file does not declare is taken from the untagged base file. A request that already includes a tag is loaded as written and must match `--arch` and `--target`.

The same rule applies to `#Include` paths and to the heap unit. Pass an untagged heap name such as `--heap /path/to/Heap` and let the compiler select the tagged file.

## Wiki

Compiler usage and the language reference are in the [GitHub wiki](https://github.com/Karutoh/Arctyx/wiki). The standard support library is under development and is omitted from the wiki.

## Directives

```text
#Include "path/to/unit.actx"
```

`#Include` splices source. The path is resolved relative to the file that contains the directive. The `.actx` extension may be omitted.

`#If`, `#ElIf`, and `#Else` choose a branch at compile time. The condition must be a compile-time value, such as `UInt_64 == UInt_64` or `SizeOf(UInt_64) == 8`. Inside a function the compiler emits the taken branch and skips the other. Inside a class, struct, or interface the taken branch keeps its members and the other members are left out, so `Class Test<T>` can declare `Add` when `T == UInt_64` and a different method for another `T`. A class `#If` body is braced. That condition may use `SizeOf` of a class.

Link a compiled `.arclib`, `.so`, `.dll`, or `.dylib` on the command line:

```bash
./build/ArctyxTools -g -o ./app.exe ./math.arclib ./app.actx
./build/ArctyxTools -g -o ./app.exe ./math.dll ./app.actx
```

## Language

Arctyx is an object-oriented systems language with manual heap allocation, classes, templates, and pointer types.

Declarations are public by default. `Priv` is visible in the same class, struct, or translation unit. `Prot` is visible in the class and its derived classes.

### Entry point

```text
UInt_8 Main(Const Char_8 *args)
{
	Return 0
}
```

Function and class bodies open with `{` on the next line.

### Types

Primitives: `Bool`, `Byte`, `Char_8`, `Char_16`, `Char_32`, `UInt_8`, `UInt_16`, `UInt_32`, `UInt_64`, `SInt_8`, `SInt_16`, `SInt_32`, `SInt_64`, `Float_32`, `Float_64`, `Void`.

Pointers use `T *`. Arrays use `T name[N]` or `New T[N]`. Stack arrays of classes are allowed, as in `Inner items[2]`. An indexed class element uses `.` for fields, as in `items[i].value`. Member chains such as `o.inner.value`, `items[i].inner.field`, and `Make().value` read or write nested fields.

`+=`, `-=`, `*=`, `/=` and the other compound assignments work on numbers and on classes that define them. A `Char_8 *` rejects them, as does an array of any type: `text[0] += 1` changes an element, and `text++` or `text = text + 1` moves the pointer. A pointer to another type moves with `+=` and `-=`.

Integer literals may be decimal, hexadecimal (`0x10`), or binary (`0b1010`). Character literals such as `'A'` are integer values in expressions. A string literal such as `"hi"` has type `Char_8 *`.

`Struct` groups fields, as in C. A struct has no constructor, destructor, method, inheritance, or operator. `Class` is the type that has those. Classes, structs and interfaces are declared in a namespace or at the top of a file, outside of any other type.

`SizeOf(T)`, `SizeOf(T *)`, and `SizeOf(name)` yield the allocation size in bytes. `SizeOf(UInt_64)` is `8`. For a stack array, `SizeOf(name)` is the full array size. `UInt_64 == UInt_64` and `UInt_64 != Char_8` compare type names and yield `True` or `False` at compile time. Pointer spellings such as `UInt_64 * == UInt_64 *` work the same way. `!` is logical not. `!x` is `True` when `x` is zero, `False`, or `Null`. `~` is bitwise not. `cond ? a : b` selects `a` when `cond` is nonzero and `b` otherwise.

A trailing parameter may have a default, as in `Add(UInt_64 a, UInt_64 b = 5)`. A call must supply every required argument and may omit only trailing defaults. Extra arguments are rejected.

`Type &name` is a reference. A reference parameter receives the address of an lvalue, and uses of the name read or write the referred object. A `Const Type &` parameter also accepts a temporary, such as a literal, `a + b`, or a call result.

### Keywords

`If`, `ElIf`, `Else`, `While`, `For`, `Switch`, `Case`, `Default`, `Return`, `Break`, `Continue`, `Defer`, `Const`, `Class`, `Interface`, `Struct`, `Prot`, `Priv`, `Static`, `Virt`, `New`, `Del`, `DelArr`, `Enum`, `Namespace`, `Syscall`, `Extern`, `TypeOf`, `SizeOf`, `FnAddr`, `DataAddr`, `Mv`, `Alias`.

Keywords are case-sensitive. `Return` is a keyword; `return` and `RETURN` are identifiers.

Statements end at a newline or `;`. Comments are `//` and `/* */`.

Namespace members use the full path with `::`, as in `ehs::Console::Write`. This covers functions, classes, structs, enums, aliases and templates, as in `asl::Vector<asl::Str_8>`. Code inside the namespace may use the short name. Class and struct members use `.` and `->`. Enum members use `Color::Green`, and an enum is a type, as in `Color pick = Color::Green`. `items[i].field` reads or writes a field of an indexed class element.

An enum is stored as a `UInt_64` unless it names another integer type, from `UInt_8` to `UInt_64` or `SInt_8` to `SInt_64`:

```text
Enum Packet : UInt_8
{
	HELLO,
	DATA,
	BYE = 200
}

Enum Result : SInt_16
{
	DENIED = -300,
	FINE = 0
}

Struct Header
{
	Packet kind
	UInt_8 flags
	Result code
}
```

`SizeOf(Packet)` is `1`, and `SizeOf(Header)` is `4`. A value without `=` is one more than the value before it. A value can be any whole number that is known when compiling, such as `1 << 3`, `'c'`, or a `Const`. A value that does not fit the type is rejected.

Values that each use their own bit combine with `|`, `&`, `^` and `~`:

```text
Enum Mode : UInt_8
{
	READ = 1,
	WRITE = 2,
	HIDDEN = 4,
	BOTH = READ | WRITE
}

Mode mode = Mode::READ | Mode::WRITE

If ((mode & Mode::WRITE) == Mode::WRITE)
	mode = mode & ~Mode::WRITE
```

Combining two values of one enum gives a value of that enum, so `Open(Mode::READ | Mode::WRITE)` selects the `Open` that takes a `Mode`. Arithmetic such as `Mode::READ + 1` gives a number. A combination of known values also works as a `Case`, a `Const`, a default argument, and in an array list.

An enum can belong to a class. The class and the classes that extend it use the short name, and other code writes the full path:

```text
Class Door
{
	Enum State
	{
		OPEN,
		CLOSED
	}

	State state

	Door()
	{
		state = State::CLOSED
	}
}

Door::State next = Door::State::OPEN
```

`Priv Enum` keeps an enum inside its class, and `Prot Enum` also allows the classes that extend it. Every instance of a class template shares one enum, written `Box::Mode::FULL`.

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

Box empty
Box *box = New Box(4)
Box *heap = New Box()
Del box
Del heap
```

`New Class(args)` is a full expression and returns a pointer to the constructed heap object. Embedded class members are default-constructed with the enclosing object.

A destructor is written `~Box()` and takes no parameters. The compiler calls it when a stack object leaves scope and when `Del` releases a heap object. `Defer` records one statement and runs it when the current scope ends, including an early `Return`, `Break`, or `Continue`. Several `Defer` statements in the same scope run in reverse order, then stack objects are destroyed.

```text
Box *box = New Box(4)
Defer Del box
```

`Switch` selects a `Case` by integer, character, or enum value, or by any expression of these that is known when compiling. `Default` runs when no `Case` matches. A `Case` falls through to the next arm unless `Break` leaves the `Switch`.

```text
Switch (kind)
{
	Case Color::Red:
		Return 1
	Case 2:
		hits = hits + 1
		Break
	Default:
		Return 0
}
```

`Mv` marks a move constructor or move-assignment source. A move parameter is a reference, as in `Buf(Mv Buf &src)`, and members use `.`, as in `src.len`. A call passes the source with `Mv`, as in `Buf b(Mv a)` or `dst = Mv src`. Classes may overload operators, including `[]`. An operator that takes a pointer rejects a number. A load such as `bag[i]` calls `operator[]`. Assignment `bag[i] = v` stores through a pointer or reference returned by `operator[]`. A reference return is written `UInt_64 &[](UInt_64 i)`. A cast overload is written as the destination type and empty `()`, as in `UInt_64()`. `Static` locals persist across calls. `Static` members belong to the class. `Const` values cannot be assigned after initialization. Instance `Const` fields may be set in a constructor. A method marked `Const` is written `Get() Const`. It may be called on a `Const` object and cannot modify `this`.

A copy constructor is written `Box(Const Box &src)`, and a copy `=` is written `Void =(Const Box &src)`. A class without a copy constructor copies its base and its fields one by one, and an object field uses its own copy constructor or `=`. A class that frees memory in its destructor needs both. A class that contains an object with a move and no copy cannot be copied.

A temporary or a returned local is moved, not copied, so it is destroyed once. `Mv` on a named object without a move constructor leaves that object empty. It can be used again, and its destructor still runs.

When a class has several versions of an operator, the argument selects one, as it does for methods. A binary operator can also be a function outside the class, as in `Box +(Const Box &a, Const Box &b)`. `c ? a : b` works on objects of one class.

`For (Type name : array)` walks a stack array or a heap array. The element name is a copy of each primitive element, or a pointer-like binding for a class element.

A function address from `FnAddr` may be stored and called:

```text
UInt_64 Twice(UInt_64 n)
{
	Return n + n
}

UInt_64 fp = FnAddr(Twice)
UInt_64 (*typed)(UInt_64 n) = FnAddr(Twice)
fp(4)
typed(5)
```

`Interface` declares an abstract type. Interface methods are written `Virt Type Name() = Null`. An interface cannot be constructed. A class may inherit one class and any number of interfaces, as in `Class Dog : Animal, Named, Tagged`, and implement those methods. Extra class parents are rejected.

### Templates and aliases

```text
Class Box<T>
{
	T value
}

Class Slot<UInt_64 N>
{
	UInt_64 Get()
	{
		Return N
	}
}

T Max<T>(T a, T b)
{
	If (a > b)
		Return a
	Return b
}

Alias Box64 = Box<UInt_64>
Slot<7> slot
```

A template parameter may be a type name or a value parameter written `Type Name`. A method may be a template, as in `T Add<T>(T a, T b)`, and a call writes the arguments on the method, as in `c.Add<UInt_64>(2, 3)`. `Alias` names a template instantiation. Use it only for templates, and declare the alias with the owning template. Static libraries store template source so a consumer can instantiate new type arguments.

### Multi-return

```text
UInt_64, UInt_64 Pair(UInt_64 a, UInt_64 b)
{
	Return a, b
}

UInt_64 x, y = Pair(10, 20)
```

The call may also be a method, as in `Bool ok, UInt_64 last = values.Pop()`. A result may be a primitive or a pointer, not an object.

### Initializer lists

```text
Vector<UInt_64> values = {12, 56, 77}
values = {1, 2}
```

A list calls the constructor that takes a pointer and a count, such as `Vector(Const T *in, Const UInt_64 &count)`. `{}` calls the constructor without parameters. Lists work in declarations, globals, assignments and `Return`. The list is written on one line.

### Increment and decrement

`++` and `--` may be used as values. `n++` gives the old value and `++n` gives the new one:

```text
data[size++] = value
UInt_64 last = data[--size]
UInt_64 *smaller = New UInt_64[--count]
```

The target must be a number or a pointer. A class `++` or `--` operator is a statement of its own.

### Libraries and FFI

`--library` writes `.arclib`. `--shared` writes a native shared library and embeds Arctyx metadata so another Arctyx program can link it.

`Extern "lib"` calls a C ABI export. `Syscall` is available on Linux. macOS programs should call `/usr/lib/libSystem.B.dylib` through `Extern`; Darwin does not provide a stable syscall ABI.

## Tests

`tests/` contains language programs. Compile them from the repository root so `#Include` paths resolve:

```bash
./build/ArctyxTools tests/destructors.actx destructors
./destructors
./build/ArctyxTools tests/lang_features.actx lang_features
./lang_features
```

`tests/alias_bad_prim.actx`, `tests/alias_bad_local.actx`, `tests/alias_bad_file.actx`, `tests/move_copy_error.actx`, and `tests/extra_class_parent.actx` check that invalid programs are rejected at compile time.

## Layout

```text
include/     Public headers
src/         Compiler, linker, and architecture plugins
Heap_*.actx   Heap units copied into the build directory and loaded when `--heap` is omitted
tests/       Language tests
Main.actx     Sample program
```

## License

This project is licensed under the GNU General Public License v3. See [LICENSE](LICENSE).
