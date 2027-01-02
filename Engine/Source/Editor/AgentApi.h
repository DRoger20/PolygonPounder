#pragma once

#include "Core/Components.h"
#include "Core/Entity.h"
#include "Core/Json.h"
#include "Core/Scene.h"

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <optional>
#include <string>
#include <vector>

class FEditor;
class UClass;

/** What a command of the agent API is given and fills in. */
struct FAgentCall
{
	explicit FAgentCall(const FJson& InArgs) : Args(InArgs) {}

	/** The request's "Args" (an object; empty when the request has none). */
	const FJson& Args;
	FJson Result = FJson::object();
	std::string Error;
	std::vector<std::string> Warnings;

	/** Sets the error and returns false, for "return Call.Fail(...)". */
	bool Fail(std::string Message)
	{
		Error = std::move(Message);
		return false;
	}
};

/**
 * Lets AI agents, tools and tests drive the editor with JSON commands, through the same session functions the editor's
 * panels use, so every edit is undoable. Requests and responses:
 *
 *     { "Command": "CreateEntity", "Args": { "Name": "Ball", "Components": { "MeshRenderer": { ... } } }, "Id": 7 }
 *     { "Ok": true, "Command": "CreateEntity", "Id": 7, "Result": { "Entity": "#3.0", "Path": "Ball" } }
 *     { "Ok": false, "Command": "...", "Error": "...", "Warnings": [ ... ] }
 *
 * "Args" may be left out when a command takes none, and "Id" (any value) is passed back as it is. "Warnings", when
 * present, list what was skipped, as scene files report it. Help lists the commands with their arguments as JSON
 * schemas. Component values use the scene file format (FSceneSerializer), except that entity references are
 * strings: either "#<index>.<generation>", as responses give them, or a path of names from a root, "Board/Row 2/Cell",
 * which takes the first entity of each name. Handles change when the scene is rebuilt (undo, redo, opening a scene,
 * stopping play); paths do not. Each command that edits the scene is one undo step.
 */
class FAgentApi
{
public:
	struct FCommand
	{
		std::string Name;
		std::string Description;
		/** The arguments, as a JSON schema of an object. */
		FJson Arguments;
		/** Whether the command edits the scene (it then runs as one undo step). */
		bool bEdits = false;
		std::function<bool(FAgentCall& Call)> Run;
	};

	explicit FAgentApi(FEditor& InEditor);

	/** Runs one request and returns its response. Never throws; malformed requests get an error response. */
	FJson Execute(const FJson& Request);

	/**
	 * Runs an array of requests in order and returns the array of responses. After the first failure the remaining
	 * requests are not run; their responses say they were skipped.
	 */
	FJson ExecuteAll(const FJson& Requests);

	/**
	 * Serves requests from a stream until it ends: each line holds one request (or an array of them, run as
	 * ExecuteAll does), and gets one line back holding the response (or the array of responses), flushed at once.
	 * Blank lines are skipped; a line that is not JSON gets an error response. This is the editor's --agent mode, over
	 * standard input and output.
	 */
	void Serve(std::istream& In, std::ostream& Out);

	const std::vector<FCommand>& GetCommands() const { return Commands; }

	/** "#<index>.<generation>": how responses name an entity. */
	static std::string MakeEntityReference(FEntity Entity);

	/** The names from the root down to the entity, joined by '/'. */
	static std::string GetEntityPath(const FScene& Scene, FEntity Entity);

	/**
	 * The entity a reference names (see the class comment), or nullopt with OutError saying why. Null references are
	 * not entities; commands that accept "none" check for null themselves.
	 */
	static std::optional<FEntity> FindEntity(const FScene& Scene, const FJson& Reference, std::string& OutError);

private:
	void
	Add(std::string Name, std::string Description, FJson Arguments, bool bEdits, std::function<bool(FAgentCall&)> Run);
	void AddSceneCommands();
	void AddEditCommands();
	void AddLandscapeCommands();
	void AddFileAndPlayCommands();
	void AddCodeCommands();
	/** In AgentMaterialCommands.cpp. */
	void AddMaterialCommands();
	/** In AgentBlueprintCommands.cpp, and what DescribeClass says of a class that only Blueprints ask for. */
	void AddBlueprintCommands();
	static void DescribeForBlueprints(const UClass& Class, FJson& Result);

	/** Reads an entity argument: true with OutEntity set, or false with Call's error set. */
	bool ReadEntity(FAgentCall& Call, const char* Name, FEntity& OutEntity, bool bAllowNone = false);

	/** Reads a required place, [x, y, z] or the entity that is there: true with OutPlace set, or false with the error.
	 */
	bool ReadPlace(FAgentCall& Call, const char* Name, glm::vec3& OutPlace);

	/** An entity, its name, path and components, as GetEntity returns it. */
	FJson DescribeEntity(FEntity Entity);
	/**
	 * Entries as scene files have them (typed field values): the "Scripts" of a Script component, or for C++ classes
	 * (bNative) the "Classes" of an Actor component.
	 */
	FJson FormatClasses(const std::vector<FScriptEntry>& Entries, bool bNative) const;

	/** A project relative or absolute path argument, resolved against the project folder. */
	std::filesystem::path ResolvePath(const std::string& Path) const;

	FEditor& Editor;
	std::vector<FCommand> Commands;
};
