#include "Platform/Console.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <cstdio>

void AttachParentConsole()
{
	const HANDLE Error = GetStdHandle(STD_ERROR_HANDLE);
	if ((Error != nullptr && Error != INVALID_HANDLE_VALUE) || !AttachConsole(ATTACH_PARENT_PROCESS))
	{
		return;
	}
	FILE* Stream = nullptr;
	freopen_s(&Stream, "CONOUT$", "w", stdout);
	freopen_s(&Stream, "CONOUT$", "w", stderr);
}
#else
void AttachParentConsole() {}
#endif
