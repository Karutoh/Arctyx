#include <ehs/EHS.h>
#include <ehs/io/Console.h>
#include <ehs/io/File.h>

#include "arctyx/Arctyx.h"
#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/Compiler.h"
#include "arctyx/compiler/Target.h"
#include "arctyx/linker/Linker.h"

#if !defined(_WIN32)
#include <sys/stat.h>
#include <unistd.h>
#else
#include <io.h>
#endif
#if defined(__APPLE__)
#include <cstdlib>
#endif

static ehs::Str_8 HostArchName()
{
#if defined(__aarch64__) || defined(_M_ARM64)
	return "aarch64";
#else
	return "x64";
#endif
}

static void MakeRunnable(const ehs::Str_8 &path, bool macho)
{
#if !defined(_WIN32)
	chmod(path, 0755);
#else
	(void)path;
#endif
#if defined(__APPLE__)
	if (macho)
	{
		ehs::Str_8 cmd = "codesign --force --sign - \"";
		cmd += path;
		cmd += "\"";
		std::system(cmd);
	}
#else
	(void)macho;
#endif
}

static char AsciiLower(char c)
{
	if (c >= 'A' && c <= 'Z')
		return (char)(c - 'A' + 'a');
	return c;
}

static ehs::Str_8 TrimCopy(const ehs::Str_8 &text)
{
	ehs::UInt_64 begin = 0;
	ehs::UInt_64 end = text.Size();
	while (begin < end && (text[begin] == ' ' || text[begin] == '\t' || text[begin] == '\r'))
		++begin;
	while (end > begin && (text[end - 1] == ' ' || text[end - 1] == '\t' || text[end - 1] == '\r'))
		--end;
	if (begin == 0 && end == text.Size())
		return text;
	return ehs::Str_8(&text[begin], end - begin);
}

static bool EqualsIgnoreCase(const ehs::Str_8 &text, const char *want)
{
	ehs::UInt_64 n = 0;
	while (want[n])
		++n;
	if (text.Size() != n)
		return false;
	for (ehs::UInt_64 i = 0; i < n; ++i)
	{
		if (AsciiLower(text[i]) != AsciiLower(want[i]))
			return false;
	}
	return true;
}

static bool EndsWithIgnoreCase(const ehs::Str_8 &path, const char *suffix)
{
	ehs::UInt_64 n = 0;
	while (suffix[n])
		++n;
	if (path.Size() < n)
		return false;
	ehs::UInt_64 off = path.Size() - n;
	for (ehs::UInt_64 i = 0; i < n; ++i)
	{
		if (AsciiLower(path[off + i]) != AsciiLower(suffix[i]))
			return false;
	}
	return true;
}

static bool PathExists(const ehs::Str_8 &path)
{
	if (!path.Size())
		return false;
#if defined(_WIN32)
	return _access(&path[0], 0) == 0;
#else
	return access(&path[0], F_OK) == 0;
#endif
}

static ehs::Str_8 DirectoryOf(const ehs::Str_8 &path)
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

static bool IsAbsolutePath(const ehs::Str_8 &path)
{
	if (!path.Size())
		return false;
	if (path[0] == '/' || path[0] == '\\')
		return true;
#if defined(_WIN32)
	if (path.Size() >= 2 && path[1] == ':')
		return true;
#endif
	return false;
}

static ehs::Str_8 JoinPath(const ehs::Str_8 &dir, const ehs::Str_8 &rel)
{
	if (!rel.Size())
		return dir;
	if (!dir.Size() || IsAbsolutePath(rel))
		return rel;
	ehs::Str_8 out = dir;
	char last = dir[dir.Size() - 1];
	if (last != '/' && last != '\\')
		out += "/";
	out += rel;
	return out;
}

static bool TruthyValue(const ehs::Str_8 &value)
{
	return EqualsIgnoreCase(value, "1") || EqualsIgnoreCase(value, "true") ||
		EqualsIgnoreCase(value, "yes") || EqualsIgnoreCase(value, "gui");
}

