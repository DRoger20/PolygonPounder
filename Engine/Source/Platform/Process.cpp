#include "Platform/Process.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <csignal>
#include <cstring>
#include <fcntl.h>
#include <spawn.h>
#include <sys/wait.h>
#include <unistd.h>

extern char** environ;
#endif

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <thread>
#include <utility>
#include <vector>

#if defined(_WIN32)
namespace
{
std::wstring Widen(const std::string& Text)
{
	return std::filesystem::path(std::u8string(Text.begin(), Text.end())).wstring();
}

/** Quotes one argument so CommandLineToArgvW (and the C runtime) reads it back unchanged. */
void AppendQuoted(std::wstring& CommandLine, const std::wstring& Argument)
{
	if (!CommandLine.empty())
	{
		CommandLine += L' ';
	}
	if (!Argument.empty() && Argument.find_first_of(L" \t\n\v\"") == std::wstring::npos)
	{
		CommandLine += Argument;
		return;
	}
	CommandLine += L'"';
	for (auto It = Argument.begin();; ++It)
	{
		size_t Backslashes = 0;
		while (It != Argument.end() && *It == L'\\')
		{
			++It;
			++Backslashes;
		}
		if (It == Argument.end())
		{
			// Backslashes before the closing quote are doubled, so they do not escape it.
			CommandLine.append(Backslashes * 2, L'\\');
			break;
		}
		if (*It == L'"')
		{
			CommandLine.append(Backslashes * 2 + 1, L'\\');
		}
		else
		{
			CommandLine.append(Backslashes, L'\\');
		}
		CommandLine += *It;
	}
	CommandLine += L'"';
}

/**
 * Says which handles a child process gets. Without it, it would get all that can be inherited, also those of files that
 * another thread is writing just then, which nobody else could open or delete for as long as the child runs.
 */
class FInheritedHandles
{
public:
	/** Handles must live longer. */
	explicit FInheritedHandles(std::vector<HANDLE>& Handles)
	{
		SIZE_T Size = 0;
		InitializeProcThreadAttributeList(nullptr, 1, 0, &Size);
		Storage.resize(Size);
		const auto NewList = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(Storage.data());
		if (!InitializeProcThreadAttributeList(NewList, 1, 0, &Size))
		{
			return;
		}
		List = NewList;
		bUsable = UpdateProcThreadAttribute(List,
											0,
											PROC_THREAD_ATTRIBUTE_HANDLE_LIST,
											Handles.data(),
											Handles.size() * sizeof(HANDLE),
											nullptr,
											nullptr) != FALSE;
	}
	~FInheritedHandles()
	{
		if (List != nullptr)
		{
			DeleteProcThreadAttributeList(List);
		}
	}

	FInheritedHandles(const FInheritedHandles&) = delete;
	FInheritedHandles& operator=(const FInheritedHandles&) = delete;

	bool IsUsable() const { return bUsable; }
	LPPROC_THREAD_ATTRIBUTE_LIST Get() const { return List; }

private:
	std::vector<std::byte> Storage;
	LPPROC_THREAD_ATTRIBUTE_LIST List = nullptr;
	bool bUsable = false;
};
} // namespace

struct FProcess::FImpl
{
	HANDLE Process = nullptr;
	HANDLE Pipe = nullptr;
};

FProcess::FProcess() : Impl(std::make_unique<FImpl>()) {}

