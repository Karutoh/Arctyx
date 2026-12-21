#include <ehs/Str.h>
#include <ehs/Version.h>
#include <ehs/Array.h>
#include <ehs/Serializer.h>

#include "arctyx/Arctyx.h"
#include "arctyx/compiler/Architecture.h"
#include "arctyx/compiler/Language.h"
#include "arctyx/PluginApi.h"

ehs::Serializer<ehs::UInt_64> Assign(const Instruction *ins, const ehs::Byte *data)
{
	(void)ins;
	(void)data;
	// AArch64 Assign encoding is handled by the language codegen Emit* path.
	return ehs::Serializer<ehs::UInt_64>();
}

ARCTYX_PLUGIN_API ehs::Version GetPluginVersion();

ARCTYX_PLUGIN_API bool InitializePlugin()
{
	Architecture aarch64("aarch64");

	// General-purpose registers (AAPCS64 / Windows ARM64).
	for (ehs::UInt_8 i = 0; i < 31; ++i)
	{
		ehs::Str_8 xn = "X" + ehs::Str_8::FromNum((ehs::UInt_32)i);
		ehs::Str_8 wn = "W" + ehs::Str_8::FromNum((ehs::UInt_32)i);
		aarch64.AddRegister({xn, 8, i});
		aarch64.AddRegister({wn, 4, i});
	}

	aarch64.AddRegister({"SP", 8, 31});
	aarch64.AddRegister({"XZR", 8, 31});
	aarch64.AddRegister({"WZR", 4, 31});
	aarch64.AddRegister({"FP", 8, 29}); // X29
	aarch64.AddRegister({"LR", 8, 30}); // X30

	Instruction assign("Assign");
	assign.SetTranslation(Assign);
	aarch64.AddInstruction((Instruction &&)assign);

	aarch64.SetElfMachine(0x00B7); // EM_AARCH64
	aarch64.SetPeMachine(0xAA64);  // IMAGE_FILE_MACHINE_ARM64
	aarch64.SetMachCpu(0x0100000C, 0); // CPU_TYPE_ARM64

	Architecture::Add((Architecture &&)aarch64);

	return true;
}

ARCTYX_PLUGIN_API ehs::Str_8 GetPluginName()
{
	return "aarch64 Architecture";
}

ARCTYX_PLUGIN_API ehs::Version GetPluginVersion()
{
	return {1, 0, 0};
}

ARCTYX_PLUGIN_API bool ShutdownPlugin()
{
	return true;
}
