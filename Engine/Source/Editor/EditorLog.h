#pragma once

#include "Core/Log.h"

#include <deque>
#include <mutex>
#include <string>
#include <string_view>

struct FEditorLogLine
{
	ELogVerbosity Verbosity = ELogVerbosity::Log;
	std::string Category;
	std::string Message;
};

/**
 * The most recent log lines, for the editor's log panel. The editor routes FLog into it. Thread safe, because engine
 * systems may log from other threads (the audio thread, physics workers).
 */
class FEditorLog
{
public:
	explicit FEditorLog(size_t InMaxLines = 5000) : MaxLines(InMaxLines) {}

	/** Appends a line, dropping the oldest once there are MaxLines. */
	void Add(ELogVerbosity Verbosity, std::string_view Category, std::string Message);

	void Clear();

	size_t GetNumLines() const;

	/** Lines dropped to stay within MaxLines since the last Clear. */
	size_t GetNumDropped() const;

	/** Calls Visit(const FEditorLogLine&) for every line, oldest first, while holding the lock: keep it quick. */
	template <typename TVisitor>
	void ForEach(TVisitor&& Visit) const
	{
		const std::lock_guard<std::mutex> Lock(Mutex);
		for (const FEditorLogLine& Line : Lines)
		{
			Visit(Line);
		}
	}

private:
	mutable std::mutex Mutex;
	std::deque<FEditorLogLine> Lines;
	size_t MaxLines;
	size_t NumDropped = 0;
};
