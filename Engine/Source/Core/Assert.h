#pragma once

#include "Core/CoreTypes.h"

/**
 * Handler invoked when a PP_CHECK fails. The handler may throw (used by the unit tests) or terminate. If it
 * returns normally the process is aborted.
 */
using FAssertHandler = void (*)(const char* Expression, const char* File, int32 Line, const char* Message);

/** Replaces the active assert handler. Passing nullptr restores the default (log and abort). */
void SetAssertHandler(FAssertHandler NewHandler);

/** Reports a failed check. Never returns. */
[[noreturn]] void ReportAssertFailure(const char* Expression, const char* File, int32 Line, const char* Message);

#define PP_CHECK(Expression)                                                                                           \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!(Expression)) [[unlikely]]                                                                                \
		{                                                                                                              \
			ReportAssertFailure(#Expression, __FILE__, __LINE__, nullptr);                                             \
		}                                                                                                              \
	} while (false)

#define PP_CHECKF(Expression, Message)                                                                                 \
	do                                                                                                                 \
	{                                                                                                                  \
		if (!(Expression)) [[unlikely]]                                                                                \
		{                                                                                                              \
			ReportAssertFailure(#Expression, __FILE__, __LINE__, Message);                                             \
		}                                                                                                              \
	} while (false)
