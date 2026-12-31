#include "Core/GameExport.h"

#include "Core/Json.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Core/SaveGameStore.h"

#include <algorithm>
#include <map>
#include <optional>
#include <system_error>
#include <utility>

namespace
{
constexpr const char* ManifestFormat = "PolygonPounderExport";
constexpr int32 ManifestVersion = 1;
constexpr const char* EditorLayoutName = "Editor.ini";

/** Destination (relative to the output folder, generic UTF-8) to source file, sorted by destination. */
using FCopyPlan = std::map<std::string, std::filesystem::path>;

std::filesystem::path Normalize(const std::filesystem::path& Path)
{
	std::error_code Error;
	const std::filesystem::path Absolute = std::filesystem::absolute(Path, Error);
	std::filesystem::path Canonical = std::filesystem::weakly_canonical(Absolute, Error);
	return Error ? Absolute.lexically_normal() : Canonical;
}

/** True if Path is Folder or lies inside it; both normalised. */
bool IsInside(const std::filesystem::path& Path, const std::filesystem::path& Folder)
{
	const std::filesystem::path Relative = Path.lexically_relative(Folder);
	return !Relative.empty() && *Relative.begin() != "..";
}

bool IsFile(const std::filesystem::path& Path)
{
	std::error_code Error;
	return std::filesystem::is_regular_file(Path, Error);
}

bool HasExtension(const std::filesystem::path& Path, std::initializer_list<const char*> Extensions)
{
	const std::string Extension = PathToUtf8(Path.extension());
	return std::any_of(
		Extensions.begin(), Extensions.end(), [&Extension](const char* Candidate) { return Extension == Candidate; });
}

/** Adds a file to the plan; false, with the reason, if a different file already goes to the same place. */
bool AddToPlan(FCopyPlan& Plan,
			   const std::string& Destination,
			   const std::filesystem::path& Source,
			   std::string& OutError)
{
	const auto [Existing, bAdded] = Plan.emplace(Destination, Source);
	if (Destination == GameExportManifestName || Destination == FProject::FileName ||
		(!bAdded && Existing->second != Source))
	{
		OutError = Destination + " is both a file of the player and of the project, or a name the export writes itself";
		return false;
	}
	return true;
}

/** The player's folder: everything but the linker's by-products and its symbols, with the executable renamed. */
bool PlanPlayer(FCopyPlan& Plan,
				const std::filesystem::path& Executable,
				const std::string& ExecutableName,
				std::string& OutError)
{
	const std::filesystem::path Folder = Executable.parent_path();
	const std::filesystem::path Symbols = std::filesystem::path(Executable).replace_extension(".pdb");
	std::error_code Error;
	for (auto It = std::filesystem::recursive_directory_iterator(Folder, Error);
		 !Error && It != std::filesystem::recursive_directory_iterator();
		 It.increment(Error))
	{
		const std::filesystem::path& Path = It->path();
		if (!IsFile(Path) || Path == Symbols || HasExtension(Path, {".ilk", ".exp", ".lib"}))
		{
			continue;
		}
		const std::string Destination =
			Path == Executable ? ExecutableName : PathToUtf8(Path.lexically_relative(Folder));
		if (!AddToPlan(Plan, Destination, Path, OutError))
		{
			return false;
		}
	}
	if (Error)
	{
		OutError = "Cannot read the player's folder " + PathToUtf8(Folder) + ": " + Error.message();
		return false;
	}
	return true;
}

/** The project's content, as ExportGame documents it. */
bool PlanContent(FCopyPlan& Plan,
				 const std::filesystem::path& Root,
				 const std::optional<std::filesystem::path>& ScriptFolder,
				 bool bHasGameModule,
				 const std::filesystem::path& Output,
				 const std::filesystem::path& PlayerFolder,
				 std::string& OutError)
{
	std::error_code Error;
	for (auto It = std::filesystem::recursive_directory_iterator(Root, Error);
		 !Error && It != std::filesystem::recursive_directory_iterator();
		 It.increment(Error))
	{
		const std::filesystem::path& Path = It->path();
		const std::filesystem::path Name = Path.filename();
		const bool bHidden = PathToUtf8(Name).starts_with('.');
		const bool bAtRoot = Path.parent_path() == Root;
		std::error_code TypeError;
		if (std::filesystem::is_directory(Path, TypeError))
		{
			const bool bBuildFolder =
				ScriptFolder && Path.parent_path() == *ScriptFolder && (Name == "bin" || Name == "obj");
			const bool bCppFolder =
				bHasGameModule && bAtRoot && (Name == GameSourceFolder || Name == "Intermediate" || Name == "Binaries");
			const bool bExport = Path == Output || IsFile(Path / GameExportManifestName);
			const bool bSaved = bAtRoot && Name == SavedFolderName;
			if (bHidden || bBuildFolder || bCppFolder || bSaved || bExport || Path == PlayerFolder)
			{
				It.disable_recursion_pending();
			}
			continue;
		}
		const bool bProjectFile = bAtRoot && (Name == FProject::FileName || Name == EditorLayoutName ||
											  (bHasGameModule && Name == "CMakeLists.txt"));
		const bool bScriptSource =
			ScriptFolder && IsInside(Path, *ScriptFolder) && HasExtension(Path, {".cs", ".csproj", ".sln"});
		if (bHidden || bProjectFile || bScriptSource || !IsFile(Path))
		{
			continue;
		}
		if (!AddToPlan(Plan, PathToUtf8(Path.lexically_relative(Root)), Path, OutError))
		{
			return false;
		}
	}
	if (Error)
	{
		OutError = "Cannot read the project folder " + PathToUtf8(Root) + ": " + Error.message();
		return false;
	}
	return true;
}

/**
 * Makes the output folder ready: created if missing; if it holds an earlier export, that export's files are removed
 * (and folders they leave empty). False, with the reason, if it holds anything else.
 */
bool PrepareOutput(const std::filesystem::path& Output, std::string& OutError)
{
	std::error_code Error;
	if (!std::filesystem::exists(Output, Error))
	{
		if (!std::filesystem::create_directories(Output, Error))
		{
			OutError = "Cannot create " + PathToUtf8(Output) + ": " + Error.message();
			return false;
		}
		return true;
	}
	if (!std::filesystem::is_directory(Output, Error))
	{
		OutError = PathToUtf8(Output) + " is a file, not a folder";
		return false;
	}
	if (std::filesystem::is_empty(Output, Error))
	{
		return true;
	}
	const std::filesystem::path ManifestFile = Output / GameExportManifestName;
	const std::optional<FJson> Manifest = IsFile(ManifestFile) ? LoadJsonFile(ManifestFile) : std::nullopt;
	const FJson* Files = nullptr;
	if (Manifest && Manifest->is_object())
	{
		const auto Format = Manifest->find("Format");
		const auto Found = Manifest->find("Files");
		const bool bIsManifest = Format != Manifest->end() && Format->is_string() && *Format == ManifestFormat;
		Files = bIsManifest && Found != Manifest->end() && Found->is_array() ? &*Found : nullptr;
	}
	if (Files == nullptr)
	{
		OutError = PathToUtf8(Output) + " is not empty and holds no earlier export: choose an empty or new folder";
		return false;
	}
	std::vector<std::filesystem::path> Removed;
	for (const FJson& File : *Files)
	{
		if (!File.is_string())
		{
			continue;
		}
		// Only files inside the folder: the manifest is a file anyone could edit.
		const std::filesystem::path Path = (Output / PathFromUtf8(File.get<std::string>())).lexically_normal();
		if (IsInside(Path, Output) && Path != Output && IsFile(Path) && std::filesystem::remove(Path, Error))
		{
			Removed.push_back(Path);
		}
	}
	std::filesystem::remove(ManifestFile, Error);
	for (const std::filesystem::path& File : Removed)
	{
		for (std::filesystem::path Folder = File.parent_path(); Folder != Output && IsInside(Folder, Output);
			 Folder = Folder.parent_path())
		{
			if (!std::filesystem::is_empty(Folder, Error) || Error || !std::filesystem::remove(Folder, Error))
			{
				break;
			}
		}
	}
	return true;
}

/** Copies the plan; the files written so far go to OutWritten, also when a copy fails. */
bool CopyPlan(const FCopyPlan& Plan,
			  const std::filesystem::path& Output,
			  std::vector<std::string>& OutWritten,
			  std::string& OutError)
{
	for (const auto& [Destination, Source] : Plan)
	{
		const std::filesystem::path Target = Output / PathFromUtf8(Destination);
		std::error_code Error;
		std::filesystem::create_directories(Target.parent_path(), Error);
		if (Error ||
			!std::filesystem::copy_file(Source, Target, std::filesystem::copy_options::overwrite_existing, Error))
		{
			OutError = "Cannot copy " + PathToUtf8(Source) + " to " + PathToUtf8(Target) + ": " + Error.message();
			return false;
		}
		// Keeps the executable bit of the player (and anything else that has one) on systems that use it.
		std::filesystem::permissions(Target, std::filesystem::status(Source, Error).permissions(), Error);
		OutWritten.push_back(Destination);
	}
	return true;
}
} // namespace

