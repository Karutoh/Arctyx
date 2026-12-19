#pragma once

#include <ehs/Str.h>
#include <ehs/Types.h>

#include "arctyx/linker/ArctyxLib.h"

class Compiler;

class EHS_LIB_IO Linker
{
public:
	/// Writes a .arclib object with code, data, signature metadata, and relocations.
	static bool WriteArclib(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links an executable for compiler.GetTargetOS() (ELF / PE / Mach-O).
	static bool LinkExecutable(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a static freestanding Linux x86_64 ELF (no Extern imports).
	static bool LinkElf64(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a Linux x86_64 ELF with PT_DYNAMIC / PLT for Extern "lib.so" imports.
	static bool LinkElf64Dynamic(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a Windows x64 PE executable with DLL imports for Extern symbols.
	static bool LinkPe64(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a macOS x64 Mach-O executable with dylib imports for Extern symbols.
	static bool LinkMachO64(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a macOS Mach-O dylib with exported symbols and an __arctyx metadata section.
	static bool LinkMachO64Shared(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a shared library for compiler.GetTargetOS().
	static bool LinkShared(const Compiler &compiler, const ehs::Str_8 &path);

	/// Links a Linux ELF shared object with exported symbols and an .arctyx metadata section.
	static bool LinkElf64Shared(const Compiler &compiler, const ehs::Str_8 &path);

	/// Reads the .arctyx metadata section from a shared library.
	static bool ReadSharedMetadata(const ehs::Str_8 &path, ArctyxLib &lib);
};
