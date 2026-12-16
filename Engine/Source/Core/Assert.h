#pragma once

#include "Core/CoreTypes.h"

/**
 * Handler invoked when a PP_CHECK fails. The handler may throw (used by the unit tests) or terminate. If it
 * returns normally the process is aborted.
 */
using FAssertHandler = void (*)(const char* Expression, const char* File, int32 Line, const char* Message);

/** Replaces the active assert handler. Passing nullptr restores the default (log and abort). */
void SetAssertHandler(FAssertHandler NewHandler);

/**
 * Calls the active handler, if there is one, without logging or aborting. For the checks of a loaded game module, which
 * has its own copy of the engine's code but fails as the program it runs in does.
 */
void CallAssertHandler(const char* Expression, const char* File, int32 Line, const char* Message);

/** Reports a failed check. Never returns. */
[[noreturn]] void ReportAssertFailure(const char* Expression, const char* File, int32 Line, const char* Message);

namespace PPAssertPrivate
{
/**
 * Evaluates a check condition. Deliberately not constexpr: it keeps checks on compile time constant conditions
 * (for example sizes inside templates) from tripping MSVC's "conditional expression is constant" warning (C4127).
 */
inline bool Passed(bool bCondition)
{
	return bCondition;
}
} // namespace PPAssertPrivate

#define PP_CHECK(Expression)                                                                                           \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!PPAssertPrivate::Passed(static_cast<bool>(Expression))) [[unlikely]]                                      \
		{                                                                                                              \
			ReportAssertFailure(#Expression, __FILE__, __LINE__, nullptr);                                             \
		}                                                                                                              \
	} while (false)

#define PP_CHECKF(Expression, Message)                                                                                 \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!PPAssertPrivate::Passed(static_cast<bool>(Expression))) [[unlikely]]                                      \
		{                                                                                                              \
			ReportAssertFailure(#Expression, __FILE__, __LINE__, Message);                                             \
		}                                                                                                              \
	} while (false)
