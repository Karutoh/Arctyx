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

	if (!targetSet)
		targetOs = Target::Host();

	if (args.Size() > argi)
		inputPath = args[argi++].RemoveAll("\"");
	if (args.Size() > argi)
		outputPath = args[argi].RemoveAll("\"");
	else if (libraryMode)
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
