#include "Editor/EditorLog.h"

void FEditorLog::Add(ELogVerbosity Verbosity, std::string_view Category, std::string Message)
{
	const std::lock_guard<std::mutex> Lock(Mutex);
	if (MaxLines == 0)
	{
		++NumDropped;
		return;
	}
	if (Lines.size() == MaxLines)
	{
		Lines.pop_front();
		++NumDropped;
	}
	Lines.push_back({Verbosity, std::string(Category), std::move(Message)});
}

void FEditorLog::Clear()
{
	const std::lock_guard<std::mutex> Lock(Mutex);
	Lines.clear();
	NumDropped = 0;
}

size_t FEditorLog::GetNumLines() const
{
	const std::lock_guard<std::mutex> Lock(Mutex);
	return Lines.size();
}

size_t FEditorLog::GetNumDropped() const
{
	const std::lock_guard<std::mutex> Lock(Mutex);
	return NumDropped;
}
