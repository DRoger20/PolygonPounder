#include "Core/GameExport.h"

#include "Core/Json.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Core/Project.h"
#include "Core/ProjectTemplate.h"
#include "Core/SaveGameStore.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <map>
#include <optional>
#include <string_view>
#include <system_error>
#include <utility>

namespace
{
constexpr const char* ManifestFormat = "PolygonPounderExport";
constexpr int32 ManifestVersion = 1;
constexpr const char* EditorLayoutName = "Editor.ini";
/** Says which .NET the engine's assembly was made for; in the player's folder. */
constexpr const char* RuntimeConfigName = "Managed/PolygonPounder.Scripting.runtimeconfig.json";
constexpr const char* DotNetFrameworkFolder = "shared/Microsoft.NETCore.App";
constexpr const char* DotNetHostFolder = "host/fxr";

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

char ToLower(char Character)
{
	return Character >= 'A' && Character <= 'Z' ? static_cast<char>(Character - 'A' + 'a') : Character;
}

/** '*' is any number of characters but slashes, and '?' any one of them. */
bool MatchesPattern(std::string_view Text, std::string_view Pattern)
{
	size_t TextAt = 0;
	size_t PatternAt = 0;
	// Where the last '*' is, and how much of the text it stands for so far.
	size_t Star = std::string_view::npos;
	size_t StarText = 0;
	while (TextAt < Text.size())
	{
		if (PatternAt < Pattern.size() && Pattern[PatternAt] == '*')
		{
			Star = PatternAt++;
			StarText = TextAt;
		}
		else if (PatternAt < Pattern.size() &&
				 (Pattern[PatternAt] == '?' ? Text[TextAt] != '/'
											: ToLower(Pattern[PatternAt]) == ToLower(Text[TextAt])))
		{
			++PatternAt;
			++TextAt;
		}
		else if (Star != std::string_view::npos && Text[StarText] != '/')
		{
			PatternAt = Star + 1;
			TextAt = ++StarText;
		}
		else
		{
			return false;
		}
	}
	return Pattern.find_first_not_of('*', PatternAt) == std::string_view::npos;
}

/** The numbers of a version such as "10.0.16"; nothing for anything else, previews such as "11.0.0-rc.1" included. */
std::optional<std::array<int32, 3>> ParseVersion(const std::string& Text)
{
	std::array<int32, 3> Numbers{};
	const char* At = Text.data();
	const char* const End = At + Text.size();
	for (size_t Index = 0; Index < Numbers.size(); ++Index)
	{
		const std::from_chars_result Read = std::from_chars(At, End, Numbers[Index]);
		const bool bLast = Index + 1 == Numbers.size();
		if (Read.ec != std::errc() || Numbers[Index] < 0 || (Read.ptr == End) != bLast || (!bLast && *Read.ptr != '.'))
		{
			return std::nullopt;
		}
		At = Read.ptr + (bLast ? 0 : 1);
	}
	return Numbers;
}

/** The names of the folders in a folder. */
std::vector<std::string> ListFolders(const std::filesystem::path& Folder)
{
	std::vector<std::string> Names;
	std::error_code Error;
	for (auto It = std::filesystem::directory_iterator(Folder, Error);
		 !Error && It != std::filesystem::directory_iterator();
		 It.increment(Error))
	{
		std::error_code TypeError;
		if (It->is_directory(TypeError))
		{
			Names.push_back(PathToUtf8(It->path().filename()));
		}
	}
	return Names;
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

/** The version of .NET that the engine's assembly in the player's folder was made for, or an empty text. */
std::string ReadWantedDotNetVersion(const std::filesystem::path& PlayerFolder)
{
	const std::optional<FJson> Config = LoadJsonFile(PlayerFolder / RuntimeConfigName);
	const FJson* Value = Config ? &*Config : nullptr;
	for (const char* Name : {"runtimeOptions", "framework", "version"})
	{
		const auto Found = Value != nullptr && Value->is_object() ? Value->find(Name) : FJson::const_iterator();
		if (Value == nullptr || !Value->is_object() || Found == Value->end())
		{
			return std::string();
		}
		Value = &*Found;
	}
	return Value->is_string() ? Value->get<std::string>() : std::string();
}

/**
 * The .NET runtime for the game's scripts: the framework, the library that starts it (the newest, which starts older
 * ones too, as the dotnet command does), and the licences. A warning instead if there is none to take.
 */
bool PlanDotNet(FCopyPlan& Plan,
				const std::filesystem::path& DotNetRoot,
				const std::filesystem::path& PlayerFolder,
				std::vector<std::string>& OutWarnings,
				std::string& OutError)
{
	const std::string Wanted = ReadWantedDotNetVersion(PlayerFolder);
	const std::optional<std::string> Framework =
		DotNetRoot.empty() ? std::nullopt
						   : ChooseDotNetVersion(ListFolders(DotNetRoot / DotNetFrameworkFolder), Wanted);
	std::vector<std::string> Hosts;
	if (!DotNetRoot.empty())
	{
		Hosts = ListFolders(DotNetRoot / DotNetHostFolder);
	}
	std::erase_if(Hosts, [](const std::string& Version) { return !ParseVersion(Version); });
	if (!Framework || Hosts.empty())
	{
		OutWarnings.push_back("The game has C# scripts, but no .NET was found to put into it: players have to install "
							  ".NET " +
							  (Wanted.empty() ? std::string("10") : Wanted) + " or newer themselves");
		return true;
	}
	const std::string Host = *std::max_element(Hosts.begin(),
											   Hosts.end(),
											   [](const std::string& Left, const std::string& Right)
											   { return ParseVersion(Left) < ParseVersion(Right); });
	for (const std::string& Folder :
		 {std::string(DotNetFrameworkFolder) + "/" + *Framework, std::string(DotNetHostFolder) + "/" + Host})
	{
		const std::filesystem::path Source = DotNetRoot / PathFromUtf8(Folder);
		std::error_code Error;
		for (auto It = std::filesystem::recursive_directory_iterator(Source, Error);
			 !Error && It != std::filesystem::recursive_directory_iterator();
			 It.increment(Error))
		{
			const std::string Destination = std::string(GameDotNetFolderName) + "/" + Folder + "/" +
											PathToUtf8(It->path().lexically_relative(Source));
			if (IsFile(It->path()) && !AddToPlan(Plan, Destination, It->path(), OutError))
			{
				return false;
			}
		}
		if (Error)
		{
			OutError = "Cannot read " + PathToUtf8(Source) + ": " + Error.message();
			return false;
		}
	}
	for (const char* License : {"LICENSE.txt", "ThirdPartyNotices.txt"})
	{
		if (!IsFile(DotNetRoot / License))
		{
			OutWarnings.push_back("The .NET in " + PathToUtf8(DotNetRoot) + " has no " + License +
								  ", which belongs to the copy of it in the game");
		}
		else if (!AddToPlan(Plan, std::string(GameDotNetFolderName) + "/" + License, DotNetRoot / License, OutError))
		{
			return false;
		}
	}
	return true;
}

/** The compiled form of a material that the game gets, which is what it is drawn with. Children have none. */
bool PlanMaterial(FCopyPlan& Plan,
				  const std::filesystem::path& Root,
				  const std::string& Reference,
				  std::vector<std::string>& OutWarnings,
				  std::string& OutError)
{
	const std::filesystem::path Compiled = GetCompiledMaterialPath(Root, Reference);
	if (IsFile(Compiled))
	{
		return AddToPlan(Plan, PathToUtf8(Compiled.lexically_relative(Root)), Compiled, OutError);
	}
	const std::optional<FJson> Document = LoadJsonFile(Root / PathFromUtf8(Reference));
	if (!Document || !IsMaterialChild(*Document))
	{
		OutWarnings.push_back("The material " + Reference + " is not compiled, so the game cannot show it");
	}
	return true;
}

/** The project's content, as ExportGame documents it. */
bool PlanContent(FCopyPlan& Plan,
				 const std::filesystem::path& Root,
				 const std::vector<std::string>& Ignored,
				 const std::optional<std::filesystem::path>& ScriptFolder,
				 bool bHasGameModule,
				 const std::filesystem::path& Output,
				 const std::filesystem::path& PlayerFolder,
				 std::vector<std::string>& OutWarnings,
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
		const std::string Relative = PathToUtf8(Path.lexically_relative(Root));
		const bool bIgnored = IsIgnoredByExport(Relative, Ignored);
		std::error_code TypeError;
		if (std::filesystem::is_directory(Path, TypeError))
		{
			const bool bBuildFolder =
				ScriptFolder && Path.parent_path() == *ScriptFolder && (Name == "bin" || Name == "obj");
			const bool bCppFolder = bHasGameModule && bAtRoot && (Name == GameSourceFolder || Name == "Binaries");
			const bool bExport = Path == Output || IsFile(Path / GameExportManifestName);
			// What the editor and its compilers write: of the second one only compiled materials are for games.
			const bool bWritten = bAtRoot && (Name == SavedFolderName || Name == IntermediateFolderName);
			if (bHidden || bIgnored || bBuildFolder || bCppFolder || bWritten || bExport || Path == PlayerFolder)
			{
				It.disable_recursion_pending();
			}
			continue;
		}
		const bool bProjectFile = bAtRoot && (Name == FProject::FileName || Name == EditorLayoutName ||
											  (bHasGameModule && Name == "CMakeLists.txt"));
		const bool bScriptSource =
			ScriptFolder && IsInside(Path, *ScriptFolder) && HasExtension(Path, {".cs", ".csproj", ".sln"});
		if (bHidden || bIgnored || bProjectFile || bScriptSource || !IsFile(Path))
		{
			continue;
		}
		if (!AddToPlan(Plan, Relative, Path, OutError) ||
			(IsMaterialFileName(Relative) && !PlanMaterial(Plan, Root, Relative, OutWarnings, OutError)))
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

std::optional<std::string> ChooseDotNetVersion(const std::vector<std::string>& Installed, const std::string& Wanted)
{
	const std::optional<std::array<int32, 3>> WantedNumbers = ParseVersion(Wanted);
	std::optional<std::string> Best;
	std::array<int32, 3> BestNumbers{};
	for (const std::string& Version : Installed)
	{
		const std::optional<std::array<int32, 3>> Numbers = ParseVersion(Version);
		if (!WantedNumbers || !Numbers || *Numbers < *WantedNumbers)
		{
			continue;
		}
		const auto Release = std::pair((*Numbers)[0], (*Numbers)[1]);
		const auto BestRelease = std::pair(BestNumbers[0], BestNumbers[1]);
		if (!Best || Release < BestRelease || (Release == BestRelease && (*Numbers)[2] > BestNumbers[2]))
		{
			Best = Version;
			BestNumbers = *Numbers;
		}
	}
	return Best;
}

bool IsIgnoredByExport(const std::string& Path, const std::vector<std::string>& Patterns)
{
	return std::any_of(Patterns.begin(),
					   Patterns.end(),
					   [&Path](const std::string& Entry)
					   {
						   const bool bIsPath = Entry.find('/') != std::string::npos;
						   const std::string_view Pattern =
							   std::string_view(Entry).substr(Entry.starts_with('/') ? 1 : 0);
						   // The file itself and every folder it is in.
						   size_t NameStart = 0;
						   while (true)
						   {
							   const size_t End = std::min(Path.find('/', NameStart), Path.size());
							   const size_t Start = bIsPath ? 0 : NameStart;
							   if (MatchesPattern(std::string_view(Path).substr(Start, End - Start), Pattern))
							   {
								   return true;
							   }
							   if (End == Path.size())
							   {
								   return false;
							   }
							   NameStart = End + 1;
						   }
					   });
}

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
	for (const auto& [Name, Scene] :
		 {std::pair("start scene ", &Project.StartScene), std::pair("loading scene ", &Project.LoadingScene)})
	{
		if (Scene->empty())
		{
			continue;
		}
		if (!IsFile(Root / PathFromUtf8(*Scene)))
		{
			Result.Error = std::string("The ") + Name + *Scene + " does not exist";
			return Result;
		}
		if (IsIgnoredByExport(*Scene, Project.ExportIgnore))
		{
			Result.Error = std::string("Project.json's ExportIgnore leaves out the ") + Name + *Scene;
			return Result;
		}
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
		!PlanContent(Plan,
					 Root,
					 Project.ExportIgnore,
					 ScriptFolder,
					 bHasGameModule,
					 Output,
					 PlayerFolder,
					 Result.Warnings,
					 Result.Error) ||
		(bHasGameModule &&
		 !AddToPlan(Plan, PathToUtf8(GameModule.lexically_relative(Root)), GameModule, Result.Error)) ||
		(!Project.ScriptAssemblies.empty() &&
		 !PlanDotNet(Plan, Desc.DotNetRoot, PlayerFolder, Result.Warnings, Result.Error)))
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
		// The game's project: the sources of its scripts did not come along, nor what it says about exports.
		Project.ScriptProject.clear();
		Project.ExportIgnore.clear();
		if (!Plan.contains(Project.Icon))
		{
			Project.Icon.clear();
		}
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
