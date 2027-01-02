#include "Core/ProjectFiles.h"

#include "Core/GameExport.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Core/SaveGameStore.h"

#include <algorithm>
#include <system_error>

namespace
{
bool EndsWith(std::string_view Name, std::string_view Ending)
{
	const auto ToLower = [](char Letter)
	{ return Letter >= 'A' && Letter <= 'Z' ? static_cast<char>(Letter - 'A' + 'a') : Letter; };
	return Name.size() >= Ending.size() &&
		   std::equal(Ending.rbegin(),
					  Ending.rend(),
					  Name.rbegin(),
					  [&ToLower](char Wanted, char Letter) { return Wanted == ToLower(Letter); });
}

/** Whether a folder, which is at the project's root if bAtRoot, has no content of the project. */
bool IsNoContent(const std::filesystem::path& Folder, const std::string& Name, bool bAtRoot)
{
	std::error_code Error;
	return Name.starts_with('.') || Name == "bin" || Name == "obj" || Name == IntermediateFolderName ||
		   Name == "Binaries" || (bAtRoot && Name == SavedFolderName) ||
		   std::filesystem::exists(Folder / GameExportManifestName, Error);
}
} // namespace

std::vector<std::string> ListProjectFiles(const std::filesystem::path& ProjectRoot,
										  std::initializer_list<std::string_view> Endings)
{
	std::vector<std::string> Files;
	std::error_code Error;
	for (auto It = std::filesystem::recursive_directory_iterator(
			 ProjectRoot, std::filesystem::directory_options::skip_permission_denied, Error);
		 !Error && It != std::filesystem::recursive_directory_iterator();
		 It.increment(Error))
	{
		const std::filesystem::path& Path = It->path();
		const std::string Name = PathToUtf8(Path.filename());
		std::error_code TypeError;
		if (It->is_directory(TypeError))
		{
			if (IsNoContent(Path, Name, It.depth() == 0))
			{
				It.disable_recursion_pending();
			}
			continue;
		}
		const bool bWanted = std::any_of(
			Endings.begin(), Endings.end(), [&Name](std::string_view Ending) { return EndsWith(Name, Ending); });
		if (bWanted && !Name.starts_with('.'))
		{
			Files.push_back(PathToUtf8(Path.lexically_relative(ProjectRoot)));
		}
	}
	std::sort(Files.begin(), Files.end());
	return Files;
}