std::unique_ptr<FProcess> FProcess::Start(const FProcessDesc& Desc, std::string* OutError)
{
	const auto Fail = [OutError](const char* What)
	{
		if (OutError != nullptr)
		{
			*OutError = std::string(What) + " (error " + std::to_string(GetLastError()) + ")";
		}
		return nullptr;
	};

	SECURITY_ATTRIBUTES Inheritable{sizeof(SECURITY_ATTRIBUTES), nullptr, TRUE};
	HANDLE ReadEnd = nullptr;
	HANDLE WriteEnd = nullptr;
	if (!CreatePipe(&ReadEnd, &WriteEnd, &Inheritable, 0))
	{
		return Fail("Cannot create a pipe");
	}
	SetHandleInformation(ReadEnd, HANDLE_FLAG_INHERIT, 0);
	HANDLE Input =
		CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &Inheritable, OPEN_EXISTING, 0, nullptr);

	std::wstring CommandLine;
	AppendQuoted(CommandLine, Widen(Desc.Program));
	for (const std::string& Argument : Desc.Arguments)
	{
		AppendQuoted(CommandLine, Widen(Argument));
	}
	std::vector<HANDLE> Handles = {WriteEnd};
	if (Input != INVALID_HANDLE_VALUE)
	{
		Handles.push_back(Input);
	}
	const FInheritedHandles Inherited(Handles);
	STARTUPINFOEXW Startup{};
	Startup.StartupInfo.cb = sizeof(Startup);
	Startup.StartupInfo.dwFlags = STARTF_USESTDHANDLES;
	Startup.StartupInfo.hStdInput = Input;
	Startup.StartupInfo.hStdOutput = WriteEnd;
	Startup.StartupInfo.hStdError = WriteEnd;
	Startup.lpAttributeList = Inherited.Get();
	PROCESS_INFORMATION Info{};
	const std::wstring Directory = Desc.WorkingDirectory.wstring();
	const bool bStarted = Inherited.IsUsable() && CreateProcessW(nullptr,
																 CommandLine.data(),
																 nullptr,
																 nullptr,
																 TRUE,
																 CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT,
																 nullptr,
																 Directory.empty() ? nullptr : Directory.c_str(),
																 &Startup.StartupInfo,
																 &Info) != FALSE;
	const DWORD StartError = GetLastError();
	// The child has its own copies now; the write end must close here, or the pipe never reports its end.
	CloseHandle(WriteEnd);
	if (Input != INVALID_HANDLE_VALUE)
	{
		CloseHandle(Input);
	}
	if (!bStarted)
	{
		CloseHandle(ReadEnd);
		SetLastError(StartError);
		return Fail(("Cannot start '" + Desc.Program + "'").c_str());
	}
	CloseHandle(Info.hThread);
	std::unique_ptr<FProcess> Process(new FProcess());
	Process->Impl->Process = Info.hProcess;
	Process->Impl->Pipe = ReadEnd;
	return Process;
}

FProcess::~FProcess()
{
	if (IsRunning())
	{
		Kill();
	}
	WaitForSingleObject(Impl->Process, INFINITE);
	CloseHandle(Impl->Process);
	CloseHandle(Impl->Pipe);
}

void FProcess::DrainPipe()
{
	char Buffer[4096];
	for (;;)
	{
		DWORD Available = 0;
		if (!PeekNamedPipe(Impl->Pipe, nullptr, 0, nullptr, &Available, nullptr) || Available == 0)
		{
			return;
		}
		DWORD Read = 0;
		if (!ReadFile(Impl->Pipe, Buffer, std::min<DWORD>(Available, sizeof(Buffer)), &Read, nullptr) || Read == 0)
		{
			return;
		}
		Output.append(Buffer, Read);
	}
}

bool FProcess::IsRunning()
{
	return WaitForSingleObject(Impl->Process, 0) == WAIT_TIMEOUT;
}

std::optional<int32> FProcess::GetExitCode()
{
	DWORD Code = 0;
	if (IsRunning() || !GetExitCodeProcess(Impl->Process, &Code))
	{
		return std::nullopt;
	}
	return static_cast<int32>(Code);
}

void FProcess::Kill()
{
	TerminateProcess(Impl->Process, 1);
}

#else

struct FProcess::FImpl
{
	pid_t Pid = 0;
	int Pipe = -1;
	/** Set once the process has been reaped. */
	std::optional<int32> ExitCode;

	void Reap(int Options)
	{
		if (ExitCode)
		{
			return;
		}
		int Status = 0;
		const pid_t Result = waitpid(Pid, &Status, Options);
		if (Result == Pid)
		{
			ExitCode = WIFEXITED(Status) ? WEXITSTATUS(Status) : 128 + (WIFSIGNALED(Status) ? WTERMSIG(Status) : 0);
		}
	}
};

FProcess::FProcess() : Impl(std::make_unique<FImpl>()) {}

