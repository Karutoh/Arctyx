# Includes and Libraries

Arctyx has two source-level directives: `#include` and `#library`.

## `#include`

```text
#include "path/to/unit.arc"
#include "path/to/unit"
```

`#include` splices another source unit into the current compile. The `.arc` extension may be omitted. The path is resolved relative to the file that contains the directive. Absolute paths are accepted.

Filename tags apply to the included name. See [Targets and Source Files](Targets-and-Source-Files.md).

A file is included once. A second include of the same resolved path is ignored.

The included unit may itself contain `#include` and `#library` directives.

## `#library`

```text
#library "math"
#library "math.arclib"
#library "math.so"
#library "math.dll"
#library "math.dylib"
```

`#library` loads a compiled Arctyx library.

| Extension | Kind |
| --- | --- |
| `.arclib` or omitted | Static Arctyx library. Code and data are linked into the consumer. |
| `.so`, `.dll`, `.dylib` | Shared library. Signatures and templates are imported. Code stays in the shared object. |

The path is resolved relative to the file that contains the directive.

## Static `.arclib` files

An `.arclib` stores:

- `.text` bytes
- `.data` bytes
- symbols and signatures
- relocations
- template source, when the library defined templates

Current libraries are written as format version 5. The reader still accepts versions 1 through 4.

Consumers can instantiate templates that the library stored, using the type arguments of the consumer.

## Shared libraries

A shared library written by `--shared` contains native code plus an Arctyx metadata section. `#library "math.so"` reads that metadata so the consumer can call exported Arctyx functions, construct exported classes, and instantiate exported templates.

Place the shared library where the consumer can load it at runtime, according to the target OS.

Shared libraries hide:

- `Priv` symbols
- compiler-generated `$static.*` storage
- file-scope and namespace-scope `Static` symbols
- string-literal symbols

Class `Static` members remain exported because their names contain a `.`.

## Directives versus language keywords

`#include` and `#library` are preprocessor-style directives. They must appear at the start of a line, after optional spaces or tabs. The path is quoted.

## Library compile workflow

Library author:

```bash
./build/ArctyxTools --library --heap /path/to/Heap math.arc math.arclib
./build/ArctyxTools --shared --heap /path/to/Heap math.arc math.so
```

Consumer:

```text
#library "math.arclib"
#library "math.so"
```

```bash
./build/ArctyxTools --heap /path/to/Heap app.arc app
```

Aliases that name a library template must be declared with that template, inside the library. A consumer may use an alias exported by the library. A consumer may not declare a new alias for a library template.
