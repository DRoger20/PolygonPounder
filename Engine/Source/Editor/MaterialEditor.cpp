#include "Editor/MaterialEditor.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Editor/EditorMaterials.h"
#include "Editor/EditorPanels.h"
#include "Editor/Thumbnails.h"

#include <glm/gtc/type_ptr.hpp>
#include <imgui.h>

#include <algorithm>
#include <chrono>
#include <iterator>
#include <system_error>
#include <utility>

namespace
{
const ImVec4 ProblemTextColor(1.0f, 0.45f, 0.4f, 1.0f);
constexpr float SideWidth = 300.0f;
constexpr int MaxProblemLines = 4;

void WrappedText(const ImVec4& Color, const std::string& Text)
{
	ImGui::PushStyleColor(ImGuiCol_Text, Color);
	ImGui::TextWrapped("%s", Text.c_str());
	ImGui::PopStyleColor();
}

bool BeginRows()
{
	if (!ImGui::BeginTable("##Rows", 2, ImGuiTableFlags_SizingStretchProp))
	{
		return false;
	}
	ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, 2.0f);
	ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 3.0f);
	return true;
}

/** Numbers that can be dragged, or the field for a colour. */
bool EditNumbers(glm::vec4& Numbers, uint32 NumComponents, bool bColor)
{
	if (bColor && NumComponents >= 3)
	{
		constexpr ImGuiColorEditFlags Flags =
			static_cast<ImGuiColorEditFlags>(ImGuiColorEditFlags_Float) | ImGuiColorEditFlags_HDR;
		return NumComponents == 3 ? ImGui::ColorEdit3("##Value", glm::value_ptr(Numbers), Flags)
								  : ImGui::ColorEdit4("##Value", glm::value_ptr(Numbers), Flags);
	}
	return ImGui::DragScalarN("##Value",
							  ImGuiDataType_Float,
							  glm::value_ptr(Numbers),
							  static_cast<int>(std::clamp(NumComponents, 1u, 4u)),
							  0.01f);
}

/** One of the names in a list with commas, or nothing chosen. */
bool ChooseName(const char* Choices, std::string& Name)
{
	bool bChanged = false;
	if (ImGui::BeginCombo("##Value", Name.c_str()))
	{
		std::string_view Rest = Choices;
		while (!Rest.empty())
		{
			const size_t End = std::min(Rest.find(','), Rest.size());
			const std::string Choice(Rest.substr(0, End));
			if (ImGui::Selectable(Choice.c_str(), Choice == Name) && Choice != Name)
			{
				Name = Choice;
				bChanged = true;
			}
			Rest.remove_prefix(std::min(End + 1, Rest.size()));
		}
		ImGui::EndCombo();
	}
	return bChanged;
}

template <typename TEnum, size_t NumNames>
void ChooseEnum(const char* const (&Names)[NumNames], TEnum& Value)
{
	int Index = static_cast<int>(Value);
	if (ImGui::Combo("##Value", &Index, Names, static_cast<int>(NumNames)))
	{
		Value = static_cast<TEnum>(Index);
	}
}

bool IsColorInput(const FMaterialInputType& Type)
{
	return Type.NumComponents == 3 && std::string_view(Type.Name).ends_with("Color");
}
} // namespace

FMaterialEditor::FMaterialEditor(FRenderDevice& Device,
								 FEditorMaterials& InMaterials,
								 FThumbnails& InThumbnails,
								 const std::filesystem::path& InProjectRoot,
								 nvrhi::Format TargetFormat)
	: FAssetEditor(MaterialEditorName, InProjectRoot), Materials(InMaterials), Thumbnails(InThumbnails),
	  Preview(Device, InProjectRoot, TargetFormat), MenuItems(MakeMaterialMenu()), Files(InProjectRoot)
{
}

FMaterialEditor::~FMaterialEditor() = default;

bool FMaterialEditor::Load(const std::filesystem::path& File, std::string& OutError)
{
	std::vector<std::string> Warnings;
	std::optional<FMaterialDocument> Document = LoadMaterialDocument(File, Warnings, OutError);
	if (!Document)
	{
		return false;
	}
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Editor, Warning, "%s: %s", PathToUtf8(File.filename()).c_str(), Warning.c_str());
	}
	History.Reset(std::move(*Document));
	Canvas.Select({});
	Canvas.FrameContent(/*bSelectionOnly*/ false);
	// The parent may be another one under the same name.
	CompileInput.reset();
	return true;
}

