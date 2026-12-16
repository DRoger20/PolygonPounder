#include "Core/Assert.h"

#include "Core/Log.h"

#include <cstdlib>

namespace
{
FAssertHandler GAssertHandler = nullptr;
}

void SetAssertHandler(FAssertHandler NewHandler)
{
	GAssertHandler = NewHandler;
}

void CallAssertHandler(const char* Expression, const char* File, int32 Line, const char* Message)
{
	if (GAssertHandler != nullptr)
	{
		GAssertHandler(Expression, File, Line, Message);
	}
}

void ReportAssertFailure(const char* Expression, const char* File, int32 Line, const char* Message)
{
	FLog::Logf(ELogVerbosity::Fatal,
			   "Assert",
			   "Check failed: %s (%s:%d)%s%s",
			   Expression,
			   File,
			   Line,
			   Message != nullptr ? " - " : "",
			   Message != nullptr ? Message : "");
	CallAssertHandler(Expression, File, Line, Message);
	std::abort();
}
