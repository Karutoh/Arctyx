#pragma once

#include <ehs/Str.h>
#include <ehs/Types.h>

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
};
