#include "ehs/Log.h"

#include "ehs/io/Console.h"
#include "ehs/io/File.h"

namespace ehs
{
    void Log::DefaultRaisedCb(const Log &log)
    {
        // A failed console write raises a log of its own.
        thread_local bool writing = false;
        if (writing)
            return;

        writing = true;
        Console::Write_8(log.ToStr());
        writing = false;
    }

    void Log::DefaultOutputCb(const Array<Log> &logs)
    {
        File output("Logs.txt", Mode::WRITE, Disposition::CREATE_PERSISTENT);
        output.SeekBeginning();

        for (UInt_64 i = 0; i < logs.Size(); ++i)
            output.WriteStr_8(logs[i].ToStr() + "\n");
    }

    LogRaisedCb Log::raisedCb = DefaultRaisedCb;
    LogOutputCb Log::outputCb = DefaultOutputCb;
    Array<Log> Log::logs;
    Log Log::lastLog;
    bool Log::immediate = false;

    void Log::OnExit()
    {
        if (lastLog.GetType() != LogType::SUCCESS)
            logs.Push(lastLog);

        lastLog = {};

        if (outputCb)
            outputCb(logs);
    }

    void Log::Raise(Log log)
    {
        if (log.GetType() == LogType::INFO || (log.GetType() != LogType::SUCCESS && immediate))
            if (raisedCb)
                raisedCb(log);

        if (lastLog.GetType() != LogType::SUCCESS)
            logs.Push((Log&&)lastLog);

        lastLog = (Log&&)log;
    }

    void Log::EnableImmediateMode(const bool enable)
    {
        immediate = enable;
    }

    Log::Log()
        : type(LogType::SUCCESS), code(0)
    {
    }

    Log::Log(LogType type, const Str_8 &tags, const UInt_64 code, Str_8 msg)
    : type(type), code(code), msg((Str_8&&)msg)
    {
        const Vector<Str_8> tmpTags = tags.Split(", ");

        this->tags = Array<Str_8>(&tmpTags[0], tmpTags.Size());
    }

    Log::Log(LogType type, Array<Str_8> tags, const UInt_64 code, Str_8 msg)
        : type(type), tags((Array<Str_8>&&)tags), code(code), msg((Str_8&&)msg)
    {
    }

    Log::Log(Log &&log) noexcept
        : type(log.type), tags((Array<Str_8>&&)log.tags), code(log.code), msg((Str_8&&)log.msg)
    {
        log.type = LogType::INFO;
        log.code = 0;
    }

    Log::Log(const Log &log)
        : type(log.type), tags(log.tags), code(log.code), msg(log.msg)
    {
    }

    Log & Log::operator=(Log &&log) noexcept
    {
        if (this == &log)
            return *this;

        type = log.type;
        tags = (Array<Str_8>&&)log.tags;
        code = log.code;
        msg = (Str_8&&)log.msg;

        log.type = LogType::INFO;
        log.code = 0;

        return *this;
    }

    Log& Log::operator=(const Log &log)
    {
        if (this == &log)
            return *this;

        type = log.type;
        tags = log.tags;
        code = log.code;
        msg = log.msg;

        return *this;
    }

    LogType Log::GetType() const
    {
        return type;
    }

	Str_8 Log::ToStr() const
	{
		Str_8 result = "<";

        switch (type)
        {
            case LogType::SUCCESS:
            {
                result += "Success";
                break;
            }
            case LogType::ERR:
            {
                result += "Error";
                break;
            }
            case LogType::WARN:
            {
                result += "Warning";
                break;
            }
            case LogType::INFO:
            {
                result += "Information";
            }
        }

        result += ">[";

		for (UInt_64 i = 0; i < tags.Size(); ++i)
		{
			result += tags[i];

			if (i != tags.Size() - 1)
				result += ", ";
		}

		result += "](" + Str_8::FromNum(code) + "): " + msg;

		return result;
	}
}
