#include "Core/Log.h"

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <mutex>
#include <vector>

namespace
{
std::mutex GLogMutex;
FLog::FSink GSink;
std::atomic<ELogVerbosity> GMinVerbosity{ELogVerbosity::Log};

void DefaultSink(ELogVerbosity Verbosity, const char* Category, const std::string& Message)
{
	std::fprintf(stderr, "[%s] %s: %s\n", LexToString(Verbosity), Category, Message.c_str());
}
} // namespace

const char* LexToString(ELogVerbosity Verbosity)
{
	switch (Verbosity)
	{
		case ELogVerbosity::Fatal:
			return "Fatal";
		case ELogVerbosity::Error:
			return "Error";
		case ELogVerbosity::Warning:
			return "Warning";
		case ELogVerbosity::Log:
			return "Log";
		case ELogVerbosity::Verbose:
			return "Verbose";
	}
	return "Unknown";
}

void FLog::Logf(ELogVerbosity Verbosity, const char* Category, const char* Format, ...)
{
	// Lower enum values are more severe.
	if (static_cast<uint8>(Verbosity) > static_cast<uint8>(GMinVerbosity.load()))
	{
		return;
	}

	va_list Args;
	va_start(Args, Format);
	va_list ArgsCopy;
	va_copy(ArgsCopy, Args);
	const int Length = std::vsnprintf(nullptr, 0, Format, Args);
	va_end(Args);

	std::string Message;
	if (Length > 0)
	{
		std::vector<char> Buffer(static_cast<size_t>(Length) + 1);
		std::vsnprintf(Buffer.data(), Buffer.size(), Format, ArgsCopy);
		Message.assign(Buffer.data(), static_cast<size_t>(Length));
	}
	va_end(ArgsCopy);

	std::lock_guard<std::mutex> Lock(GLogMutex);
	if (GSink)
	{
		GSink(Verbosity, Category, Message);
	}
	else
	{
		DefaultSink(Verbosity, Category, Message);
	}
}

void FLog::SetSink(FSink NewSink)
{
	std::lock_guard<std::mutex> Lock(GLogMutex);
	GSink = std::move(NewSink);
}

void FLog::SetMinVerbosity(ELogVerbosity NewMinVerbosity)
{
	GMinVerbosity.store(NewMinVerbosity);
}

ELogVerbosity FLog::GetMinVerbosity()
{
	return GMinVerbosity.load();
}
