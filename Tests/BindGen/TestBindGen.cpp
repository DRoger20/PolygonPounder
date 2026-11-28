/*
 * PolygonPounderTestBindGen <output.cs> --namespace TestGame
 *
 * The test game's binding generator, written the way a game writes its own: register the engine's types and the
 * game's, then hand over to RunScriptBindingTool. Its output is compiled into the test scripts.
 */

#include "Core/EngineTypes.h"
#include "Scripting/ScriptBindingGenerator.h"
#include "TestGameTypes.h"

int main(int ArgumentCount, char** Arguments)
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	RegisterTestGameTypes(Types);
	return RunScriptBindingTool(Types, ArgumentCount, Arguments);
}
