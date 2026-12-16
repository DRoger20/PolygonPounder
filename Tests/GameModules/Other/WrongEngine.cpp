#include "Gameplay/GameModuleApi.h"

#include <cstdlib>

// A module of another build of the engine: programs ask for its id before anything else, and then leave it alone.

PP_MODULE_EXPORT const char* PolygonPounderModuleBuildId()
{
	return "another build";
}

PP_MODULE_EXPORT void PolygonPounderModuleStart(const FGameModuleHost&, FGameModuleInfo&)
{
	std::abort();
}
