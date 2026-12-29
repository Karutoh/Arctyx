#include "arctyx/compiler/Target.h"

#include <ehs/io/Console.h>

#if defined(__APPLE__)
#include <mach-o/dyld.h>
#include <limits.h>
#include <unistd.h>
#elif defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <io.h>
#include <windows.h>
#else
#include <unistd.h>
#endif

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

static bool SourceExists(const ehs::Str_8 &path);

static const char *kSourceExt = ".actx";

static ehs::Str_8 ExecutableDir()
{
#if defined(__APPLE__)
	char buf[PATH_MAX];
	uint32_t size = sizeof(buf);
	if (_NSGetExecutablePath(buf, &size) != 0)
		return {};
	ehs::UInt_64 n = 0;
	while (buf[n])
		++n;
	while (n > 0 && buf[n - 1] != '/')
		--n;
	if (n <= 0)
		return {};
	buf[n] = 0;
	return ehs::Str_8(buf);
#elif defined(_WIN32)
	char buf[MAX_PATH];
	DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
	if (!n || n >= MAX_PATH)
		return {};
	while (n > 0 && buf[n - 1] != '\\' && buf[n - 1] != '/')
		--n;
	if (n <= 0)
		return {};
	buf[n] = 0;
	return ehs::Str_8(buf);
#else
	char buf[4096];
	ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
	if (n <= 0)
		return {};
	buf[n] = 0;
	while (n > 0 && buf[n - 1] != '/')
		--n;
	if (n <= 0)
		return {};
	buf[n] = 0;
	return ehs::Str_8(buf);
#endif
}

static ehs::Str_8 ParentDir(const ehs::Str_8 &dir)
{
	if (dir.Size() < 2)
		return {};

	ehs::UInt_64 end = dir.Size();
	while (end > 0 && (dir[end - 1] == '/' || dir[end - 1] == '\\'))
		--end;
	while (end > 0 && dir[end - 1] != '/' && dir[end - 1] != '\\')
		--end;
	if (!end)
		return {};
	return ehs::Str_8(&dir[0], end);
}

static bool HeapUnitPresent(const ehs::Str_8 &dir)
{
	if (!dir.Size())
		return false;

	static const char *kNames[] = {
		"Heap",
		"Heap_Windows",
		"Heap_Linux",
		"Heap_MacOS",
		"Heap_X64",
		"Heap_AARCH64",
		"Heap_X64_Linux",
		"Heap_X64_Windows",
		"Heap_X64_MacOS",
		"Heap_AARCH64_Linux",
		"Heap_AARCH64_Windows",
		"Heap_AARCH64_MacOS",
	};

	for (ehs::UInt_64 i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
	{
		if (SourceExists(dir + kNames[i] + kSourceExt))
			return true;
	}
	return false;
}

static ehs::Str_8 ArctyxRootDir()
{
	ehs::Str_8 exeDir = ExecutableDir();
	if (HeapUnitPresent(exeDir))
		return exeDir;

	ehs::Str_8 parent = ParentDir(exeDir);
	if (HeapUnitPresent(parent))
		return parent;

	return exeDir;
}

ehs::Str_8 Target::DefaultHeapPath(TargetOS os)
{
	(void)os;
	ehs::Str_8 root = ArctyxRootDir();
	if (!root.Size())
		return "Heap";
	return root + "Heap";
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
			". Use a matching source for that target, or build OS-native libraries on " + Name(unitOs) + ".");
		return false;
	}

	return true;
}

static char AsciiLower(char c)
{
	if (c >= 'A' && c <= 'Z')
		return (char)(c - 'A' + 'a');
	return c;
}

static bool SourceExists(const ehs::Str_8 &path)
{
	if (!path.Size())
		return false;
#if defined(_WIN32)
	return _access(&path[0], 0) == 0;
#else
	return access(&path[0], F_OK) == 0;
#endif
}

static ehs::Str_8 DirectoryPrefix(const ehs::Str_8 &path)
{
	ehs::UInt_64 slash = 0;
	bool found = false;
	for (ehs::UInt_64 i = 0; i < path.Size(); ++i)
	{
		if (path[i] == '/' || path[i] == '\\')
		{
			slash = i;
			found = true;
		}
	}
	if (!found)
		return {};
	return ehs::Str_8(&path[0], slash + 1);
}

static ehs::Str_8 FileNameOf(const ehs::Str_8 &path)
{
	ehs::Str_8 dir = DirectoryPrefix(path);
	if (!dir.Size())
		return path;
	return ehs::Str_8(&path[dir.Size()], path.Size() - dir.Size());
}

static bool SplitSourceName(const ehs::Str_8 &fileName, ehs::Str_8 &stem, ehs::Str_8 &ext)
{
	const ehs::Str_8 known(kSourceExt);
	if (fileName.Size() <= known.Size())
		return false;
	ehs::Str_8 tail(&fileName[fileName.Size() - known.Size()], known.Size());
	if (tail.GetLower() != known)
		return false;
	stem = ehs::Str_8(&fileName[0], fileName.Size() - known.Size());
	ext = tail;
	return true;
}

bool Target::HasSourceExtension(const ehs::Str_8 &path)
{
	ehs::Str_8 stem;
	ehs::Str_8 ext;
	return SplitSourceName(FileNameOf(path), stem, ext);
}

