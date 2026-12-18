#pragma once

#include <ehs/Array.h>

#include "Register.h"
#include "Instruction.h"

class EHS_LIB_IO Architecture
{
private:
	friend class Arctyx;

	ehs::UInt_64 id;
	ehs::Str_8 name;
	ehs::Array<Register> registers;
	ehs::Array<Instruction> instructions;

	/// ELF e_machine (e.g. EM_X86_64=0x3E, EM_AARCH64=0xB7).
	ehs::UInt_16 elfMachine;
	/// PE/COFF Machine (e.g. IMAGE_FILE_MACHINE_AMD64=0x8664, ARM64=0xAA64).
	ehs::UInt_16 peMachine;
	/// Mach-O cpu_type_t (e.g. CPU_TYPE_X86_64, CPU_TYPE_ARM64).
	ehs::UInt_32 machCpuType;
	/// Mach-O cpu_subtype_t.
	ehs::UInt_32 machCpuSubtype;

	static ehs::Array<const Architecture *> architectures;

public:
	Architecture();

	Architecture(ehs::Str_8 name);

	Architecture(Architecture &&arch) noexcept;

	Architecture(const Architecture &arc);

	Architecture &operator=(Architecture &&arc) noexcept;

	Architecture &operator=(const Architecture &arc);

	ehs::UInt_64 GetId() const;

	ehs::Str_8 GetName() const;

	ehs::UInt_16 GetElfMachine() const;

	ehs::UInt_16 GetPeMachine() const;

	ehs::UInt_32 GetMachCpuType() const;

	ehs::UInt_32 GetMachCpuSubtype() const;

	void SetElfMachine(ehs::UInt_16 machine);

	void SetPeMachine(ehs::UInt_16 machine);

	void SetMachCpu(ehs::UInt_32 cpuType, ehs::UInt_32 cpuSubtype);

	bool IsAArch64() const;

	bool HasRegister(const ehs::UInt_64 &id) const;

	bool HasRegister(const ehs::Str_8 &name) const;

	const Register *GetRegister(const ehs::UInt_64 &id) const;

	const Register *GetRegister(const ehs::Str_8 &name) const;

	bool AddRegister(Register reg);

	bool HasInstruction(const ehs::UInt_64 &id) const;

	bool HasInstruction(const ehs::Str_8 &name) const;

	const Instruction *GetInstruction(const ehs::UInt_64 &id) const;

	const Instruction *GetInstruction(const ehs::Str_8 &name) const;

	bool AddInstruction(Instruction ins);

	static bool Has(const ehs::UInt_64 &id);

	static bool Has(const ehs::Str_8 &name);

	static const Architecture *Get(const ehs::UInt_64 &id);

	static const Architecture *Get(const ehs::Str_8 &name);

	static bool Add(Architecture arc);

	/// Names of all loaded architecture plugins (for CLI/IDE).
	static ehs::Array<ehs::Str_8> Names();
};