bool FMaterialEditor::Write(const std::filesystem::path& File, std::string& OutError)
{
	if (!SaveJsonFile(File, WriteMaterialDocument(History.Current)))
	{
		OutError = "the file cannot be written";
		return false;
	}
	History.MarkSaved();
	return true;
}

void FMaterialEditor::Unload()
{
	Preview.Reset();
	History.Reset({});
	CompileInput.reset();
	Shown = {};
	ShownParameters.clear();
}

FMaterialDocument FMaterialEditor::MakeCompileInput(const FMaterialDocument& Document)
{
	if (const FMaterialChild* const Child = std::get_if<FMaterialChild>(&Document))
	{
		return FMaterialChild{Child->Parent, {}};
	}
	FMaterialGraph Graph = std::get<FMaterialGraph>(Document);
	Graph.Surface.Position = glm::vec2(0.0f);
	for (FMaterialNode& Node : Graph.Nodes)
	{
		Node.Position = glm::vec2(0.0f);
	}
	return Graph;
}

void FMaterialEditor::UpdateCompile()
{
	if (Compiling.valid())
	{
		if (Compiling.wait_for(std::chrono::seconds(0)) != std::future_status::ready)
		{
			return;
		}
		TakeCompiled();
	}
	FMaterialDocument Input = MakeCompileInput(History.Current);
	if (CompileInput == Input)
	{
		const FMaterialChild* const Child = std::get_if<FMaterialChild>(&History.Current);
		if (Child != nullptr && Child->Parameters != ShownParameters)
		{
			ShowCompiled();
		}
		return;
	}
	CompileInput = Input;
	Compiling = std::async(std::launch::async,
						   [&Compiler = Materials.GetCompiler(),
							Source = Materials.GetSource(),
							Root = ProjectRoot,
							Own = GetReference(),
							Document = std::move(Input)]()
						   {
							   FCompiled Result;
							   if (const FMaterialChild* const Child = std::get_if<FMaterialChild>(&Document))
							   {
								   FMaterialLoadResult Parent = LoadMaterial(Root, Child->Parent, Source);
								   Result.Instance = std::move(Parent.Instance);
								   Result.Error = std::move(Parent.Error);
								   if (std::find(Parent.Files.begin(), Parent.Files.end(), Own) != Parent.Files.end())
								   {
									   // As it is in its file, it may still have another one.
									   Result.Instance = {};
									   Result.Error = "it is a child of this one";
								   }
								   return Result;
							   }
							   Result.Instance = FMaterialInstance(
								   Compiler.Compile(std::get<FMaterialGraph>(Document), Result.Problems));
							   return Result;
						   });
}

void FMaterialEditor::TakeCompiled()
{
	FCompiled Result = Compiling.get();
	// A graph that is being worked on does not fit together much of the time: what was made of it last stays visible.
	if (Result.Instance.Material == nullptr && std::holds_alternative<FMaterialGraph>(History.Current))
	{
		Result.Instance = std::move(Shown.Instance);
	}
	Shown = std::move(Result);
	ShowCompiled();
}

void FMaterialEditor::ShowCompiled()
{
	FMaterialInstance Instance = Shown.Instance;
	ShownParameters.clear();
	if (const FMaterialChild* const Child = std::get_if<FMaterialChild>(&History.Current))
	{
		ShownParameters = Child->Parameters;
	}
	if (Instance.Material == nullptr)
	{
		return;
	}
	std::vector<std::string> Warnings;
	Instance.Apply(ShownParameters, Warnings);
	Preview.SetMaterial(Instance);
}

void FMaterialEditor::FinishCompiling()
{
	UpdateCompile();
	while (Compiling.valid())
	{
		Compiling.wait();
		UpdateCompile();
	}
}

void FMaterialEditor::DrawToolbar()
{
	if (const FMaterialChild* const Child = std::get_if<FMaterialChild>(&History.Current))
	{
		ImGui::SameLine();
		ImGui::BeginDisabled(Child->Parent.empty());
		if (ImGui::Button("Open Parent"))
		{
			// The child goes away in this, if it has no changes.
			const std::string Parent = Child->Parent;
			Open(Parent);
		}
		ImGui::EndDisabled();
	}
	if (Compiling.valid())
	{
		ImGui::SameLine();
		ImGui::TextDisabled("Compiling...");
	}
}

