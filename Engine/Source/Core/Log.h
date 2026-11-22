#pragma once

#include "Core/CoreTypes.h"

#include <functional>
#include <string>

enum class ELogVerbosity : uint8
{
	Fatal,
	Error,
	Warning,
	Log,
	Verbose
};

/** Returns a short display name such as "Warning". */
const char* LexToString(ELogVerbosity Verbosity);

/** Thread safe logging facility with a replaceable sink. */
class FLog
{
public:
	using FSink = std::function<void(ELogVerbosity, const char* Category, const std::string& Message)>;

	/** printf style logging. Messages above the minimum verbosity are discarded. */
	static void Logf(ELogVerbosity Verbosity, const char* Category, const char* Format, ...)
#if defined(__GNUC__) || defined(__clang__)
		__attribute__((format(printf, 3, 4)))
#endif
		;

	/** Replaces the output sink. Passing an empty function restores the default stderr sink. */
	static void SetSink(FSink NewSink);

	/** Messages less severe than this are dropped. Default is Log. */
	static void SetMinVerbosity(ELogVerbosity NewMinVerbosity);
	static ELogVerbosity GetMinVerbosity();
};

#define PP_LOG(Category, Verbosity, ...) FLog::Logf(ELogVerbosity::Verbosity, #Category, __VA_ARGS__)