FGameExportResult ExportGame(const FGameExportDesc& Desc)
{
	FGameExportResult Result;
	const std::filesystem::path Root = Normalize(Desc.ProjectRoot);
	const std::filesystem::path Output = Normalize(Desc.OutputFolder);
	const std::filesystem::path Player = Normalize(Desc.PlayerExecutable);

	FProjectLoadResult Loaded = LoadProjectFile(Root / FProject::FileName);
	Result.Warnings = std::move(Loaded.Warnings);
	if (!Loaded.bSuccess)
	{
		Result.Error = "Cannot read " + PathToUtf8(Root / FProject::FileName) + ": " + Loaded.Error;
		return Result;
	}
	FProject Project = std::move(Loaded.Project);
	if (const std::string Problem = CheckProjectName(Project.Name); !Problem.empty())
	{
		Result.Error = "The game is named after the project, and Project.json's Name cannot be used: " + Problem;
		return Result;
	}
	if (Project.StartScene.empty())
	{
		Result.Error = "Project.json names no start scene (\"StartScene\"), so the game would show nothing";
		return Result;
	}
	if (!IsFile(Root / PathFromUtf8(Project.StartScene)))
	{
		Result.Error = "The start scene " + Project.StartScene + " does not exist";
		return Result;
	}
	std::string Missing;
	for (const std::string& Assembly : Project.ScriptAssemblies)
	{
		if (!IsFile(Root / PathFromUtf8(Assembly)))
		{
			Missing += (Missing.empty() ? "" : ", ") + Assembly;
		}
	}
	if (!Missing.empty())
	{
		Result.Error = "The scripts are not built (" + Missing + " is missing): compile them first";
		return Result;
	}
	const bool bHasGameModule = !Project.GameModule.empty();
	const std::filesystem::path GameModule = (Root / Desc.GameModule).lexically_normal();
	if (bHasGameModule && !IsFile(GameModule))
	{
		Result.Error =
			"The C++ code is not compiled (" + PathToUtf8(Desc.GameModule) + " is missing): compile it first";
		return Result;
	}
	if (!IsFile(Player))
	{
		Result.Error = "The player " + PathToUtf8(Player) + " does not exist";
		return Result;
	}
	if (IsInside(Root, Output))
	{
		Result.Error = "The game cannot go into the project folder or a folder holding it: choose another folder";
		return Result;
	}
	const std::filesystem::path PlayerFolder = Player.parent_path();
	if (IsInside(Output, PlayerFolder) || IsInside(PlayerFolder, Output))
	{
		Result.Error = "The game cannot go into the player's folder or a folder holding it: choose another folder";
		return Result;
	}

	FCopyPlan Plan;
	const std::string ExecutableName = Project.Name + PathToUtf8(Player.extension());
	std::optional<std::filesystem::path> ScriptFolder;
	if (!Project.ScriptProject.empty())
	{
		ScriptFolder = (Root / PathFromUtf8(Project.ScriptProject)).parent_path();
	}
	if (!PlanPlayer(Plan, Player, ExecutableName, Result.Error) ||
		!PlanContent(Plan, Root, ScriptFolder, bHasGameModule, Output, PlayerFolder, Result.Error) ||
		(bHasGameModule && !AddToPlan(Plan, PathToUtf8(GameModule.lexically_relative(Root)), GameModule, Result.Error)))
	{
		return Result;
	}
	for (const std::string& Assembly : Project.ScriptAssemblies)
	{
		const std::filesystem::path File = Root / PathFromUtf8(Assembly);
		const std::filesystem::path Symbols = std::filesystem::path(File).replace_extension(".pdb");
		if (!AddToPlan(Plan, PathToUtf8(File.lexically_relative(Root)), File, Result.Error) ||
			(IsFile(Symbols) && !AddToPlan(Plan, PathToUtf8(Symbols.lexically_relative(Root)), Symbols, Result.Error)))
		{
			return Result;
		}
	}

	if (!PrepareOutput(Output, Result.Error))
	{
		return Result;
	}
	const bool bCopied = CopyPlan(Plan, Output, Result.Files, Result.Error);
	if (bCopied)
	{
		// The game's project: the sources of its scripts did not come along.
		Project.ScriptProject.clear();
		if (SaveJsonFile(Output / FProject::FileName, SaveProject(Project)))
		{
			Result.Files.push_back(FProject::FileName);
		}
		else
		{
			Result.Error = "Cannot write " + PathToUtf8(Output / FProject::FileName);
		}
	}
	// Written even after a failed copy, so the next export here removes what this one left.
	std::sort(Result.Files.begin(), Result.Files.end());
	FJson Manifest = FJson::object();
	Manifest["Format"] = ManifestFormat;
	Manifest["Version"] = ManifestVersion;
	Manifest["Files"] = Result.Files;
	if (!SaveJsonFile(Output / GameExportManifestName, Manifest) && Result.Error.empty())
	{
		Result.Error = "Cannot write " + PathToUtf8(Output / GameExportManifestName);
	}
	Result.bSuccess = Result.Error.empty();
	// In the caller's terms, not the normalised path.
	std::error_code AbsoluteError;
	Result.Executable = std::filesystem::absolute(Desc.OutputFolder, AbsoluteError) / PathFromUtf8(ExecutableName);
	return Result;
}
