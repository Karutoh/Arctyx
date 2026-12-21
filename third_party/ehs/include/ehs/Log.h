#pragma once

#include "Types.h"
#include "Array.h"
#include "Str.h"

namespace ehs
{
	EHS_LIB_IO Str_8 GetAppName_8();

	EHS_LIB_IO const Char_8* GetAcronym_8();

	class Log;

	typedef void (*LogRaisedCb)(const Log &);
	typedef void (*LogOutputCb)(const Array<Log> &);

	enum class LogType : UInt_8
	{
		SUCCESS,
		ERR,
		WARN,
		INFO
	};

	class EHS_LIB_IO Log
	{
	private:
		static void DefaultRaisedCb(const Log &log);

		static void DefaultOutputCb(const Array<Log> &logs);

        static LogRaisedCb raisedCb;
		static LogOutputCb outputCb;
		static Array<Log> logs;
		static Log lastLog;
		static bool immediate;
		LogType type;
		Array<Str_8> tags;
		UInt_64 code;
		Str_8 msg;

	public:
		static void OnExit();

        static void Raise(Log log);

		static void EnableImmediateMode(bool enable);

		Log();

		Log(LogType type, const Str_8 &tags, UInt_64 code, Str_8 msg);

        Log(LogType type, Array<Str_8> tags, UInt_64 code, Str_8 msg);

		Log(Log &&log) noexcept;

		Log(const Log &log);

		Log &operator=(Log &&log) noexcept;

        Log &operator=(const Log &log);

		LogType GetType() const;

		Str_8 ToStr() const;
	};
}

#ifndef EHS_LOG_INT
	#ifdef EHS_DEBUG
		#define EHS_LOG_INT(type, code, msg) ehs::Log::Raise(ehs::Log((type), ehs::Str_8(ehs::GetAcronym_8()) + ", " + EHS_FILE + ", " + EHS_FUNC + ", " + ehs::Str_8::FromNum((ehs::UInt_32)EHS_LINE), (code), (msg)))
	#else
		#define EHS_LOG_INT(type, code, msg) ehs::Log::Raise(ehs::Log((type), ehs::Str_8(ehs::GetAcronym_8()) + ", " + EHS_FUNC, (code), (msg)))
	#endif
#endif

#ifndef EHS_LOG
	#ifdef EHS_DEBUG
		#define EHS_LOG(type, code, msg) ehs::Log::Raise(ehs::Log((type), ehs::Str_8(ehs::GetAppName_8()) + ", " + EHS_FILE + ", " + EHS_FUNC + ", " + ehs::Str_8::FromNum((ehs::UInt_32)EHS_LINE), (code), (msg)))
	#else
		#define EHS_LOG(type, code, msg) ehs::Log::Raise(ehs::Log((type), ehs::Str_8(ehs::GetAppName_8()) + ", " + EHS_FUNC, (code), (msg)))
	#endif
#endif

#ifndef EHS_LOG_SUCCESS
	#define EHS_LOG_SUCCESS() ehs::Log::Raise({})
#endif
