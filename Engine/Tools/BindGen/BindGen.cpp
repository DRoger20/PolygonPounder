/*
 * PolygonPounderBindGen <output.cs>
 *
 * Writes the C# component and enum bindings for every engine type (see ScriptBindingGenerator.h). The file is only
 * rewritten when its contents change, so an unchanged engine does not trigger a managed rebuild. A game's own
 * generator is the same program with the game's types registered too, run with --namespace (PP_AddScriptBindings).
 */

#include "Core/EngineTypes.h"
#include "Scripting/ScriptBindingGenerator.h"

int main(int ArgumentCount, char** Arguments)
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	return RunScriptBindingTool(Types, ArgumentCount, Arguments);
}