void FMaterialEditor::DrawContent(double DeltaSeconds)
{
	UpdateCompile();
	const bool bGraph = std::holds_alternative<FMaterialGraph>(History.Current);
	if (ImGui::BeginChild("##Side", ImVec2(bGraph ? SideWidth : 0.0f, 0.0f)))
	{
		Preview.Draw(std::min(ImGui::GetContentRegionAvail().x, bGraph ? SideWidth : SideWidth * 1.4f), DeltaSeconds);
		for (uint8 Index = 0; Index < static_cast<uint8>(EMaterialPreviewShape::Count); ++Index)
		{
			const auto Shape = static_cast<EMaterialPreviewShape>(Index);
			if (Index > 0)
			{
				ImGui::SameLine();
			}
			if (ImGui::RadioButton(LexToString(Shape), Preview.Shape == Shape))
			{
				Preview.Shape = Shape;
			}
		}
		if (bGraph)
		{
			DrawGraphDetails(std::get<FMaterialGraph>(History.Current));
		}
		else
		{
			DrawChildDetails(std::get<FMaterialChild>(History.Current));
		}
	}
	ImGui::EndChild();
	if (bGraph)
	{
		ImGui::SameLine();
		if (ImGui::BeginChild("##Graph"))
		{
			DrawGraph(std::get<FMaterialGraph>(History.Current));
		}
		ImGui::EndChild();
	}
}

void FMaterialEditor::DrawGraph(FMaterialGraph& Graph)
{
	const float LineHeight = ImGui::GetTextLineHeightWithSpacing();
	const int NumLines = std::min(static_cast<int>(Shown.Problems.size()), MaxProblemLines);
	const float ProblemHeight = NumLines == 0 ? 0.0f : static_cast<float>(NumLines) * LineHeight + 8.0f;
	FGraphContent Content = MakeMaterialContent(Graph, Shown.Problems);
	for (FGraphNode& Node : Content.Nodes)
	{
		const FMaterialNode& Original = *Graph.FindNode(Node.Id);
		if (Original.Type->FindProperty("Texture") == nullptr)
		{
			continue;
		}
		const std::string Texture = Original.GetText("Texture");
		std::error_code Error;
		const std::filesystem::file_time_type Time =
			std::filesystem::last_write_time(ProjectRoot / PathFromUtf8(Texture), Error);
		Node.Image = Error || Texture.empty() ? nullptr : Thumbnails.Get(Texture, Time);
	}
	const FNodeGraphCanvas::FCheckLink CheckLink = [&Graph](const FGraphLink& Link)
	{
		FMaterialGraph Changed = Graph;
		std::string Reason;
		Changed.Connect(Link.From, Link.Output, Link.To, Link.Input, Reason);
		return Reason;
	};
	FGraphActions Actions;
	if (ImGui::BeginChild("##Canvas", ImVec2(0.0f, -ProblemHeight)))
	{
		Actions = Canvas.Draw("##Nodes", Content, CheckLink);
		AcceptTexture(Graph);
		if (Actions.Menu)
		{
			Menu.Open(*Actions.Menu);
		}
		if (const std::optional<size_t> Added = Menu.Draw(MenuItems, Actions))
		{
			const FGraphMenuRequest& Request = Menu.GetRequest();
			Canvas.Select({AddMaterialNode(Graph, GetMaterialNodeTypes()[*Added], Request.Position, Request.Pin)});
		}
	}
	ImGui::EndChild();
	ApplyActions(Graph, Actions);
	DrawProblems();
}

