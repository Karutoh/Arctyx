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
	TargetOS Parse(const ehs::Str_8 &name);

	/// OS this ArctyxTools binary is running on.
	TargetOS Host();

	ehs::Str_8 Name(TargetOS os);

	/// Default relative heap unit. Filename tags pick the arch/OS source.
	ehs::Str_8 DefaultHeapPath(TargetOS os);

	/// System V AMD64 (Linux/macOS x64) vs Microsoft x64.
	bool UsesSysVAbi(TargetOS os);

	bool SupportsSyscall(TargetOS os);

	/// Executable object format ready for this target.
	bool CanLinkExecutable(TargetOS os);

	/// If path contains /linux/, /windows/, or /macos/ (or std\<os>\), return that OS; else Unknown (portable).
	TargetOS DetectFromPath(const ehs::Str_8 &path);

	/// OS-tagged paths (std/linux, …) must match --target.
	/// Binding real OS C libraries later still requires a matching host to link.
	bool RequireTargetMatch(TargetOS unitOs, TargetOS targetOs, const ehs::Str_8 &path);

	/// Pick the source for this arch/OS from filename tags.
	/// Console.arc tries Console_X64_Linux.arc, Console_Linux.arc, Console_X64.arc, then Console.arc.
	/// A name that already carries a tag is loaded as written and must match --arch/--target.
	/// Returns empty and writes error when nothing matches.
	ehs::Str_8 SelectSource(const ehs::Str_8 &requestedPath, const ehs::Str_8 &archName,
		TargetOS targetOs, ehs::Str_8 &error);

	/// Untagged base file to read after the selected tagged file. Empty when there is no base fallback.
	ehs::Str_8 FallbackSource(const ehs::Str_8 &requestedPath, const ehs::Str_8 &selectedPath);
}
