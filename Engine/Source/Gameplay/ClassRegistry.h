#pragma once

#include "Core/Components.h"

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class UClass;

/** The gameplay classes there are, by name: the engine's, those of the loaded game module, and the Blueprints. */
class FClassRegistry
{
public:
	/** Starts with the engine's classes. */
	FClassRegistry();

	/** Adds a class; false, after logging why, if there is another of its name. */
	bool Add(const UClass* Class);

	/** Forgets a class, before its module or its Blueprint is unloaded. */
	void Remove(const UClass* Class);

	/** The class of a name as scenes write it (without A or U), or null. */
	const UClass* Find(std::string_view Name) const;

	/** Every class, sorted by name. */
	const std::vector<const UClass*>& GetClasses() const { return Classes; }

	/** The names of the classes that objects can be made of and that are Base or derive from it, sorted. */
	std::vector<std::string> GetNamesOf(const UClass* Base) const;

	/** The names of the classes the editor offers for entities: placeable actors and components (UClass::IsPlaceable).
	 */
	std::vector<std::string> GetPlaceableClasses() const;

	/** The editable properties of a class with the values new objects have, or nothing for an unknown or abstract
	 * class. */
	std::optional<std::vector<FScriptField>> Describe(std::string_view Name) const;

private:
	std::vector<const UClass*> Classes;
};