void FMaterialEditor::ApplyActions(FMaterialGraph& Graph, const FGraphActions& Actions)
{
	const std::vector<uint32> Selected = Canvas.GetSelection();
	if (Actions.Moved != glm::vec2(0.0f))
	{
		for (const uint32 Id : Selected)
		{
			Graph.FindNode(Id)->Position += Actions.Moved;
		}
	}
	if (Actions.Connect)
	{
		const FGraphLink& Link = *Actions.Connect;
		std::string Error;
		Graph.Connect(Link.From, Link.Output, Link.To, Link.Input, Error);
	}
	if (Actions.Break)
	{
		const FGraphPinRef& Pin = *Actions.Break;
		const auto Break = [&Graph, &Pin](const FMaterialNode& Node)
		{
			std::vector<std::string> Broken;
			for (const auto& [Name, Input] : Node.Inputs)
			{
				if (Pin.bOutput ? Input.Node == Pin.Node && Input.Output == Pin.Pin
								: Node.Id == Pin.Node && Name == Pin.Pin && Input.Node != 0)
				{
					Broken.push_back(Name);
				}
			}
			for (const std::string& Name : Broken)
			{
				Graph.Disconnect(Node.Id, Name);
			}
		};
		Break(Graph.Surface);
		std::for_each(Graph.Nodes.begin(), Graph.Nodes.end(), Break);
	}
	if (Actions.bCopy || Actions.bCut)
	{
		const std::string Text = CopyMaterialNodes(Graph, Selected);
		if (!Text.empty())
		{
			ImGui::SetClipboardText(Text.c_str());
		}
	}
	if (Actions.bDuplicate)
	{
		glm::vec2 Corner(0.0f);
		bool bFirst = true;
		for (const uint32 Id : Selected)
		{
			if (Id != 0)
			{
				const glm::vec2& Position = Graph.FindNode(Id)->Position;
				Corner = bFirst ? Position : glm::min(Corner, Position);
				bFirst = false;
			}
		}
		std::vector<uint32> Copies =
			PasteMaterialNodes(Graph, CopyMaterialNodes(Graph, Selected), Corner + glm::vec2(40.0f));
		if (!Copies.empty())
		{
			Canvas.Select(std::move(Copies));
		}
	}
	if (Actions.bPaste)
	{
		const char* const Text = ImGui::GetClipboardText();
		std::vector<uint32> Pasted =
			PasteMaterialNodes(Graph, Text != nullptr ? Text : "", glm::round(Canvas.GetMouse()));
		if (!Pasted.empty())
		{
			Canvas.Select(std::move(Pasted));
		}
	}
	if (Actions.bDelete || Actions.bCut)
	{
		for (const uint32 Id : Selected)
		{
			Graph.RemoveNode(Id);
		}
	}
}