struct ProjectBuild
{
	ehs::Str_8 name;
	ehs::Str_8 entry;
	ehs::Str_8 output;
	ehs::Str_8 arch;
	ehs::Str_8 target;
	ehs::Str_8 mode;
	ehs::Str_8 heap;
	bool gui = false;
	bool sawGui = false;
};

static bool LoadProjectFile(const ehs::Str_8 &path, ProjectBuild &project, ehs::Str_8 &error)
{
	if (!PathExists(path))
	{
		error = "Project file not found: " + path;
		return false;
	}

	ehs::File file(path, ehs::Mode::READ, ehs::Disposition::OPEN);
	if (!file.IsValid())
	{
		error = "Could not read project file: " + path;
		return false;
	}

	ehs::Str_8 text = file.ReadStr_8(file.Size());
	file.Release();

	ehs::UInt_64 lineStart = 0;
	for (ehs::UInt_64 i = 0; i <= text.Size(); ++i)
	{
		if (i < text.Size() && text[i] != '\n')
			continue;

		ehs::Str_8 line = TrimCopy(ehs::Str_8(&text[lineStart], i - lineStart));
		lineStart = i + 1;
		if (!line.Size() || line[0] == '#')
			continue;

		ehs::UInt_64 eq = line.Size();
		for (ehs::UInt_64 c = 0; c < line.Size(); ++c)
		{
			if (line[c] == '=')
			{
				eq = c;
				break;
			}
		}
		if (eq == 0 || eq >= line.Size())
			continue;

		ehs::Str_8 key = TrimCopy(ehs::Str_8(&line[0], eq));
		ehs::Str_8 value = TrimCopy(ehs::Str_8(&line[eq + 1], line.Size() - eq - 1));
		if (EqualsIgnoreCase(key, "name"))
			project.name = value;
		else if (EqualsIgnoreCase(key, "entry"))
			project.entry = value;
		else if (EqualsIgnoreCase(key, "output"))
			project.output = value;
		else if (EqualsIgnoreCase(key, "arch"))
			project.arch = value;
		else if (EqualsIgnoreCase(key, "target"))
			project.target = value;
		else if (EqualsIgnoreCase(key, "mode"))
			project.mode = value;
		else if (EqualsIgnoreCase(key, "heap"))
			project.heap = value;
		else if (EqualsIgnoreCase(key, "gui"))
		{
			project.sawGui = true;
			project.gui = TruthyValue(value);
		}
	}

	if (!project.entry.Size())
	{
		error = "Project file is missing entry=: " + path;
		return false;
	}

	return true;
}

