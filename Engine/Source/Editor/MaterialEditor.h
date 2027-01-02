#pragma once

#include "Editor/AssetEditor.h"
#include "Editor/EditHistory.h"
#include "Editor/FileChooser.h"
#include "Editor/GraphMenu.h"
#include "Editor/MaterialDocument.h"
#include "Editor/MaterialPreview.h"
#include "Editor/NodeGraph.h"

#include <filesystem>
#include <future>
#include <optional>
#include <string>
#include <vector>

class FEditorMaterials;
class FThumbnails;

inline constexpr const char* MaterialEditorName = "Material Editor";

/**
 * Edits .material files, after Unreal's Material Editor: the graph of a material, or the parameters of a child of one.
 * What is made shows at once on a shape beside the graph, compiled in the background, and the meshes that have the
 * material follow when it is saved. What keeps a graph from being compiled is written at its nodes and below them.
 */
class FMaterialEditor final : public FAssetEditor
{
public:
	/** Materials and Thumbnails have to live longer. */
	FMaterialEditor(FRenderDevice& Device,
					FEditorMaterials& InMaterials,
					FThumbnails& InThumbnails,
					const std::filesystem::path& InProjectRoot,
					nvrhi::Format TargetFormat);
	~FMaterialEditor() override;

	bool IsModified() const override { return History.IsModified(); }

	/** What is edited, which anybody may change between frames. */
	FMaterialDocument& GetDocument() { return History.Current; }

	FNodeGraphCanvas& GetCanvas() { return Canvas; }
	const FMaterialPreview& GetPreview() const { return Preview; }

	/** What was wrong with the graph as it was compiled last. */
	const std::vector<FMaterialProblem>& GetProblems() const { return Shown.Problems; }
	/** Why a child cannot be shown, such as that its parent is not there; empty if it can. */
	const std::string& GetError() const { return Shown.Error; }

	/** Waits until what is edited now is compiled and shown, for tests and screenshots. */
	void FinishCompiling();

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
	/** What the background made of a document. */
	struct FCompiled
	{
		/** A graph's material, or the one of a child's parent. */
		FMaterialInstance Instance;
		std::vector<FMaterialProblem> Problems;
		std::string Error;
	};

	/** What of the document has to be compiled: a graph without its places, or the parent of a child. */
	static FMaterialDocument MakeCompileInput(const FMaterialDocument& Document);
	/** Starts compiling if the document has changed and nothing is being compiled, and shows what is done. */
	void UpdateCompile();
	void TakeCompiled();
	/** Gives the preview what was compiled, for a child with its parameters. */
	void ShowCompiled();

	void DrawGraph(FMaterialGraph& Graph);
	void ApplyActions(FMaterialGraph& Graph, const FGraphActions& Actions);
	void AcceptTexture(FMaterialGraph& Graph);
	void DrawProblems();
	void DrawGraphDetails(FMaterialGraph& Graph);
	void DrawNodeDetails(FMaterialGraph& Graph, FMaterialNode& Node);
	void DrawInputs(const FMaterialGraph& Graph, FMaterialNode& Node);
	void DrawProperty(FMaterialNode& Node, const FMaterialPropertyType& Property);
	void DrawChildDetails(FMaterialChild& Child);

	FEditorMaterials& Materials;
	FThumbnails& Thumbnails;
	FMaterialPreview Preview;
	TEditHistory<FMaterialDocument> History;
	FNodeGraphCanvas Canvas;
	FGraphMenu Menu;
	const std::vector<FGraphMenuItem> MenuItems;
	FFileChooser Files;

	std::future<FCompiled> Compiling;
	/** What is being compiled, or was last. */
	std::optional<FMaterialDocument> CompileInput;
	FCompiled Shown;
	/** The parameters of a child that the preview shows. */
	FMaterialParameters ShownParameters;
};
