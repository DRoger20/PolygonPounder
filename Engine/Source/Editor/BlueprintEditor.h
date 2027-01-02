#pragma once

#include "Editor/AssetEditor.h"
#include "Editor/BlueprintDocument.h"
#include "Editor/EditHistory.h"
#include "Editor/FileChooser.h"
#include "Editor/GraphMenu.h"
#include "Editor/NodeGraph.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

class FAssetManager;
class FEditorGameplay;
class FProjectSettings;
class FTypeRegistry;

inline constexpr const char* BlueprintEditorName = "Blueprint Editor";

/**
 * Edits .blueprint files, after Unreal's Blueprint Editor: on the left the class that it derives from, its variables
 * and its events, in the middle the graph, and on the right the details of what is selected, or the defaults of the
 * class. What is wrong with it is written at its nodes and below them while it is edited. The game has it once it is
 * saved.
 */
class FBlueprintEditor final : public FAssetEditor
{
public:
	/** All of them have to live longer. */
	FBlueprintEditor(const FEditorGameplay& InGameplay,
					 const FTypeRegistry& InTypes,
					 FAssetManager& InAssets,
					 const FProjectSettings& InSettings);

	bool IsModified() const override { return History.IsModified(); }

	/** What is edited, which anybody may change between frames. */
	FBlueprint& GetBlueprint() { return History.Current; }
	FNodeGraphCanvas& GetCanvas() { return Canvas; }

	/** What is wrong with it, as of the last frame. */
	const std::vector<FBlueprintProblem>& GetProblems() const { return Problems; }

	/** The variable whose details are shown, or none. */
	const std::string& GetSelectedVariable() const { return SelectedVariable; }
	void SelectVariable(const std::string& Name);

protected:
	bool Load(const std::filesystem::path& File, std::string& OutError) override;
	bool Write(const std::filesystem::path& File, std::string& OutError) override;
	void Unload() override;
	void DrawToolbar() override;
	void DrawContent(double DeltaSeconds) override;
	bool CanUndo() const override { return History.CanUndo(); }
	bool CanRedo() const override { return History.CanRedo(); }
	void Undo() override { History.Undo(); }
	void Redo() override { History.Redo(); }
	void Commit() override { History.Commit(); }
	bool IsDragging() const override { return Canvas.IsDragging(); }

private:
	/** The classes there are, which may be others in the next frame. */
	FBlueprintContext MakeContext() const;
	void UpdateProblems(const FBlueprintContext& Context);

	void DrawClass(const FBlueprintContext& Context);
	void DrawVariables();
	void DrawEvents(const FBlueprintContext& Context);
	void DrawGraph(const FBlueprintContext& Context);
	void ApplyActions(const FBlueprintContext& Context, const FGraphActions& Actions);

	void DrawDetails(const FBlueprintContext& Context);
	void DrawDefaults(const FBlueprintContext& Context);
	void DrawVariableDetails(const FBlueprintContext& Context, size_t Index);
	void DrawNodeDetails(const FBlueprintContext& Context, uint32 Id);
	void DrawSettings(const FBlueprintContext& Context, uint32 Id);
	void DrawParameters(const FBlueprintContext& Context, uint32 Id);
	void DrawInputs(const FBlueprintContext& Context, FBlueprintNode& Node);

	/** A field for a name that others know, which takes effect when the user is done: true once then, with the new one.
	 */
	bool EditName(const char* Label,
				  const std::string& Name,
				  const std::function<bool(const std::string&)>& IsTaken,
				  std::string& OutName);
	/** A list of names, with a field to search it. True in the frame another one is chosen. */
	bool ChooseName(const char* Label,
					std::string& Name,
					const char* NoneLabel,
					const std::function<std::vector<std::string>()>& GetNames);
	/** A widget for a value as files have it, which Shown is while Value is null. True in the frame it changes. */
	bool EditValue(const FBlueprintContext& Context, const FValueType& Type, FJson& Value, const FJson& Shown);
	bool EditList(const FBlueprintContext& Context, const FValueType& Type, FJson& Value);

	const FEditorGameplay& Gameplay;
	const FTypeRegistry& Types;
	FAssetManager& Assets;
	const FProjectSettings& Settings;

	TEditHistory<FBlueprint> History;
	FNodeGraphCanvas Canvas;
	FGraphMenu Menu;
	/** Of the menu that was opened last. */
	std::vector<FBlueprintMenuEntry> MenuEntries;
	std::vector<FGraphMenuItem> MenuItems;
	FFileChooser Files;
	std::string SelectedVariable;

	std::vector<FBlueprintProblem> Problems;
	/** What they are the problems of, and with which classes. */
	std::optional<FBlueprint> Checked;
	uint32 CheckedVersion = 0;

	struct FNameEdit
	{
		ImGuiID Id = 0;
		std::string Text;
	};
	/** The name that is being typed. */
	FNameEdit NameEdit;
	/** What the open list is searched for. */
	ImGuiTextFilter NameFilter;
};
