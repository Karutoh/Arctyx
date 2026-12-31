#include "arctyx/Arctyx.h"

#include <ehs/Vector.h>
#include <ehs/Version.h>
#include <ehs/system/Open.h>
#include <ehs/io/Directory.h>
#include <ehs/io/Console.h>

#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/Language.h"
#include "arctyx/compiler/Token.h"
#include "arctyxLang/ArctyxCompiler.h"

#if defined(EHS_OS_MACOS)
#include <mach-o/dyld.h>
#include <limits.h>
#elif defined(EHS_OS_LINUX)
#include <unistd.h>
#elif defined(EHS_OS_WINDOWS)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

ehs::Array<ehs::Open> Arctyx::plugins;

typedef bool (*InitializePlugin)();
typedef ehs::Str_8 (*GetPluginName)();
typedef ehs::Version (*GetPluginVersion)();
typedef bool (*ShutdownPlugin)();

/* plugins/ must be found next to ArctyxTools, not via cwd — Studio chdirs into the project. */
static ehs::Str_8 ExecutableDir()
{
#if defined(EHS_OS_MACOS)
	char buf[PATH_MAX];
	uint32_t size = sizeof(buf);
	if (_NSGetExecutablePath(buf, &size) != 0)
		return ehs::Str_8();
	ehs::UInt_64 n = 0;
	while (buf[n])
		++n;
	while (n > 0 && buf[n - 1] != '/')
		--n;
	if (n <= 0)
		return ehs::Str_8();
	buf[n] = 0;
	return ehs::Str_8(buf);
#elif defined(EHS_OS_LINUX)
	char buf[4096];
	ssize_t n = readlink("/proc/self/exe", buf, sizeof(buf) - 1);
	if (n <= 0)
		return ehs::Str_8();
	buf[n] = 0;
	while (n > 0 && buf[n - 1] != '/')
		--n;
	if (n <= 0)
		return ehs::Str_8();
	buf[n] = 0;
	return ehs::Str_8(buf);
#elif defined(EHS_OS_WINDOWS)
	char buf[MAX_PATH];
	DWORD n = GetModuleFileNameA(nullptr, buf, MAX_PATH);
	if (!n || n >= MAX_PATH)
		return ehs::Str_8();
	while (n > 0 && buf[n - 1] != '\\' && buf[n - 1] != '/')
		--n;
	if (n <= 0)
		return ehs::Str_8();
	buf[n] = 0;
	return ehs::Str_8(buf);
#else
	return ehs::Str_8();
#endif
}

static ehs::Str_8 PluginsRoot()
{
	ehs::Str_8 dir = ExecutableDir();
	if (!dir.Size())
		return ehs::Str_8("plugins");
	return dir + "plugins";
}

static void *RetrievePluginSymbol(ehs::Open &plugin, const char *name)
{
	return plugin.Retrieve(name);
}

static void LoadPluginsFromDir(ehs::Array<ehs::Open> &out, const ehs::Str_8 &dir, const ehs::Str_8 &kindLabel)
{
	#if defined(EHS_OS_MACOS)
		const ehs::Str_8 delimeter = ".dylib";
	#elif defined(EHS_OS_WINDOWS)
		const ehs::Str_8 delimeter = ".dll";
	#else
		const ehs::Str_8 delimeter = ".so";
	#endif

	ehs::Array<ehs::Str_8> files = ehs::Directory::GetAllFiles(dir);
	for (ehs::UInt_64 i = 0; i < files.Size(); ++i)
	{
		if (!files[i].Find(delimeter, nullptr, ehs::SearchPattern::RIGHT_LEFT))
			continue;

		ehs::Open plugin(dir + "/" + files[i]);
		if (!plugin.IsInitialize())
			continue;

		InitializePlugin initFunc = (InitializePlugin)RetrievePluginSymbol(plugin, "InitializePlugin");
		GetPluginName nameFunc = (GetPluginName)RetrievePluginSymbol(plugin, "GetPluginName");
		GetPluginVersion verFunc = (GetPluginVersion)RetrievePluginSymbol(plugin, "GetPluginVersion");

		if (!initFunc || !nameFunc || !verFunc)
		{
			ehs::Console::Write_8("Failed to bind " + kindLabel + " plugin symbols in " + files[i]);
			continue;
		}

		ehs::Str_8 pluginName = nameFunc();
		ehs::Version pluginVersion = verFunc();

		if (!initFunc())
		{
			ehs::Console::Write_8("Failed to initialize plugin " + pluginName + " v" + pluginVersion.major + "." +
				pluginVersion.minor + "." + pluginVersion.patch);

			continue;
		}

		ehs::Console::Write_8("Successfully initialized plugin " + pluginName + " v" + pluginVersion.major + "." +
			pluginVersion.minor + "." + pluginVersion.patch);

		out.Push((ehs::Open &&)plugin);
	}
}

void Arctyx::LoadArchitecturePlugins()
{
	LoadPluginsFromDir(plugins, PluginsRoot() + "/architectures", "architecture");
}

void Arctyx::Initialize()
{
	ehs::Console::Write_8("Loading plugins...");

	LoadArchitecturePlugins();
	if (!RegisterArctyxLanguage())
		ehs::Console::Write_8("Failed to register the Arctyx language.");

	ehs::Console::Write_8("");
}

void Arctyx::Uninitialize()
{
	for (ehs::Size i = 0; i < Architecture::architectures.Size(); ++i)
		delete Architecture::architectures[i];

	Architecture::architectures.Clear();

	for (ehs::UInt_64 i = 0; i < Language::languages.Size(); ++i)
		delete Language::languages[i];

	Language::languages.Clear();

	ehs::Console::Write_8("\nUnloading plugins...");

	for (ehs::UInt_64 i = 0; i < plugins.Size(); ++i)
	{
		GetPluginName nameFunc = (GetPluginName)RetrievePluginSymbol(plugins[i], "GetPluginName");
		GetPluginVersion verFunc = (GetPluginVersion)RetrievePluginSymbol(plugins[i], "GetPluginVersion");
		ShutdownPlugin shutFunc = (ShutdownPlugin)RetrievePluginSymbol(plugins[i], "ShutdownPlugin");

		ehs::Str_8 pluginName = nameFunc();
		ehs::Version pluginVersion = verFunc();

		if (!shutFunc)
		{
			ehs::Console::Write_8("Failed to unload plugin " + pluginName + " v" + pluginVersion.major + "." +
				pluginVersion.minor + "." + pluginVersion.patch);
		}

		ehs::Console::Write_8("Successfully unloaded plugin " + pluginName + " v" + pluginVersion.major + "." +
				pluginVersion.minor + "." + pluginVersion.patch);
	}

	plugins.Clear();
}