int main()
{
	ehs::Initialize("Arctyx", "Alpha", {1, 0, 0});
	ehs::Log::EnableImmediateMode(true);

	Arctyx::Initialize();

	ehs::Str_8 inputPath = "../Main.arc";
	ehs::Str_8 outputPath = "Main";
	ehs::Str_8 heapPath;
	ehs::Str_8 archName = HostArchName();
	TargetOS targetOs = Target::Host();
	bool libraryMode = false;
	bool sharedMode = false;
	bool targetSet = false;
	bool archSet = false;
	bool debugEnabled = false;
	bool guiSubsystem = false;

	ehs::Vector<ehs::Str_8> args = ehs::Console::GetArgs_8();
	ehs::UInt_64 argi = 1;
	while (argi < args.Size())
	{
		if (args[argi] == "-g" || args[argi] == "--debug")
		{
			debugEnabled = true;
			++argi;
			continue;
		}

		if (args[argi] == "--gui")
		{
			guiSubsystem = true;
			++argi;
			continue;
		}

		if (args[argi] == "--library")
		{
			libraryMode = true;
			++argi;
			continue;
		}

		if (args[argi] == "--shared")
		{
			sharedMode = true;
			++argi;
			continue;
		}

		if (args[argi] == "--arch")
		{
			++argi;
			if (argi >= args.Size())
			{
				ehs::Console::Write_8("Missing name after --arch (e.g. x64, aarch64).");
				Arctyx::Uninitialize();
				ehs::Uninitialize();
				return 1;
			}

			archName = args[argi++].RemoveAll("\"");
			archSet = true;
			continue;
		}

		if (args[argi] == "--target")
		{
			++argi;
			if (argi >= args.Size())
			{
				ehs::Console::Write_8("Missing OS after --target (linux|windows|macos).");
				Arctyx::Uninitialize();
				ehs::Uninitialize();
				return 1;
			}

			targetOs = Target::Parse(args[argi++].RemoveAll("\""));
			if (targetOs == TargetOS::Unknown)
			{
				ehs::Console::Write_8("Unknown --target; use linux, windows, or macos.");
				Arctyx::Uninitialize();
				ehs::Uninitialize();
				return 1;
			}
			targetSet = true;
			continue;
		}

		if (args[argi] == "--heap")
		{
			++argi;
			if (argi >= args.Size())
			{
				ehs::Console::Write_8("Missing path after --heap.");
				Arctyx::Uninitialize();
				ehs::Uninitialize();
				return 1;
			}

			heapPath = args[argi++].RemoveAll("\"");
			continue;
		}

		break;
	}

	bool outputSet = false;
	bool projectBuild = false;
	if (args.Size() > argi)
		inputPath = args[argi++].RemoveAll("\"");
	if (args.Size() > argi)
	{
		outputPath = args[argi].RemoveAll("\"");
		outputSet = true;
	}

	if (EndsWithIgnoreCase(inputPath, ".arctyx"))
	{
		ProjectBuild project;
		ehs::Str_8 projectError;
		if (!LoadProjectFile(inputPath, project, projectError))
		{
			ehs::Console::Write_8(projectError);
			Arctyx::Uninitialize();
			ehs::Uninitialize();
			return 1;
		}

		projectBuild = true;
		ehs::Str_8 projectDir = DirectoryOf(inputPath);
		ehs::Console::Write_8("Using project " + inputPath + ".");

		if (!archSet && project.arch.Size())
			archName = project.arch;
		if (!targetSet && project.target.Size())
		{
			targetOs = Target::Parse(project.target);
			if (targetOs == TargetOS::Unknown)
			{
				ehs::Console::Write_8("Unknown project target \"" + project.target + "\"; use linux, windows, or macos.");
				Arctyx::Uninitialize();
				ehs::Uninitialize();
				return 1;
			}
			targetSet = true;
		}
		if (!debugEnabled && EqualsIgnoreCase(project.mode, "debug"))
			debugEnabled = true;
		if (!guiSubsystem && project.sawGui)
			guiSubsystem = project.gui;
		if (!heapPath.Size() && project.heap.Size())
			heapPath = JoinPath(projectDir, project.heap);

		inputPath = JoinPath(projectDir, project.entry);
		if (!outputSet)
		{
			if (project.output.Size())
				outputPath = JoinPath(projectDir, project.output);
			else if (project.name.Size())
				outputPath = JoinPath(projectDir, project.name);
			else
				outputPath = JoinPath(projectDir, "out");
		}
	}

	if (!targetSet)
		targetOs = Target::Host();

	if (!outputSet)
	{
		if (libraryMode)
			outputPath = "out.arclib";
		else if (sharedMode)
		{
			if (targetOs == TargetOS::Windows)
				outputPath = "out.dll";
			else if (targetOs == TargetOS::MacOS)
				outputPath = "out.dylib";
			else
				outputPath = "out.so";
		}
		else if (projectBuild && targetOs == TargetOS::Windows &&
			!EndsWithIgnoreCase(outputPath, ".exe"))
			outputPath += ".exe";
	}

	if (!Architecture::Has(archName))
	{
		ehs::Console::Write_8("Unknown --arch \"" + archName + "\". Loaded architectures:");
		ehs::Array<ehs::Str_8> names = Architecture::Names();
		for (ehs::UInt_64 i = 0; i < names.Size(); ++i)
			ehs::Console::Write_8("  " + names[i]);
		if (!names.Size())
			ehs::Console::Write_8("  (none — check <ArctyxTools-dir>/plugins/architectures)");
		Arctyx::Uninitialize();
		ehs::Uninitialize();
		return 1;
	}
	(void)archSet;

	ehs::Str_8 sourceRequest = inputPath;
	ehs::Str_8 selectError;
	ehs::Str_8 selectedPath = Target::SelectSource(inputPath, archName, targetOs, selectError);
	if (!selectedPath.Size())
	{
		ehs::Console::Write_8(selectError);
		Arctyx::Uninitialize();
		ehs::Uninitialize();
		return 1;
	}
	if (selectedPath != inputPath)
		ehs::Console::Write_8("Using " + selectedPath + " for " + inputPath + ".");
	inputPath = selectedPath;

	ehs::Console::Write_8("Reading " + inputPath + "...");
	ehs::File file(inputPath, ehs::Mode::READ, ehs::Disposition::OPEN);
	ehs::Str_8 code = file.ReadStr_8(file.Size());
	file.Release();

	Compiler arctyxCompiler(archName, "Arctyx", "Main");
	if (!arctyxCompiler.GetArchitecture())
	{
		ehs::Console::Write_8("Failed to initialize architecture \"" + archName + "\".");
		Arctyx::Uninitialize();
		ehs::Uninitialize();
		return 1;
	}
	arctyxCompiler.SetSourcePath(inputPath);
	arctyxCompiler.SetSourceRequest((ehs::Str_8 &&)sourceRequest);
	arctyxCompiler.SetTargetOS(targetOs);
	arctyxCompiler.SetDebugEnabled(debugEnabled);
	arctyxCompiler.SetGuiSubsystem(guiSubsystem);
	if (libraryMode)
		arctyxCompiler.SetMode(CompileMode::Library);
	else if (sharedMode)
		arctyxCompiler.SetMode(CompileMode::Shared);
	if (heapPath.Size())
		arctyxCompiler.SetHeapPath((ehs::Str_8 &&)heapPath);

	ehs::Console::Write_8("Compiling " + inputPath + " → " + outputPath +
		" (arch " + archName + ", target " + Target::Name(targetOs) +
		(libraryMode ? ", library" : "") +
		(sharedMode ? ", shared" : "") +
		(debugEnabled ? ", debug" : "") + ")...");
	ehs::Vector<ehs::Byte> machineCode = arctyxCompiler.Compile(code);

	if (!machineCode.Size() && !(libraryMode && arctyxCompiler.GetTemplateSource().Size()))
	{
		ehs::Console::Write_8("Compile failed: no machine code produced.");
		Arctyx::Uninitialize();
		ehs::Uninitialize();
		return 1;
	}

	if (libraryMode)
	{
		ehs::Console::Write_8("Writing library " + outputPath + "...");
		if (!Linker::WriteArclib(arctyxCompiler, outputPath))
		{
			ehs::Console::Write_8("Library write failed.");
			Arctyx::Uninitialize();
			ehs::Uninitialize();
			return 1;
		}

		ehs::Console::Write_8("Wrote library: " + outputPath + " (target " + Target::Name(targetOs) + ")");
	}
	else if (sharedMode)
	{
		ehs::Console::Write_8("Linking shared library " + outputPath + "...");
		if (!Linker::LinkShared(arctyxCompiler, outputPath))
		{
			ehs::Console::Write_8("Shared library link failed.");
			Arctyx::Uninitialize();
			ehs::Uninitialize();
			return 1;
		}

		MakeRunnable(outputPath, targetOs == TargetOS::MacOS);
		ehs::Console::Write_8("Wrote shared library: " + outputPath + " (target " + Target::Name(targetOs) + ")");
	}
	else
	{
		ehs::Console::Write_8("Linking " + outputPath + " (" + Target::Name(targetOs) + ")...");
		if (!Linker::LinkExecutable(arctyxCompiler, outputPath))
		{
			ehs::Console::Write_8("Link failed.");
			Arctyx::Uninitialize();
			ehs::Uninitialize();
			return 1;
		}

		MakeRunnable(outputPath, targetOs == TargetOS::MacOS);
		ehs::Console::Write_8("Wrote executable: " + outputPath + " (arch " + archName + ", target " + Target::Name(targetOs) + ")");
	}

	Arctyx::Uninitialize();
	ehs::Uninitialize();

	return 0;
}
