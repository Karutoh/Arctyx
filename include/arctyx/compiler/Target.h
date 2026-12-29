#pragma once

#include <ehs/Str.h>
#include <ehs/Types.h>

/// OS that Arctyx code is compiled *for* (may differ from the host building the toolchain).
enum class TargetOS : ehs::UInt_8
{
	Unknown = 0,
	Linux = 1,
	Windows = 2,
	MacOS = 3
};

namespace Target
{
	/// Parses "linux", "windows"/"win", "macos"/"darwin"/"osx". Empty/invalid → Unknown.
	EHS_LIB_IO TargetOS Parse(const ehs::Str_8 &name);

	/// OS this ArctyxTools binary is running on.
	EHS_LIB_IO TargetOS Host();

	EHS_LIB_IO ehs::Str_8 Name(TargetOS os);

	/// Heap unit at the Arctyx root. Filename tags pick the arch/OS source.
	EHS_LIB_IO ehs::Str_8 DefaultHeapPath(TargetOS os);

	/// System V AMD64 (Linux/macOS x64) vs Microsoft x64.
	EHS_LIB_IO bool UsesSysVAbi(TargetOS os);

	EHS_LIB_IO bool SupportsSyscall(TargetOS os);

	/// Executable object format ready for this target.
	EHS_LIB_IO bool CanLinkExecutable(TargetOS os);

	/// If path contains /linux/, /windows/, or /macos/ (or std\<os>\), return that OS; else Unknown (portable).
	EHS_LIB_IO TargetOS DetectFromPath(const ehs::Str_8 &path);

	/// OS-tagged paths (std/linux, …) must match --target.
	/// Binding real OS C libraries later still requires a matching host to link.
	EHS_LIB_IO bool RequireTargetMatch(TargetOS unitOs, TargetOS targetOs, const ehs::Str_8 &path);

	/// True for a name that ends in .actx.
	EHS_LIB_IO bool HasSourceExtension(const ehs::Str_8 &path);

	/// Pick the source for this arch/OS from filename tags.
	/// Console.actx tries Console_X64_Linux.actx, Console_Linux.actx, Console_X64.actx, then Console.actx.
	/// A name that already carries a tag is loaded as written and must match --arch/--target.
	/// Returns empty and writes error when nothing matches.
	EHS_LIB_IO ehs::Str_8 SelectSource(const ehs::Str_8 &requestedPath, const ehs::Str_8 &archName,
		TargetOS targetOs, ehs::Str_8 &error);

	/// Untagged base file to read after the selected tagged file. Empty when there is no base fallback.
	EHS_LIB_IO ehs::Str_8 FallbackSource(const ehs::Str_8 &requestedPath, const ehs::Str_8 &selectedPath);
}