std::unique_ptr<FProcess> FProcess::Start(const FProcessDesc& Desc, std::string* OutError)
{
	const auto Fail = [OutError](const std::string& What, int Error)
	{
		if (OutError != nullptr)
		{
			*OutError = What + ": " + std::strerror(Error);
		}
		return nullptr;
	};

	int Pipe[2] = {-1, -1};
	if (pipe(Pipe) != 0)
	{
		return Fail("Cannot create a pipe", errno);
	}
	// Neither end is for children that other threads start meanwhile: the pipe would stay open for as long as they run.
	fcntl(Pipe[0], F_SETFD, FD_CLOEXEC);
	fcntl(Pipe[1], F_SETFD, FD_CLOEXEC);

	posix_spawn_file_actions_t Actions;
	posix_spawn_file_actions_init(&Actions);
	posix_spawn_file_actions_addopen(&Actions, 0, "/dev/null", O_RDONLY, 0);
	posix_spawn_file_actions_adddup2(&Actions, Pipe[1], 1);
	posix_spawn_file_actions_adddup2(&Actions, Pipe[1], 2);
	posix_spawn_file_actions_addclose(&Actions, Pipe[0]);
	posix_spawn_file_actions_addclose(&Actions, Pipe[1]);
	const std::string Directory = Desc.WorkingDirectory.string();
	if (!Directory.empty())
	{
		// Newer Apple SDKs deprecate the _np name in favour of POSIX 2024's posix_spawn_file_actions_addchdir, which
		// older systems lack; the _np one works on every supported system.
#if defined(__clang__)
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
#endif
		posix_spawn_file_actions_addchdir_np(&Actions, Directory.c_str());
#if defined(__clang__)
#pragma clang diagnostic pop
#endif
	}

	std::vector<char*> Argv;
	Argv.push_back(const_cast<char*>(Desc.Program.c_str()));
	for (const std::string& Argument : Desc.Arguments)
	{
		Argv.push_back(const_cast<char*>(Argument.c_str()));
	}
	Argv.push_back(nullptr);

	pid_t Pid = 0;
	const int SpawnError = posix_spawnp(&Pid, Desc.Program.c_str(), &Actions, nullptr, Argv.data(), environ);
	posix_spawn_file_actions_destroy(&Actions);
	// The child has its own copy now; the write end must close here, or the pipe never reports its end.
	close(Pipe[1]);
	if (SpawnError != 0)
	{
		close(Pipe[0]);
		return Fail("Cannot start '" + Desc.Program + "'", SpawnError);
	}
	fcntl(Pipe[0], F_SETFL, fcntl(Pipe[0], F_GETFL) | O_NONBLOCK);
	std::unique_ptr<FProcess> Process(new FProcess());
	Process->Impl->Pid = Pid;
	Process->Impl->Pipe = Pipe[0];
	return Process;
}

FProcess::~FProcess()
{
	if (IsRunning())
	{
		Kill();
	}
	Impl->Reap(0);
	close(Impl->Pipe);
}

void FProcess::DrainPipe()
{
	char Buffer[4096];
	for (;;)
	{
		const ssize_t Read = read(Impl->Pipe, Buffer, sizeof(Buffer));
		if (Read > 0)
		{
			Output.append(Buffer, static_cast<size_t>(Read));
		}
		else if (Read < 0 && errno == EINTR)
		{
			continue;
		}
		else
		{
			// Nothing more for now (EAGAIN), or the end of the output.
			return;
		}
	}
}

bool FProcess::IsRunning()
{
	Impl->Reap(WNOHANG);
	return !Impl->ExitCode;
}

std::optional<int32> FProcess::GetExitCode()
{
	Impl->Reap(WNOHANG);
	return Impl->ExitCode;
}

void FProcess::Kill()
{
	if (!Impl->ExitCode)
	{
		kill(Impl->Pid, SIGKILL);
	}
}

#endif

std::string FProcess::ReadOutput()
{
	DrainPipe();
	return std::exchange(Output, std::string());
}

int32 FProcess::Wait()
{
	// The pipe is emptied while waiting: a child that fills it would otherwise never finish.
	while (IsRunning())
	{
		DrainPipe();
		std::this_thread::sleep_for(std::chrono::milliseconds(2));
	}
	DrainPipe();
	return GetExitCode().value_or(-1);
}
