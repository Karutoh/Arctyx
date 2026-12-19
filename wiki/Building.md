# Building

ArctyxTools is a CMake project. The compiler, architecture plugins, and language plugin are built together.

## Requirements

- CMake 3.18.4 or newer
- A C++20 compiler
- [Event Horizon Suite](https://gitea.eventhorizonstudio.io/SilverMoonStudio/EHS)

### Linux host

CMake looks for EHS under `~/.local`:

- includes: `~/.local/include`
- libraries: `~/.local/lib` and `~/.local/bin`

The Linux link also needs `xcb`, `xcb-cursor`, `xcb-xfixes`, `xcb-xinput`, `z`, and `asound`.

### Windows host

CMake looks for EHS under `%USERPROFILE%/EHS`.

## Configure and build

From the repository root:

```bash
cmake -S . -B build
cmake --build build
```

## Build outputs

```text
build/ArctyxTools
build/libArctyx.so
build/plugins/architectures/libx64Arch.so
build/plugins/architectures/libaarch64Arch.so
build/plugins/languages/libArctyxLang.so
```

On Windows the shared objects use the platform library names. Plugins must sit next to `ArctyxTools`:

```text
<ArctyxTools-dir>/plugins/architectures/
<ArctyxTools-dir>/plugins/languages/
```

ArctyxTools loads plugins from the directory that contains the executable. Studio and other hosts can change the working directory without breaking plugin lookup.

## Runtime library path

On Linux, put the build directory on `LD_LIBRARY_PATH` so `ArctyxTools` can load `libArctyx.so`:

```bash
export LD_LIBRARY_PATH="$PWD/build:$LD_LIBRARY_PATH"
./build/ArctyxTools ...
```

## Plugins

| Plugin | Role |
| --- | --- |
| `libArctyx` | Compiler core, language support, linker |
| `x64Arch` | x64 architecture |
| `aarch64Arch` | AArch64 architecture |
| `ArctyxLang` | Arctyx language front end and code generation |

If no architecture plugin loads, `--arch` fails and the tool prints the loaded names.
