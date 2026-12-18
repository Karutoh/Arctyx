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

	/// Default relative heap unit for a target (e.g. "std/linux/Heap").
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
}