static bool StemEndsWithI(const ehs::Str_8 &stem, const char *suffix)
{
	ehs::UInt_64 n = 0;
	while (suffix[n])
		++n;
	if (stem.Size() <= n)
		return false;
	for (ehs::UInt_64 i = 0; i < n; ++i)
	{
		if (AsciiLower(stem[stem.Size() - n + i]) != AsciiLower(suffix[i]))
			return false;
	}
	return true;
}

struct NameTags
{
	bool tagged;
	ehs::Str_8 arch; /* x64, aarch64, or empty */
	TargetOS os;
	ehs::Str_8 logicalStem;
};

static NameTags ParseNameTags(const ehs::Str_8 &stem)
{
	NameTags tags;
	tags.tagged = false;
	tags.os = TargetOS::Unknown;
	tags.logicalStem = stem;

	struct Suffix
	{
		const char *text;
		const char *arch;
		TargetOS os;
	};
	static const Suffix kSuffixes[] = {
		{"_AARCH64_Linux", "aarch64", TargetOS::Linux},
		{"_AARCH64_Windows", "aarch64", TargetOS::Windows},
		{"_AARCH64_MacOS", "aarch64", TargetOS::MacOS},
		{"_X64_Linux", "x64", TargetOS::Linux},
		{"_X64_Windows", "x64", TargetOS::Windows},
		{"_X64_MacOS", "x64", TargetOS::MacOS},
		{"_Linux", "", TargetOS::Linux},
		{"_Windows", "", TargetOS::Windows},
		{"_MacOS", "", TargetOS::MacOS},
		{"_AARCH64", "aarch64", TargetOS::Unknown},
		{"_X64", "x64", TargetOS::Unknown},
	};

	for (ehs::UInt_64 i = 0; i < sizeof(kSuffixes) / sizeof(kSuffixes[0]); ++i)
	{
		if (!StemEndsWithI(stem, kSuffixes[i].text))
			continue;
		ehs::UInt_64 n = 0;
		while (kSuffixes[i].text[n])
			++n;
		tags.tagged = true;
		tags.arch = kSuffixes[i].arch;
		tags.os = kSuffixes[i].os;
		tags.logicalStem = ehs::Str_8(&stem[0], stem.Size() - n);
		return tags;
	}
	return tags;
}

static ehs::Str_8 ArchSuffix(const ehs::Str_8 &archName)
{
	ehs::Str_8 lower = archName.GetLower();
	if (lower == "aarch64")
		return "AARCH64";
	if (lower == "x64")
		return "X64";
	return {};
}

static ehs::Str_8 OsSuffix(TargetOS os)
{
	switch (os)
	{
	case TargetOS::Linux: return "Linux";
	case TargetOS::Windows: return "Windows";
	case TargetOS::MacOS: return "MacOS";
	default: return {};
	}
}

static ehs::Str_8 JoinTagged(const ehs::Str_8 &dir, const ehs::Str_8 &stem, const ehs::Str_8 &tag, const ehs::Str_8 &ext)
{
	if (!tag.Size())
		return dir + stem + ext;
	return dir + stem + "_" + tag + ext;
}

ehs::Str_8 Target::SelectSource(const ehs::Str_8 &requestedPath, const ehs::Str_8 &archName,
	TargetOS targetOs, ehs::Str_8 &error)
{
	error = {};
	ehs::Str_8 fileName = FileNameOf(requestedPath);
	ehs::Str_8 stem;
	ehs::Str_8 ext;
	if (!SplitSourceName(fileName, stem, ext))
		return requestedPath;

	ehs::Str_8 arch = archName.GetLower();
	NameTags tags = ParseNameTags(stem);
	if (tags.tagged)
	{
		if (tags.arch.Size() && tags.arch != arch)
		{
			error = "Source \"" + requestedPath + "\" is for " + tags.arch +
				" but --arch is " + arch + ".";
			return {};
		}
		if (tags.os != TargetOS::Unknown && tags.os != targetOs)
		{
			error = "Source \"" + requestedPath + "\" is for " + Name(tags.os) +
				" but --target is " + Name(targetOs) + ".";
			return {};
		}
		if (!SourceExists(requestedPath))
		{
			error = "Could not open source \"" + requestedPath + "\".";
			return {};
		}
		return requestedPath;
	}

	ehs::Str_8 dir = DirectoryPrefix(requestedPath);
	ehs::Str_8 archTag = ArchSuffix(arch);
	ehs::Str_8 osTag = OsSuffix(targetOs);
	ehs::Str_8 candidates[4];
	ehs::UInt_64 count = 0;
	if (archTag.Size() && osTag.Size())
		candidates[count++] = JoinTagged(dir, stem, archTag + "_" + osTag, ext);
	if (osTag.Size())
		candidates[count++] = JoinTagged(dir, stem, osTag, ext);
	if (archTag.Size())
		candidates[count++] = JoinTagged(dir, stem, archTag, ext);
	candidates[count++] = requestedPath;

	for (ehs::UInt_64 i = 0; i < count; ++i)
	{
		if (SourceExists(candidates[i]))
			return candidates[i];
	}

	error = "Could not open source \"" + requestedPath + "\" for --arch " + arch +
		" --target " + Name(targetOs) + ".";
	return {};
}

ehs::Str_8 Target::FallbackSource(const ehs::Str_8 &requestedPath, const ehs::Str_8 &selectedPath)
{
	if (!requestedPath.Size() || requestedPath == selectedPath)
		return {};
	if (!SourceExists(requestedPath))
		return {};
	return requestedPath;
}
