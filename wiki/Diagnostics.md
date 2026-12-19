# Diagnostics

ArctyxTools reports errors through EHS logs and through direct console messages. A failed compile returns a non-zero process status when the tool can detect the failure.

## Command-line errors

| Message | Cause |
| --- | --- |
| `Missing name after --arch` | `--arch` was given with no name. |
| `Unknown --arch "..."` | The architecture plugin is missing or the name is unknown. |
| `Missing OS after --target` | `--target` was given with no OS. |
| `Unknown --target; use linux, windows, or macos.` | The OS name is not recognized. |
| `Missing path after --heap.` | `--heap` was given with no path. |

## Source selection

| Message | Cause |
| --- | --- |
| `Could not open source "..." for --arch ... --target ...` | No tagged or base file exists. |
| `Source "..." is for x64 but --arch is aarch64.` | A tagged request does not match `--arch`. |
| `Source "..." is for windows but --target is linux.` | A tagged request does not match `--target`. |
| `OS-specific unit "..." is for ... but --target is ...` | A path OS segment does not match `--target`. |

## Directives and heap

| Message | Cause |
| --- | --- |
| `Could not open include "..."` | The `#include` path does not resolve. |
| `Could not open library "..."` | The `#library` path does not resolve. |
| `Could not read shared library "..."` | The shared library has no readable Arctyx metadata. |
| `Could not open heap unit "..."` | `--heap` or the default heap unit cannot be loaded. |
| `Heap OperatorNew not found.` | The heap unit does not define `OperatorNew`. |
| `Heap OperatorDelete not found.` | `Del` cannot find `OperatorDelete`. |
| `Heap OperatorDeleteArray not found.` | `DelArr` cannot find `OperatorDeleteArray`. |

## Language errors

| Message | Cause |
| --- | --- |
| `Pub is not a keyword. ...` | A declaration used `Pub`. |
| `A declaration cannot be both Priv and Prot.` | Both visibility modifiers were written. |
| `Prot is only valid on class or struct members.` | `Prot` appeared at file or namespace scope. |
| `'name' is Priv.` / `'name' is Prot.` | Access check failed. |
| `Cannot assign to Const 'name'.` | A const binding was written. |
| `Const 'name' needs an initializer.` | A const local was declared without a value. |
| `Const 'name' needs a literal initializer.` | A const global was not given a literal. |
| `No global entry function found. ...` | An executable has no global `Main`. |
| `Syscall is only available for --target linux or macos.` | `Syscall` was used for a Windows target. |
| `Cannot copy T; the class defines a move and no copy.` | A named object was copied from a move-only class. |
| `No matching constructor for T.` | Constructor arguments match no overload. |
| `Multi-value assignment needs a function call on the right.` | The right-hand side is not a call. |
| `Multi-value assignment count does not match Name` | Destination count differs from the return count. |
| `Return value count does not match the function signature.` | `Return` count is wrong. |
| `Break outside of loop.` / `Continue outside of loop.` | Loop control used outside a loop. |
| `Alias must be written as Alias Name = Template<Args>.` | Alias syntax is wrong. |
| `Alias Name must name a class template instance.` | The alias target is not a class template instantiation. |
| `Alias Name must be declared with the template that owns it.` | A consumer tried to alias a library template. |
| `Alias Name must be declared in the same source as Template.` | The alias and template live in different files. |

## Linker errors

See [Linker](Linker.md).

## Reading a failed compile

1. Confirm flags come before the input path.
2. Confirm `--arch`, `--target`, and `--heap`.
3. Read the first language or linker error. Later messages are often consequences of that first failure.
4. For include and tag problems, compile the untagged name and let the compiler select the file.
