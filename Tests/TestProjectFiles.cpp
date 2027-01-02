#include "Core/ProjectFiles.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

TEST_CASE("The project's files are listed without those that are made, hidden or exported")
{
	const std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_project_files";
	std::filesystem::remove_all(Root);
	for (const char* Path : {"Main.scene.json",
							 "Levels/One.SCENE.JSON",
							 "Levels/Notes.txt",
							 "Levels/Saved/Two.scene.json",
							 "Saved/Three.scene.json",
							 ".git/Four.scene.json",
							 "Levels/.Five.scene.json",
							 "Intermediate/Six.scene.json",
							 "Scripts/bin/Seven.scene.json",
							 "Export/Eight.scene.json",
							 "Export/PolygonPounderExport.json"})
	{
		const std::filesystem::path File = Root / Path;
		std::filesystem::create_directories(File.parent_path());
		std::ofstream(File) << "{}";
	}
	CHECK(ListProjectFiles(Root, {".scene.json"}) ==
		  std::vector<std::string>{"Levels/One.SCENE.JSON", "Levels/Saved/Two.scene.json", "Main.scene.json"});
	CHECK(ListProjectFiles(Root, {".txt", ".psd"}) == std::vector<std::string>{"Levels/Notes.txt"});
	CHECK(ListProjectFiles(Root / "Nowhere", {".txt"}).empty());
	std::filesystem::remove_all(Root);
}
