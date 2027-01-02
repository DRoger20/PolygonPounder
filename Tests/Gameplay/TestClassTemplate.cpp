#include "Gameplay/ClassRegistry.h"
#include "Gameplay/ClassTemplate.h"
#include "Gameplay/Object.h"
#include "HeaderTool/HeaderParser.h"

#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <system_error>
#include <utility>

namespace
{
/** A source folder for the test, removed afterwards. */
struct FSourceFolder
{
	std::filesystem::path Path = std::filesystem::temp_directory_path() / "pp_class_template" / "Source";

	FSourceFolder() { std::filesystem::remove_all(Path.parent_path()); }
	~FSourceFolder()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path.parent_path(), Error);
	}
	FSourceFolder(const FSourceFolder&) = delete;
	FSourceFolder& operator=(const FSourceFolder&) = delete;
};

std::string ReadText(const std::filesystem::path& File)
{
	std::ifstream Stream(File, std::ios::binary);
	return std::string(std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>());
}

bool Contains(const std::string& Text, const std::string& Part)
{
	return Text.find(Part) != std::string::npos;
}
} // namespace

TEST_CASE("A new actor class is written as a header the header tool reads, and a source file")
{
	const FSourceFolder Folder;
	const FClassRegistry Classes;
	const FClassTemplateResult Result = CreateGameplayClass(Folder.Path, "Door", "Actor", Classes);
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	CHECK(Result.CppName == "ADoor");
	CHECK(Result.Header == Folder.Path / "Door.h");
	CHECK(Result.Source == Folder.Path / "Door.cpp");

	const std::string Header = ReadText(Result.Header);
	CHECK(Contains(Header, "#include \"Gameplay/Actor.h\""));
	CHECK(Contains(Header, "class ADoor : public AActor"));
	CHECK(Contains(Header, "void Tick(float DeltaSeconds) override;"));
	const std::string Source = ReadText(Result.Source);
	CHECK(Contains(Source, "#include \"Door.h\""));
	CHECK(Contains(Source, "Super::BeginPlay();"));
	CHECK(Contains(Source, "void ADoor::Tick(float DeltaSeconds)"));

	const FParsedHeader Parsed = ParseHeader(Header, "Door.h");
	CHECK(Parsed.Errors.empty());
	REQUIRE(Parsed.Classes.size() == 1);
	CHECK(Parsed.Classes[0].Name == "Door");
	CHECK(Parsed.Classes[0].BaseName == "AActor");
}

TEST_CASE("A new component class derives from a component, and ticks as components do")
{
	const FSourceFolder Folder;
	const FClassRegistry Classes;
	const FClassTemplateResult Result = CreateGameplayClass(Folder.Path, "Health", "ActorComponent", Classes);
	REQUIRE_MESSAGE(Result.bSuccess, Result.Error);
	CHECK(Result.CppName == "UHealth");
	const std::string Header = ReadText(Result.Header);
	CHECK(Contains(Header, "#include \"Gameplay/ActorComponent.h\""));
	CHECK(Contains(Header, "class UHealth : public UActorComponent"));
	CHECK(Contains(Header, "void TickComponent(float DeltaSeconds) override;"));
	CHECK(Contains(ReadText(Result.Source), "Super::TickComponent(DeltaSeconds);"));
}

TEST_CASE("New game instances and save games have what those are for, and no ticks")
{
	const FSourceFolder Folder;
	const FClassRegistry Classes;
	const FClassTemplateResult Instance = CreateGameplayClass(Folder.Path, "Session", "GameInstance", Classes);
	REQUIRE_MESSAGE(Instance.bSuccess, Instance.Error);
	CHECK(Instance.CppName == "USession");
	const std::string InstanceHeader = ReadText(Instance.Header);
	CHECK(Contains(InstanceHeader, "class USession : public UGameInstance"));
	CHECK(Contains(InstanceHeader, "void Init() override;"));
	CHECK(Contains(InstanceHeader, "\"GameInstance\": \"Session\""));
	CHECK(Contains(ReadText(Instance.Source), "void USession::Shutdown()"));

	const FClassTemplateResult Save = CreateGameplayClass(Folder.Path, "Progress", "SaveGame", Classes);
	REQUIRE_MESSAGE(Save.bSuccess, Save.Error);
	const std::string SaveHeader = ReadText(Save.Header);
	CHECK(Contains(SaveHeader, "class UProgress : public USaveGame"));
	CHECK(Contains(SaveHeader, "LoadGameFromSlot<UProgress>"));
	CHECK(Contains(ReadText(Save.Source), "#include \"Progress.h\""));

	for (const auto& [Text, File] :
		 {std::pair(InstanceHeader, std::string("Session.h")), std::pair(SaveHeader, std::string("Progress.h"))})
	{
		const FParsedHeader Parsed = ParseHeader(Text, File);
		CHECK_MESSAGE(Parsed.Errors.empty(), File);
		CHECK(Parsed.Classes.size() == 1);
		CHECK_FALSE(Contains(Text, "Tick"));
	}
}

TEST_CASE("New classes need a free PascalCase name and a parent that is of a kind games derive from")
{
	const FSourceFolder Folder;
	FClassRegistry Classes;
	// A class of no kind that games derive from.
	const UClass Plain("Plain", "", "Plain.h", UObject::StaticClass(), nullptr, true, EClassPlacement::Inherit, {}, {});
	REQUIRE(Classes.Add(&Plain));
	const auto Error = [&](std::string_view Name, std::string_view Parent)
	{
		const FClassTemplateResult Result = CreateGameplayClass(Folder.Path, Name, Parent, Classes);
		CHECK_FALSE(Result.bSuccess);
		return Result.Error;
	};
	CHECK(Error("", "Actor") == "A class needs a name");
	CHECK(Contains(Error(std::string(65, 'X'), "Actor"), "at most 64"));
	CHECK(Contains(Error("door", "Actor"), "PascalCase"));
	CHECK(Contains(Error("ADoor Two", "Actor"), "PascalCase"));
	CHECK(Contains(Error("2Door", "Actor"), "PascalCase"));
	CHECK(Contains(Error("Actor", "Actor"), "There is a class called \"Actor\" already"));
	CHECK(Contains(Error("Door", "Nothing"), "no class called \"Nothing\""));
	CHECK(Contains(Error("Door", "Object"), "no class called \"Object\""));
	CHECK(Contains(Error("Door", "Plain"), "derive from Actor, ActorComponent"));
	CHECK_FALSE(std::filesystem::exists(Folder.Path));

	// Files there are stay as they are.
	std::filesystem::create_directories(Folder.Path);
	std::ofstream(Folder.Path / "Door.cpp") << "mine";
	CHECK(Contains(Error("Door", "Actor"), "exists already"));
	CHECK(ReadText(Folder.Path / "Door.cpp") == "mine");
	CHECK_FALSE(std::filesystem::exists(Folder.Path / "Door.h"));
}
