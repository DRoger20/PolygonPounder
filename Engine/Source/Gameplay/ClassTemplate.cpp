#include "Gameplay/ClassTemplate.h"

#include "Core/PathUtf8.h"
#include "Gameplay/Actor.h"
#include "Gameplay/ActorComponent.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/SaveGame.h"

#include <algorithm>
#include <fstream>
#include <optional>
#include <system_error>
#include <utility>

namespace
{
constexpr size_t MaxNameLength = 64;

constexpr std::string_view HeaderText = R"(#pragma once

#include "{ParentHeader}"

#include "{Name}.generated.h"

/** Say here what it does: the editor shows it. */
UCLASS()
class {Class} : public {Parent}
{
	GENERATED_BODY()

public:
	/** When the game starts, or when it appears in the game. */
	void BeginPlay() override;

	/** Every frame. */
	void {Tick}(float DeltaSeconds) override;
};
)";

constexpr std::string_view SourceText = R"(#include "{Name}.h"

void {Class}::BeginPlay()
{
	Super::BeginPlay();
}

void {Class}::{Tick}(float DeltaSeconds)
{
	Super::{Tick}(DeltaSeconds);
}
)";

constexpr std::string_view GameInstanceHeaderText = R"(#pragma once

#include "{ParentHeader}"

#include "{Name}.generated.h"

/**
 * Lasts from the game's first level to its last: keep here what the levels share. Project.json's GameInstance has to
 * name it: "GameInstance": "{Name}".
 */
UCLASS()
class {Class} : public {Parent}
{
	GENERATED_BODY()

public:
	/** When the game starts, before its first level does. */
	void Init() override;

	/** When the game ends. */
	void Shutdown() override;
};
)";

constexpr std::string_view GameInstanceSourceText = R"(#include "{Name}.h"

#include "Gameplay/World.h"

void {Class}::Init()
{
	Super::Init();
}

void {Class}::Shutdown()
{
	Super::Shutdown();
}
)";

constexpr std::string_view SaveGameHeaderText = R"(#pragma once

#include "{ParentHeader}"

#include "{Name}.generated.h"

/** What the game saves: GetWorld()->SaveGameToSlot and LoadGameFromSlot<{Class}>. */
UCLASS()
class {Class} : public {Parent}
{
	GENERATED_BODY()

public:
	/** Where the player goes on: GetWorld()->GetCurrentLevelPath(). */
	UPROPERTY()
	FString Level;
};
)";

constexpr std::string_view SaveGameSourceText = R"(#include "{Name}.h"
)";

bool IsUpper(char Character)
{
	return Character >= 'A' && Character <= 'Z';
}

bool IsIdentifierCharacter(char Character)
{
	return IsUpper(Character) || (Character >= 'a' && Character <= 'z') || (Character >= '0' && Character <= '9') ||
		   Character == '_';
}

std::string GetCppName(const UClass& Class)
{
	return (Class.IsChildOf(AActor::StaticClass()) ? "A" : "U") + Class.GetName();
}

/** Replaces every "{Key}" in Text with its value. */
std::string Expand(std::string_view Text, const std::vector<std::pair<std::string, std::string>>& Values)
{
	std::string Result(Text);
	for (const auto& [Key, Value] : Values)
	{
		const std::string Placeholder = "{" + Key + "}";
		for (size_t Found = Result.find(Placeholder); Found != std::string::npos;
			 Found = Result.find(Placeholder, Found + Value.size()))
		{
			Result.replace(Found, Placeholder.size(), Value);
		}
	}
	return Result;
}

std::filesystem::path GetHeaderPath(const std::filesystem::path& SourceFolder, std::string_view Name)
{
	return SourceFolder / PathFromUtf8(std::string(Name) + ".h");
}

std::filesystem::path GetSourcePath(const std::filesystem::path& SourceFolder, std::string_view Name)
{
	return SourceFolder / PathFromUtf8(std::string(Name) + ".cpp");
}

