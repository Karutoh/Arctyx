#include "arctyx/compiler/Target.h"

#include <ehs/io/Console.h>

TargetOS Target::Parse(const ehs::Str_8 &name)
{
	ehs::Str_8 lower = name.GetLower();
	if (lower == "linux")
		return TargetOS::Linux;
	if (lower == "windows" || lower == "win" || lower == "win64" || lower == "windows-x86_64")
		return TargetOS::Windows;
	if (lower == "macos" || lower == "mac" || lower == "darwin" || lower == "osx" || lower == "macos-x86_64")
		return TargetOS::MacOS;
	return TargetOS::Unknown;
}

TargetOS Target::Host()
{
#if defined(_WIN32)
	return TargetOS::Windows;
#elif defined(__APPLE__)
	return TargetOS::MacOS;
#elif defined(__linux__)
	return TargetOS::Linux;
#else
	return TargetOS::Unknown;
#endif
}

ehs::Str_8 Target::Name(TargetOS os)
{
	switch (os)
	{
	case TargetOS::Linux: return "linux";
	case TargetOS::Windows: return "windows";
	case TargetOS::MacOS: return "macos";
	default: return "unknown";
	}
}

ehs::Str_8 Target::DefaultHeapPath(TargetOS os)
{
	switch (os)
	{
	case TargetOS::Windows: return "std/windows/Heap";
	case TargetOS::MacOS: return "std/macos/Heap";
	case TargetOS::Linux:
	default: return "std/linux/Heap";
	}
}

bool Target::UsesSysVAbi(TargetOS os)
{
	return os != TargetOS::Windows;
}

bool Target::SupportsSyscall(TargetOS os)
{
	return os == TargetOS::Linux || os == TargetOS::MacOS;
}

bool Target::CanLinkExecutable(TargetOS os)
{
	return os == TargetOS::Linux || os == TargetOS::Windows || os == TargetOS::MacOS;
}

static bool PathHasSegment(const ehs::Str_8 &path, const ehs::Str_8 &seg)
{
	ehs::Str_8 lower = path.GetLower();

	// Only match a full path segment: /seg/, \seg\, or trailing /seg (before optional .ext).
	for (ehs::UInt_64 i = 0; i + seg.Size() <= lower.Size(); ++i)
	{
		bool sepBefore = (i == 0) || lower[i - 1] == '/' || lower[i - 1] == '\\';
		if (!sepBefore)
			continue;

		bool match = true;
		for (ehs::UInt_64 c = 0; c < seg.Size(); ++c)
		{
			if (lower[i + c] != seg[c])
			{
				match = false;
				break;
			}
		}
		if (!match)
			continue;

		ehs::UInt_64 after = i + seg.Size();
		if (after == lower.Size() || lower[after] == '/' || lower[after] == '\\' || lower[after] == '.')
			return true;
	}

	return false;
}

TargetOS Target::DetectFromPath(const ehs::Str_8 &path)
{
	if (PathHasSegment(path, "windows"))
		return TargetOS::Windows;
	if (PathHasSegment(path, "macos") || PathHasSegment(path, "darwin"))
		return TargetOS::MacOS;
	if (PathHasSegment(path, "linux"))
		return TargetOS::Linux;
	return TargetOS::Unknown;
}

bool Target::RequireTargetMatch(TargetOS unitOs, TargetOS targetOs, const ehs::Str_8 &path)
{
	if (unitOs == TargetOS::Unknown || targetOs == TargetOS::Unknown)
		return true;

	if (unitOs != targetOs)
	{
		ehs::Console::Write_8("OS-specific unit \"" + path + "\" is for " + Name(unitOs) +
			" but --target is " + Name(targetOs) +
			". Use matching std/<os>/ units, or build OS-native libraries on " + Name(unitOs) + ".");
		return false;
	}

	return true;
}
