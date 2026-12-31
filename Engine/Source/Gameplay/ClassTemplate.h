#pragma once

#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

class FClassRegistry;

struct FClassTemplateResult
{
	/** False when the class could not be created; Error then says why. */
	bool bSuccess = false;
	std::string Error;
	/** The class as C++ calls it: ADoor. */
	std::string CppName;
	/** Its header and its source file. */
	std::filesystem::path Header;
	std::filesystem::path Source;
};

/**
 * Why a new class cannot be written into a game's source folder, or an empty string if it can. Name is a PascalCase
 * identifier without the A or U that C++ puts before it, as scenes write it; one that Classes or the folder has already
 * is refused. Parent is the name of a class in Classes: an actor, a component, a game instance or a save game.
 */
std::string CheckNewGameplayClass(const std::filesystem::path& SourceFolder,
								  std::string_view Name,
								  std::string_view Parent,
								  const FClassRegistry& Classes);

/**
 * Writes the first version of a gameplay class into a game's source folder, <Name>.h and <Name>.cpp: a UCLASS that
 * derives from Parent, with the functions to fill in that such a class usually has: BeginPlay and Tick, or Init and
 * Shutdown for a game instance. Refuses what CheckNewGameplayClass refuses.
 */
FClassTemplateResult CreateGameplayClass(const std::filesystem::path& SourceFolder,
										 std::string_view Name,
										 std::string_view Parent,
										 const FClassRegistry& Classes);