/** Why a class cannot have this name, or an empty string. */
std::string CheckClassName(std::string_view Name, const FClassRegistry& Classes)
{
	const std::string Quoted = "\"" + std::string(Name) + "\"";
	if (Name.empty())
	{
		return "A class needs a name";
	}
	if (Name.size() > MaxNameLength)
	{
		return "A class name has at most " + std::to_string(MaxNameLength) + " characters";
	}
	if (!IsUpper(Name.front()) || !std::all_of(Name.begin(), Name.end(), IsIdentifierCharacter))
	{
		return Quoted + " is not a PascalCase name: an upper case letter, then letters, digits or underscores";
	}
	if (Classes.Find(Name) != nullptr)
	{
		return "There is a class called " + Quoted + " already";
	}
	return {};
}

/** The texts a new class starts with. */
struct FClassTexts
{
	std::string_view Header;
	std::string_view Source;
};

/** Those for a class that derives from Parent, or nothing if it is of no kind that games derive from. */
std::optional<FClassTexts> FindTemplate(const UClass& Parent)
{
	if (Parent.IsChildOf(AActor::StaticClass()) || Parent.IsChildOf(UActorComponent::StaticClass()))
	{
		return FClassTexts{HeaderText, SourceText};
	}
	if (Parent.IsChildOf(UGameInstance::StaticClass()))
	{
		return FClassTexts{GameInstanceHeaderText, GameInstanceSourceText};
	}
	if (Parent.IsChildOf(USaveGame::StaticClass()))
	{
		return FClassTexts{SaveGameHeaderText, SaveGameSourceText};
	}
	return std::nullopt;
}

bool WriteFile(const std::filesystem::path& File, const std::string& Text)
{
	std::ofstream Stream(File, std::ios::binary | std::ios::trunc);
	Stream << Text;
	Stream.close();
	return !Stream.fail();
}
} // namespace

std::string CheckNewGameplayClass(const std::filesystem::path& SourceFolder,
								  std::string_view Name,
								  std::string_view Parent,
								  const FClassRegistry& Classes)
{
	if (std::string Problem = CheckClassName(Name, Classes); !Problem.empty())
	{
		return Problem;
	}
	const UClass* ParentClass = Classes.Find(Parent);
	if (ParentClass == nullptr)
	{
		return "There is no class called \"" + std::string(Parent) + "\" to derive from";
	}
	if (ParentClass->GetBlueprint() != nullptr)
	{
		return std::string(Parent) + " is a Blueprint: C++ classes cannot derive from it";
	}
	if (!FindTemplate(*ParentClass))
	{
		return "Classes derive from Actor, ActorComponent, GameInstance, SaveGame or a class that does";
	}
	std::error_code Error;
	for (const std::filesystem::path& File : {GetHeaderPath(SourceFolder, Name), GetSourcePath(SourceFolder, Name)})
	{
		if (std::filesystem::exists(File, Error))
		{
			return PathToUtf8(File) + " exists already";
		}
	}
	return {};
}

FClassTemplateResult CreateGameplayClass(const std::filesystem::path& SourceFolder,
										 std::string_view Name,
										 std::string_view Parent,
										 const FClassRegistry& Classes)
{
	FClassTemplateResult Result;
	Result.Error = CheckNewGameplayClass(SourceFolder, Name, Parent, Classes);
	if (!Result.Error.empty())
	{
		return Result;
	}
	const UClass* ParentClass = Classes.Find(Parent);
	const bool bActor = ParentClass->IsChildOf(AActor::StaticClass());
	const std::string NameText(Name);
	Result.CppName = (bActor ? "A" : "U") + NameText;
	Result.Header = GetHeaderPath(SourceFolder, Name);
	Result.Source = GetSourcePath(SourceFolder, Name);
	std::error_code Error;
	const std::vector<std::pair<std::string, std::string>> Values = {
		{"Name", NameText},
		{"Class", Result.CppName},
		{"Parent", GetCppName(*ParentClass)},
		{"ParentHeader", ParentClass->GetHeader()},
		{"Tick", bActor ? "Tick" : "TickComponent"},
	};
	std::filesystem::create_directories(SourceFolder, Error);
	const FClassTexts Texts = *FindTemplate(*ParentClass);
	for (const auto& [File, Text] : {std::pair(Result.Header, Texts.Header), std::pair(Result.Source, Texts.Source)})
	{
		if (!WriteFile(File, Expand(Text, Values)))
		{
			Result.Error = "Cannot write " + PathToUtf8(File);
			return Result;
		}
	}
	Result.bSuccess = true;
	return Result;
}
