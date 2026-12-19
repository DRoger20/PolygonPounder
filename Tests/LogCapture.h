#pragma once

#include "Core/Log.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <vector>

/** Collects what is logged while it exists instead of writing it: warnings and errors, or less important lines too. */
class FScopedLogCapture
{
public:
	explicit FScopedLogCapture(ELogVerbosity Least = ELogVerbosity::Warning)
	{
		FLog::SetSink(
			[this, Least](ELogVerbosity Verbosity, const char* Category, const std::string& Message)
			{
				if (Verbosity <= Least)
				{
					Messages.push_back(Message);
				}
				if (Verbosity <= ELogVerbosity::Error)
				{
					Errors += std::string(Errors.empty() ? "" : "; ") + Category + ": " + Message;
				}
			});
	}

	~FScopedLogCapture() { FLog::SetSink(nullptr); }

	FScopedLogCapture(const FScopedLogCapture&) = delete;
	FScopedLogCapture& operator=(const FScopedLogCapture&) = delete;

	/** How many messages contain a text. */
	int Count(std::string_view Text) const
	{
		return static_cast<int>(std::count_if(Messages.begin(),
											  Messages.end(),
											  [Text](const std::string& Message)
											  { return Message.find(Text) != std::string::npos; }));
	}

	/** The errors logged so far, or a note that there were none. */
	std::string GetErrors() const { return Errors.empty() ? std::string("no error was logged") : Errors; }

	/** The lines collected, in order. */
	std::vector<std::string> Messages;

private:
	std::string Errors;
};
