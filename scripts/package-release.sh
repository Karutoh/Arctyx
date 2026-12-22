#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 3 ]]; then
	echo "Usage: $0 <build-dir> <stage-dir> <source-dir>" >&2
	exit 1
fi

build_dir=$(cd "$1" && pwd)
stage_dir=$2
source_dir=$(cd "$3" && pwd)

rm -rf "$stage_dir"
mkdir -p "$stage_dir/plugins/architectures" "$stage_dir/plugins/languages" "$stage_dir/std"

copy_if_exists() {
	local src=$1
	local dest=$2
	if [[ -e $src ]]; then
		cp -a "$src" "$dest"
	fi
}

tool=""
if [[ -f $build_dir/ArctyxTools.exe ]]; then
	tool=$build_dir/ArctyxTools.exe
	copy_if_exists "$tool" "$stage_dir/"
	copy_if_exists "$build_dir/libArctyx.dll" "$stage_dir/"
	copy_if_exists "$build_dir/Arctyx.dll" "$stage_dir/"
elif [[ -f $build_dir/ArctyxTools ]]; then
	tool=$build_dir/ArctyxTools
	copy_if_exists "$tool" "$stage_dir/"
	copy_if_exists "$build_dir/libArctyx.so" "$stage_dir/"
	copy_if_exists "$build_dir/libArctyx.dylib" "$stage_dir/"
else
	echo "ArctyxTools was not found in $build_dir" >&2
	exit 1
fi

shopt -s nullglob
arch_plugins=0
lang_plugins=0
for plugin in "$build_dir"/plugins/architectures/* "$build_dir"/plugins/languages/*; do
	case $plugin in
		*.dll|*.so|*.dylib)
			dest_dir=$stage_dir/plugins/$(basename "$(dirname "$plugin")")
			cp -a "$plugin" "$dest_dir/"
			case $plugin in
				*/plugins/architectures/*) arch_plugins=$((arch_plugins + 1)) ;;
				*/plugins/languages/*) lang_plugins=$((lang_plugins + 1)) ;;
			esac
			;;
	esac
done
shopt -u nullglob

if [[ $arch_plugins -eq 0 || $lang_plugins -eq 0 ]]; then
	echo "Architecture or language plugins were not found in $build_dir/plugins." >&2
	exit 1
fi

cp -a "$source_dir/std/." "$stage_dir/std/"
shopt -s nullglob
for heap in "$source_dir"/Heap*.arc; do
	cp -a "$heap" "$stage_dir/"
done
shopt -u nullglob
copy_if_exists "$source_dir/README.md" "$stage_dir/"
copy_if_exists "$source_dir/LICENSE" "$stage_dir/"

find_windows_cxx() {
	local candidate machine
	for candidate in "${CXX:-}" g++ x86_64-w64-mingw32-g++ clang++; do
		if [[ -z $candidate ]] || ! command -v "$candidate" >/dev/null 2>&1; then
			continue
		fi
		machine=$("$candidate" -dumpmachine 2>/dev/null || true)
		if [[ $machine == *mingw* || $machine == *windows* ]]; then
			echo "$candidate"
			return 0
		fi
	done
	return 1
}

find_runtime_dll() {
	local cxx=$1
	local dll=$2
	local printed bindir dir
	printed=$("$cxx" -print-file-name="$dll")
	if [[ -f $printed ]]; then
		echo "$printed"
		return 0
	fi

	bindir=$(dirname "$(command -v "$cxx")")
	for dir in \
		"$bindir" \
		"$bindir/../lib" \
		"$bindir/../x86_64-w64-mingw32/bin" \
		"$bindir/../../x86_64-w64-mingw32/bin" \
		"$bindir/../lib/gcc/x86_64-w64-mingw32"/*; do
		if [[ -f $dir/$dll ]]; then
			echo "$dir/$dll"
			return 0
		fi
	done
	return 1
}

if [[ -f $stage_dir/ArctyxTools.exe ]]; then
	if [[ -f $build_dir/libArctyx.dll ]] && cxx=$(find_windows_cxx); then
		copied=0
		for dll in libstdc++-6.dll libgcc_s_seh-1.dll libwinpthread-1.dll libssp-0.dll libc++.dll libunwind.dll libatomic-1.dll; do
			if dll_path=$(find_runtime_dll "$cxx" "$dll"); then
				cp -a "$dll_path" "$stage_dir/"
				copied=1
			fi
		done
		if [[ $copied -eq 0 ]]; then
			echo "MinGW runtime DLLs were not found for $cxx." >&2
			exit 1
		fi
	else
		copied=0
		for dll in vcruntime140.dll vcruntime140_1.dll msvcp140.dll; do
			if [[ -f /c/Windows/System32/$dll ]]; then
				cp -a "/c/Windows/System32/$dll" "$stage_dir/"
				copied=1
			elif [[ -f /mnt/c/Windows/System32/$dll ]]; then
				cp -a "/mnt/c/Windows/System32/$dll" "$stage_dir/"
				copied=1
			elif command -v cygpath >/dev/null 2>&1 && [[ -f $(cygpath -u "$SYSTEMROOT")/System32/$dll ]]; then
				cp -a "$(cygpath -u "$SYSTEMROOT")/System32/$dll" "$stage_dir/"
				copied=1
			fi
		done
		if [[ $copied -eq 0 ]]; then
			echo "MSVC runtime DLLs were not found." >&2
			exit 1
		fi
	fi
fi

if [[ ! -f $stage_dir/ArctyxTools && ! -f $stage_dir/ArctyxTools.exe ]]; then
	echo "Failed to stage ArctyxTools" >&2
	exit 1
fi

echo "Staged release files in $stage_dir"
