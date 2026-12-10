#pragma once

#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Platform/Process.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <memory>
#include <string>
#include <system_error>

/**
 * Builds a project's C# script project as the editor's Build Scripts does, against the engine assembly the tests use,
 * and requires it to succeed. No build servers are left behind, so nothing outlives the test.
 */
inline void BuildScriptProject(const std::filesystem::path& Root, const std::string& ScriptProject)
{
	FProcessDesc Build;
	Build.Program = PP_DOTNET_EXECUTABLE;
	Build.Arguments = {"msbuild",
					   ScriptProject,
					   "-restore",
					   "-nologo",
					   "-verbosity:minimal",
					   "-nodeReuse:false",
					   "-p:UseSharedCompilation=false",
					   std::string("-p:") + ScriptEngineAssemblyProperty + "=" + PP_MANAGED_DIR +
						   "/PolygonPounder.Scripting.dll"};
	Build.WorkingDirectory = Root;
	std::string Error;
	const std::unique_ptr<FProcess> Process = FProcess::Start(Build, &Error);
	REQUIRE_MESSAGE(Process != nullptr, Error);
	const int32 ExitCode = Process->Wait();
	REQUIRE_MESSAGE(ExitCode == 0, Process->ReadOutput());
}

/**
 * A copy of one of the samples (Samples/<Name>) in a temporary folder with its scripts built, as its editor's Build
 * Scripts builds them, and removed again afterwards. The sample's own build output (bin, obj) is not copied.
 */
struct FBuiltSample
{
	std::filesystem::path Root;
	FProject Project;

	explicit FBuiltSample(const std::string& Name)
		: Root(std::filesystem::temp_directory_path() / ("pp_sample_" + Name))
	{
		std::filesystem::remove_all(Root);
		Copy(std::filesystem::path(PP_SAMPLES_DIR) / Name, Root);
		const FProjectLoadResult Loaded = LoadProjectFile(Root / FProject::FileName);
		REQUIRE_MESSAGE(Loaded.bSuccess, Loaded.Error);
		Project = Loaded.Project;

		BuildScriptProject(Root, Project.ScriptProject);
	}

	~FBuiltSample()
	{
		std::error_code Error;
		std::filesystem::remove_all(Root, Error);
	}

	FBuiltSample(const FBuiltSample&) = delete;
	FBuiltSample& operator=(const FBuiltSample&) = delete;

private:
	static void Copy(const std::filesystem::path& From, const std::filesystem::path& To)
	{
		std::filesystem::create_directories(To);
		for (const std::filesystem::directory_entry& Entry : std::filesystem::directory_iterator(From))
		{
			const std::filesystem::path Name = Entry.path().filename();
			if (Entry.is_directory())
			{
				if (Name != "bin" && Name != "obj")
				{
					Copy(Entry.path(), To / Name);
				}
			}
			else
			{
				std::filesystem::copy_file(Entry.path(), To / Name);
			}
		}
	}
};