void FMaterialEditor::AcceptTexture(FMaterialGraph& Graph)
{
	if (!ImGui::BeginDragDropTarget())
	{
		return;
	}
	if (const ImGuiPayload* const Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
	{
		const std::string Path = ReadAssetPayload(*Payload);
		if (FThumbnails::IsImage(Path))
		{
			const uint32 Id = Graph.AddNode(*FindMaterialNodeType("TextureSample"), glm::round(Canvas.GetMouse()));
			Graph.FindNode(Id)->SetProperty("Texture", Path);
			Canvas.Select({Id});
		}
	}
	ImGui::EndDragDropTarget();
}

void FMaterialEditor::DrawProblems()
{
	if (Shown.Problems.empty() || !ImGui::BeginChild("##Problems"))
	{
		if (!Shown.Problems.empty())
		{
			ImGui::EndChild();
		}
		return;
	}
	for (size_t Index = 0; Index < Shown.Problems.size(); ++Index)
	{
		const FMaterialProblem& Problem = Shown.Problems[Index];
		ImGui::PushID(static_cast<int>(Index));
		ImGui::PushStyleColor(ImGuiCol_Text, ProblemTextColor);
		// Errors of the shader compiler have several lines.
		const std::string Line = Problem.Message.substr(0, Problem.Message.find('\n'));
		if (ImGui::Selectable(Line.c_str()))
		{
			Canvas.Select({Problem.Node});
			Canvas.FrameContent(/*bSelectionOnly*/ true);
		}
		ImGui::PopStyleColor();
		ImGui::SetItemTooltip("%s", Problem.Message.c_str());
		ImGui::PopID();
	}
	ImGui::EndChild();
}

void FMaterialEditor::DrawGraphDetails(FMaterialGraph& Graph)
{
	const std::vector<uint32>& Selected = Canvas.GetSelection();
	FMaterialNode* const Node = Selected.empty() ? &Graph.Surface : Graph.FindNode(Selected.back());
	if (Node == nullptr)
	{
		return;
	}
	ImGui::PushID(static_cast<int>(Node->Id));
	ImGui::SeparatorText(Node->Type->Title);
	ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
	ImGui::TextWrapped("%s", Node->Type->Tooltip);
	ImGui::PopStyleColor();
	if (BeginRows())
	{
		DrawNodeDetails(Graph, *Node);
		ImGui::EndTable();
	}
	ImGui::PopID();
}

void FMaterialEditor::DrawNodeDetails(FMaterialGraph& Graph, FMaterialNode& Node)
{
	if (Node.Id == 0)
	{
		ImGui::PushID("AlphaMode");
		BeginPropertyRow(
			"Alpha Mode",
			"Opaque: solid everywhere. Cutout: absent where the opacity is below Alpha Cutoff. Blend: what is "
			"behind shows through");
		ChooseEnum(MaterialAlphaModeNames, Graph.AlphaMode);
		ImGui::PopID();
		ImGui::PushID("Shading");
		BeginPropertyRow("Shading", "DefaultLit: by the scene's lights. Unlit: it only has its emissive colour");
		ChooseEnum(MaterialShadingNames, Graph.Shading);
		ImGui::PopID();
		ImGui::PushID("TwoSided");
		BeginPropertyRow("Two Sided", "Also seen from behind, such as leaves and cloth");
		ImGui::Checkbox("##Value", &Graph.bTwoSided);
		ImGui::PopID();
		ImGui::PushID("AlphaCutoff");
		BeginPropertyRow("Alpha Cutoff", "The opacity below which a cutout material is absent");
		ImGui::BeginDisabled(Graph.AlphaMode == EAlphaMode::Opaque);
		ImGui::SliderFloat("##Value", &Graph.AlphaCutoff, 0.0f, 1.0f, "%.2f", ImGuiSliderFlags_AlwaysClamp);
		ImGui::EndDisabled();
		ImGui::PopID();
	}
	for (const FMaterialPropertyType& Property : Node.Type->Properties)
	{
		DrawProperty(Node, Property);
	}
	DrawInputs(Graph, Node);
}

void FMaterialEditor::DrawInputs(const FMaterialGraph& Graph, FMaterialNode& Node)
{
	for (const FMaterialInputType& Type : Node.Type->Inputs)
	{
		ImGui::PushID(Type.Name);
		const bool bUsed = Node.Id != 0 || IsMaterialInputUsed(Graph, Type.Name);
		const auto Found = Node.Inputs.find(Type.Name);
		const bool bConnected = Found != Node.Inputs.end() && Found->second.Node != 0;
		const bool bOwn = Found != Node.Inputs.end() && Found->second.NumComponents > 0;
		BeginPropertyRow(Type.Name,
						 bUsed ? "What flows in where nothing is connected"
							   : "It has no effect with this alpha mode and shading");
		ImGui::BeginDisabled(!bUsed);
		if (bConnected)
		{
			const FMaterialNode* const From = Graph.FindNode(Found->second.Node);
			ImGui::TextDisabled("%s", From != nullptr ? From->Describe().c_str() : "");
		}
		else
		{
			FMaterialInput Input = bOwn ? Found->second : FMaterialInput{};
			if (!bOwn)
			{
				Input.NumComponents = std::max(Type.NumComponents, 1u);
				Input.Numbers = glm::vec4(Type.Default);
			}
			if (!bOwn && Type.DefaultCode != nullptr)
			{
				ImGui::TextDisabled("(%s)", Type.DefaultName);
			}
			else
			{
				// One number stands for as many as are needed, but a colour is picked as one.
				const bool bColor = IsColorInput(Type);
				const uint32 Count = bColor ? 3u : Input.NumComponents;
				if (EditNumbers(Input.Numbers, Count, bColor))
				{
					Input.NumComponents = Count;
					Input.Numbers = Count == 1 ? glm::vec4(Input.Numbers.x) : Input.Numbers;
					for (uint32 Index = Count; Count > 1 && Index < 4; ++Index)
					{
						Input.Numbers[static_cast<glm::length_t>(Index)] = 0.0f;
					}
					Node.Inputs[Type.Name] = Input;
				}
			}
			if (ImGui::BeginPopupContextItem("##InputMenu"))
			{
				for (uint32 Count = 1; Type.NumComponents != 1 && Count <= 4; ++Count)
				{
					if (Count != 1 && Type.NumComponents != 0 && Count != Type.NumComponents)
					{
						continue;
					}
					const std::string Label = Count == 1 ? "One Number" : std::to_string(Count) + " Numbers";
					if (ImGui::MenuItem(Label.c_str(), nullptr, bOwn && Input.NumComponents == Count))
					{
						FMaterialInput& Changed = Node.Inputs[Type.Name];
						Changed = FMaterialInput{};
						Changed.NumComponents = Count;
						Changed.Numbers = glm::vec4(Input.Numbers.x);
						for (uint32 Index = Count; Count > 1 && Index < 4; ++Index)
						{
							Changed.Numbers[static_cast<glm::length_t>(Index)] = 0.0f;
						}
					}
				}
				if (ImGui::MenuItem("Use the Default", nullptr, false, bOwn))
				{
					Node.Inputs.erase(Node.Inputs.find(Type.Name));
				}
				ImGui::EndPopup();
			}
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}
}

void FMaterialEditor::DrawProperty(FMaterialNode& Node, const FMaterialPropertyType& Property)
{
	ImGui::PushID(Property.Name);
	BeginPropertyRow(Property.Name, Property.Tooltip);
	FMaterialParameter Value = Node.GetText(Property.Name);
	bool bChanged = false;
	switch (Property.Type)
	{
		case EMaterialPropertyType::Numbers:
		case EMaterialPropertyType::Color:
		{
			glm::vec4 Numbers = Node.GetNumbers(Property.Name);
			bChanged = EditNumbers(Numbers, Property.NumComponents, Property.Type == EMaterialPropertyType::Color);
			Value = Numbers;
			break;
		}
		case EMaterialPropertyType::Bool:
		{
			glm::vec4 Numbers = Node.GetNumbers(Property.Name);
			bool bTicked = Numbers.x != 0.0f;
			bChanged = ImGui::Checkbox("##Value", &bTicked);
			Numbers.x = bTicked ? 1.0f : 0.0f;
			Value = Numbers;
			break;
		}
		case EMaterialPropertyType::Choice:
			bChanged = ChooseName(Property.Choices, std::get<std::string>(Value));
			break;
		case EMaterialPropertyType::Text:
			bChanged = EditorInputText("##Value", std::get<std::string>(Value));
			break;
		case EMaterialPropertyType::Texture:
			bChanged = Files.Edit("##Value", std::get<std::string>(Value), "None", TextureFileEndings);
			break;
	}
	if (bChanged)
	{
		Node.SetProperty(Property.Name, std::move(Value));
	}
	ImGui::PopID();
}

void FMaterialEditor::DrawChildDetails(FMaterialChild& Child)
{
	ImGui::SeparatorText("Parameters");
	if (!Shown.Error.empty())
	{
		WrappedText(ProblemTextColor, "The parent cannot be used: " + Shown.Error);
	}
	if (!BeginRows())
	{
		return;
	}
	ImGui::PushID("##Parent");
	BeginPropertyRow("Parent", "The material whose graph this one has");
	Files.Edit("##Value", Child.Parent, "None", {MaterialFileSuffix}, /*bCanBeNone*/ false);
	ImGui::PopID();

	// Whether a child has a parameter of its own, before its name as in Unreal.
	const auto DrawRow = [&Child](const std::string& Name, const FMaterialParameter& Default, const auto& Edit)
	{
		ImGui::PushID(Name.c_str());
		const auto Found = Child.Parameters.find(Name);
		const bool bHas = Found != Child.Parameters.end() && Found->second.index() == Default.index();
		BeginPropertyRow(Name.c_str(), "");
		bool bOwn = bHas;
		if (ImGui::Checkbox("##Own", &bOwn))
		{
			if (bOwn)
			{
				Child.Parameters[Name] = Default;
			}
			else
			{
				Child.Parameters.erase(Found);
			}
		}
		ImGui::SetItemTooltip("Another value than the parent's");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-1.0f);
		ImGui::BeginDisabled(!bHas || !bOwn);
		FMaterialParameter Value = bHas && bOwn ? Child.Parameters[Name] : Default;
		if (Edit(Value) && bHas && bOwn)
		{
			Child.Parameters[Name] = std::move(Value);
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	};
	if (Shown.Instance.Material != nullptr)
	{
		const FCompiledMaterial& Material = *Shown.Instance.Material;
		for (size_t Index = 0; Index < Material.Values.size(); ++Index)
		{
			const FMaterialValue& Value = Material.Values[Index];
			if (!Value.Name.empty())
			{
				DrawRow(Value.Name,
						Shown.Instance.Values[Index],
						[&Value](FMaterialParameter& Parameter)
						{ return EditNumbers(std::get<glm::vec4>(Parameter), Value.NumComponents, true); });
			}
		}
		for (size_t Index = 0; Index < Material.Textures.size(); ++Index)
		{
			const FMaterialTexture& Texture = Material.Textures[Index];
			if (!Texture.Name.empty())
			{
				DrawRow(
					Texture.Name,
					Shown.Instance.Textures[Index],
					[this](FMaterialParameter& Parameter)
					{ return Files.Edit("##Value", std::get<std::string>(Parameter), "None", TextureFileEndings); });
			}
		}
	}
	ImGui::EndTable();
}
