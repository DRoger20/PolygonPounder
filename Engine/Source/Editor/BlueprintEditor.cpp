#include "Editor/BlueprintEditor.h"

#include "Core/AssetManager.h"
#include "Core/Log.h"
#include "Core/PathUtf8.h"
#include "Core/SceneSerializer.h"
#include "Editor/EditorGameplay.h"
#include "Editor/EditorPanels.h"
#include "Editor/GraphProblems.h"
#include "Editor/ProjectSettings.h"
#include "Gameplay/ClassRegistry.h"

#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <utility>

namespace
{
constexpr float ClassWidth = 250.0f;
constexpr float DetailsWidth = 300.0f;

void DescriptionText(const std::string& Text)
{
	if (!Text.empty())
	{
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("%s", Text.c_str());
		ImGui::PopStyleColor();
	}
}

/** A dot in the colour of a type, before what has it. */
void TypeDot(const FValueType& Type)
{
	const float Height = ImGui::GetTextLineHeight();
	const ImVec2 Corner = ImGui::GetCursorScreenPos();
	ImGui::GetWindowDrawList()->AddCircleFilled(
		ImVec2(Corner.x + Height * 0.5f, Corner.y + Height * 0.5f), Height * 0.28f, GetBlueprintTypeColor(Type));
	ImGui::Dummy(ImVec2(Height, Height));
	ImGui::SameLine(0.0f, 4.0f);
}

/** A heading with a button that adds to what is below it. True when it is pressed. */
bool HeadingWithButton(const char* Heading, const char* Tooltip)
{
	const float End = ImGui::GetCursorPosX() + ImGui::GetContentRegionAvail().x;
	ImGui::SeparatorText(Heading);
	ImGui::PushID(Heading);
	ImGui::SameLine(End - ImGui::GetFrameHeight());
	const bool bPressed = ImGui::SmallButton("+");
	ImGui::SetItemTooltip("%s", Tooltip);
	ImGui::PopID();
	return bPressed;
}

/** The type of a variable or a parameter. True in the frame it changes. */
bool EditType(FValueType& Type)
{
	bool bChanged = false;
	FValueType Single = Type;
	Single.bList = false;
	if (ImGui::BeginCombo("##Value", LexToString(Single).c_str()))
	{
		for (const FValueType& Choice : GetValueTypes())
		{
			TypeDot(Choice);
			if (ImGui::Selectable(LexToString(Choice).c_str(), Choice == Single) && Choice != Single)
			{
				const bool bList = Type.bList;
				Type = Choice;
				Type.bList = bList;
				bChanged = true;
			}
		}
		ImGui::EndCombo();
	}
	return bChanged;
}

const std::initializer_list<std::string_view>& GetFileEndings(EAssetType Type)
{
	static constexpr std::initializer_list<std::string_view> Models = {".fbx", ".obj"};
	static constexpr std::initializer_list<std::string_view> Environments = {".hdr"};
	static constexpr std::initializer_list<std::string_view> Sounds = {".wav", ".ogg", ".mp3", ".flac"};
	static constexpr std::initializer_list<std::string_view> Fonts = {".ttf", ".otf"};
	static constexpr std::initializer_list<std::string_view> Landscapes = {".landscape"};
	static constexpr std::initializer_list<std::string_view> Materials = {".material"};
	switch (Type)
	{
		case EAssetType::Mesh:
		case EAssetType::Skeleton:
		case EAssetType::Animation:
			break;
		case EAssetType::Texture:
			return TextureFileEndings;
		case EAssetType::Environment:
			return Environments;
		case EAssetType::Sound:
			return Sounds;
		case EAssetType::Font:
			return Fonts;
		case EAssetType::Landscape:
			return Landscapes;
		case EAssetType::Material:
			return Materials;
	}
	return Models;
}

/** The widget of a value that is no file, class or actor. */
bool EditPlainValue(const FValueType& Type, FDynamicValue& Value)
{
	switch (Type.Kind)
	{
		case EValueKind::Bool:
			return ImGui::Checkbox("##Value", &std::get<bool>(Value));
		case EValueKind::Int:
			return ImGui::DragInt("##Value", &std::get<int32>(Value), 0.1f);
		case EValueKind::Float:
			return ImGui::DragFloat("##Value", &std::get<float>(Value), 0.01f, 0.0f, 0.0f, "%.3f");
		case EValueKind::Vector2D:
			return ImGui::DragFloat2("##Value", glm::value_ptr(std::get<glm::vec2>(Value)), 0.01f);
		case EValueKind::Vector:
			return ImGui::DragFloat3("##Value", glm::value_ptr(std::get<glm::vec3>(Value)), 0.01f);
		case EValueKind::Rotator:
		{
			const bool bChanged = ImGui::DragFloat3("##Value", glm::value_ptr(std::get<glm::vec3>(Value)), 0.5f);
			ImGui::SetItemTooltip("Pitch, yaw and roll in degrees");
			return bChanged;
		}
		case EValueKind::Color:
			return ImGui::ColorEdit4("##Value",
									 glm::value_ptr(std::get<glm::vec4>(Value)),
									 static_cast<ImGuiColorEditFlags>(ImGuiColorEditFlags_Float) |
										 ImGuiColorEditFlags_HDR);
		case EValueKind::String:
			return EditorInputText("##Value", std::get<std::string>(Value));
		case EValueKind::Exec:
		case EValueKind::Actor:
		case EValueKind::Class:
		case EValueKind::Asset:
			break;
	}
	return false;
}
} // namespace

FBlueprintEditor::FBlueprintEditor(const FEditorGameplay& InGameplay,
								   const FTypeRegistry& InTypes,
								   FAssetManager& InAssets,
								   const FProjectSettings& InSettings)
	: FAssetEditor(BlueprintEditorName, InAssets.GetProjectRoot()), Gameplay(InGameplay), Types(InTypes),
	  Assets(InAssets), Settings(InSettings), Files(InAssets.GetProjectRoot())
{
}

FBlueprintContext FBlueprintEditor::MakeContext() const
{
	// Without the assets: each letter of a path would be looked for.
	return {&Gameplay.GetClasses(), &Types, nullptr, GetBlueprintClassName(PathFromUtf8(GetReference()))};
}

bool FBlueprintEditor::Load(const std::filesystem::path& File, std::string& OutError)
{
	std::vector<std::string> Warnings;
	std::optional<FBlueprint> Blueprint = LoadBlueprint(File, Warnings, OutError);
	if (!Blueprint)
	{
		return false;
	}
	for (const std::string& Warning : Warnings)
	{
		PP_LOG(Editor, Warning, "%s: %s", PathToUtf8(File.filename()).c_str(), Warning.c_str());
	}
	ArrangeBlueprint(*Blueprint, {&Gameplay.GetClasses(), &Types, nullptr, GetBlueprintClassName(File)});
	History.Reset(std::move(*Blueprint));
	Canvas.Select({});
	Canvas.FrameContent(/*bSelectionOnly*/ false);
	SelectedVariable.clear();
	Checked.reset();
	return true;
}

bool FBlueprintEditor::Write(const std::filesystem::path& File, std::string& OutError)
{
	if (!SaveJsonFile(File, WriteBlueprint(History.Current)))
	{
		OutError = "the file cannot be written";
		return false;
	}
	History.MarkSaved();
	return true;
}

void FBlueprintEditor::Unload()
{
	History.Reset({});
	SelectedVariable.clear();
	Problems.clear();
	Checked.reset();
}

void FBlueprintEditor::SelectVariable(const std::string& Name)
{
	SelectedVariable = Name;
	Canvas.Select({});
}

void FBlueprintEditor::UpdateProblems(const FBlueprintContext& Context)
{
	if (Checked != History.Current || CheckedVersion != Gameplay.GetClassesVersion())
	{
		Checked = History.Current;
		CheckedVersion = Gameplay.GetClassesVersion();
		Problems = CheckBlueprint(*Checked, Context);
		for (FBlueprintProblem& Problem : Problems)
		{
			// Here they are sentences of their own, and not what follows the name of a file.
			if (!Problem.Message.empty() && Problem.Message.front() >= 'a' && Problem.Message.front() <= 'z')
			{
				Problem.Message.front() = static_cast<char>(Problem.Message.front() - 'a' + 'A');
			}
		}
	}
}

void FBlueprintEditor::DrawToolbar()
{
	const FBlueprintLibrary::FFile* const Parent = Gameplay.GetBlueprints().FindFile(History.Current.Parent);
	if (Parent != nullptr)
	{
		ImGui::SameLine();
		if (ImGui::Button("Open Parent"))
		{
			const std::string File = Parent->Reference;
			Open(File);
		}
	}
}

void FBlueprintEditor::DrawContent(double)
{
	const FBlueprintContext Context = MakeContext();
	UpdateProblems(Context);
	if (ImGui::BeginChild("##Class", ImVec2(ClassWidth, 0.0f)))
	{
		DrawClass(Context);
		DrawVariables();
		DrawEvents(Context);
	}
	ImGui::EndChild();
	ImGui::SameLine();
	if (ImGui::BeginChild("##Graph", ImVec2(-(DetailsWidth + ImGui::GetStyle().ItemSpacing.x), 0.0f)))
	{
		DrawGraph(Context);
	}
	ImGui::EndChild();
	ImGui::SameLine();
	if (ImGui::BeginChild("##Details"))
	{
		DrawDetails(Context);
	}
	ImGui::EndChild();
}

// ---- The class ----

void FBlueprintEditor::DrawClass(const FBlueprintContext& Context)
{
	FBlueprint& Blueprint = History.Current;
	ImGui::SeparatorText("Class");
	if (!BeginPropertyRows())
	{
		return;
	}
	ImGui::PushID("Parent");
	BeginPropertyRow("Parent", "The class that this one derives from, and has everything of");
	ChooseName("##Value",
			   Blueprint.Parent,
			   nullptr,
			   [&Context]
			   {
				   const UClass* const Own = Context.Classes->Find(Context.ClassName);
				   std::vector<std::string> Names;
				   for (const UClass* const Class : Context.Classes->GetClasses())
				   {
					   if (CanBlueprintsDeriveFrom(*Class) && (Own == nullptr || !Class->IsChildOf(Own)))
					   {
						   Names.push_back(Class->GetName());
					   }
				   }
				   return Names;
			   });
	ImGui::PopID();
	ImGui::PushID("Description");
	BeginPropertyRow("Description", "What the editor says about the class");
	EditorInputMultiLineText("##Value", Blueprint.Description);
	ImGui::PopID();
	ImGui::EndTable();
}

void FBlueprintEditor::DrawVariables()
{
	FBlueprint& Blueprint = History.Current;
	if (HeadingWithButton("Variables", "Adds a variable"))
	{
		const std::string Name = MakeBlueprintName(Blueprint, "NewVariable");
		Blueprint.Variables.push_back({Name, {}, {}, false, {}});
		SelectVariable(Name);
	}
	for (const FBlueprintVariable& Variable : Blueprint.Variables)
	{
		ImGui::PushID(Variable.Name.c_str());
		TypeDot(Variable.Type);
		if (ImGui::Selectable(Variable.Name.c_str(), SelectedVariable == Variable.Name))
		{
			SelectVariable(Variable.Name);
		}
		ImGui::SetItemTooltip("%s%s%s",
							  LexToString(Variable.Type).c_str(),
							  Variable.Description.empty() ? "" : ": ",
							  Variable.Description.c_str());
		ImGui::PopID();
	}
}

void FBlueprintEditor::DrawEvents(const FBlueprintContext& Context)
{
	FBlueprint& Blueprint = History.Current;
	if (HeadingWithButton("Events", "Adds an event of this class's own"))
	{
		FBlueprintNode Event;
		Event.Type = "CustomEvent";
		const uint32 Id = AddBlueprintNode(Blueprint, Context, std::move(Event), glm::round(Canvas.GetCenter()));
		Canvas.Select({Id});
	}
	for (const FBlueprintNode& Node : Blueprint.Nodes)
	{
		const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type);
		if (Type == nullptr || Type->Use != EBlueprintNodeUse::Event)
		{
			continue;
		}
		ImGui::PushID(static_cast<int>(Node.Id));
		if (ImGui::Selectable(GetBlueprintNodeTitle(Node).c_str(), Canvas.IsSelected(Node.Id)))
		{
			Canvas.Select({Node.Id});
			Canvas.FrameContent(/*bSelectionOnly*/ true);
		}
		ImGui::PopID();
	}
}

// ---- The graph ----

void FBlueprintEditor::DrawGraph(const FBlueprintContext& Context)
{
	FBlueprint& Blueprint = History.Current;
	const FGraphContent Content = MakeBlueprintContent(Blueprint, Context, Problems);
	const FNodeGraphCanvas::FCheckLink CheckLink = [&Blueprint, &Context](const FGraphLink& Link)
	{
		FBlueprint Changed = Blueprint;
		return ConnectBlueprintPins(Changed, Context, Link);
	};
	FGraphActions Actions;
	if (ImGui::BeginChild("##Canvas", ImVec2(0.0f, -GetGraphProblemsHeight(Problems.size()))))
	{
		Actions = Canvas.Draw("##Nodes", Content, CheckLink);
		if (Actions.Menu)
		{
			MenuEntries = MakeBlueprintMenu(Blueprint, Context, Actions.Menu->Pin);
			MenuItems.clear();
			for (const FBlueprintMenuEntry& Entry : MenuEntries)
			{
				MenuItems.push_back(Entry.Item);
			}
			Menu.Open(*Actions.Menu);
		}
		if (const std::optional<size_t> Added = Menu.Draw(MenuItems, Actions))
		{
			const FGraphMenuRequest& Request = Menu.GetRequest();
			Canvas.Select(
				{AddBlueprintNode(Blueprint, Context, MenuEntries[*Added].Node, Request.Position, Request.Pin)});
		}
	}
	ImGui::EndChild();
	ApplyActions(Context, Actions);
	DrawGraphProblems(Problems, Canvas);
	if (!Canvas.GetSelection().empty())
	{
		SelectedVariable.clear();
	}
}

void FBlueprintEditor::ApplyActions(const FBlueprintContext& Context, const FGraphActions& Actions)
{
	FBlueprint& Blueprint = History.Current;
	const std::vector<uint32> Selected = Canvas.GetSelection();
	if (Actions.Moved != glm::vec2(0.0f))
	{
		for (const uint32 Id : Selected)
		{
			Blueprint.FindNode(Id)->Position += Actions.Moved;
		}
	}
	if (Actions.Connect)
	{
		ConnectBlueprintPins(Blueprint, Context, *Actions.Connect);
	}
	if (Actions.Break)
	{
		BreakBlueprintPin(Blueprint, Context, *Actions.Break);
	}
	if (Actions.bCopy || Actions.bCut)
	{
		const std::string Text = CopyBlueprintNodes(Blueprint, Selected);
		if (!Text.empty())
		{
			ImGui::SetClipboardText(Text.c_str());
		}
	}
	std::vector<uint32> Added;
	if (Actions.bDuplicate)
	{
		Added = DuplicateBlueprintNodes(Blueprint, Selected);
	}
	if (Actions.bPaste)
	{
		const char* const Text = ImGui::GetClipboardText();
		Added = PasteBlueprintNodes(Blueprint, Text != nullptr ? Text : "", glm::round(Canvas.GetMouse()));
	}
	if (!Added.empty())
	{
		Canvas.Select(std::move(Added));
	}
	if (Actions.bDelete || Actions.bCut)
	{
		for (const uint32 Id : Selected)
		{
			RemoveBlueprintNode(Blueprint, Id);
		}
	}
}

// ---- Details ----

void FBlueprintEditor::DrawDetails(const FBlueprintContext& Context)
{
	const std::vector<FBlueprintVariable>& Variables = History.Current.Variables;
	const auto Variable =
		std::find_if(Variables.begin(),
					 Variables.end(),
					 [this](const FBlueprintVariable& Each) { return Each.Name == SelectedVariable; });
	const uint32 Node = Canvas.GetSelection().empty() ? 0 : Canvas.GetSelection().back();
	if (Variable != Variables.end())
	{
		DrawVariableDetails(Context, static_cast<size_t>(Variable - Variables.begin()));
	}
	else if (History.Current.FindNode(Node) != nullptr)
	{
		DrawNodeDetails(Context, Node);
	}
	else
	{
		DrawDefaults(Context);
	}
}

void FBlueprintEditor::DrawDefaults(const FBlueprintContext& Context)
{
	FBlueprint& Blueprint = History.Current;
	ImGui::SeparatorText("Class Defaults");
	const UClass* const Parent = Context.Classes->Find(Blueprint.Parent);
	if (Parent == nullptr || !CanBlueprintsDeriveFrom(*Parent))
	{
		ImGui::TextDisabled("The parent class cannot be used.");
		return;
	}
	DescriptionText("What objects of this class begin with, of what " + Blueprint.Parent +
					" has. A tick gives a property another value than it has there.");
	// The names of C++ are long.
	if (!BeginPropertyRows(3.5f))
	{
		return;
	}
	const UObject& Object = Parent->GetDefaultObject();
	for (const FClassProperty* const Property : Parent->GetProperties())
	{
		// Entities are a scene's.
		if (!Property->HasFlag(EClassPropertyFlags::Edit) || !Property->Get || Property->Type.Kind == EValueKind::Actor)
		{
			continue;
		}
		ImGui::PushID(Property->Name.c_str());
		BeginPropertyRow(Property->Name.c_str(), Property->Description);
		const FJson Inherited = SaveValue(ToTypedValue(Property->Get(Object)), &Assets);
		const auto Own = Blueprint.Defaults.find(Property->Name);
		bool bOwn = Own != Blueprint.Defaults.end();
		FJson Value = bOwn ? Own->second : Inherited;
		if (ImGui::Checkbox("##Own", &bOwn))
		{
			if (bOwn)
			{
				Blueprint.Defaults[Property->Name] = Inherited;
			}
			else
			{
				Blueprint.Defaults.erase(Own);
			}
		}
		ImGui::SetItemTooltip("Another value than the parent's");
		ImGui::SameLine();
		ImGui::SetNextItemWidth(-1.0f);
		ImGui::BeginDisabled(!bOwn);
		if (EditValue(Context, Property->Type, Value, Inherited) && bOwn)
		{
			Blueprint.Defaults[Property->Name] = Value;
		}
		ImGui::EndDisabled();
		ImGui::PopID();
	}
	ImGui::EndTable();
}

void FBlueprintEditor::DrawVariableDetails(const FBlueprintContext& Context, size_t Index)
{
	FBlueprint& Blueprint = History.Current;
	const auto IsNameTaken = [&Blueprint](const std::string& Name)
	{ return MakeBlueprintName(Blueprint, Name) != Name; };
	ImGui::SeparatorText("Variable");
	bool bDelete = false;
	if (BeginPropertyRows())
	{
		// Before the reference, as it changes the nodes too.
		ImGui::PushID("Name");
		BeginPropertyRow("Name", "What nodes know it by");
		std::string NewName;
		if (EditName("##Value", SelectedVariable, IsNameTaken, NewName))
		{
			RenameBlueprintVariable(Blueprint, SelectedVariable, NewName);
			SelectedVariable = NewName;
		}
		ImGui::PopID();

		FBlueprintVariable& Variable = Blueprint.Variables[Index];
		ImGui::PushID("Type");
		BeginPropertyRow("Type", "What it holds");
		bool bRetyped = EditType(Variable.Type);
		ImGui::PopID();
		ImGui::PushID("List");
		BeginPropertyRow("List", "Any number of them, which the nodes of Lists work with");
		bRetyped |= ImGui::Checkbox("##Value", &Variable.Type.bList);
		ImGui::PopID();
		if (bRetyped)
		{
			Variable.Default = nullptr;
		}

		ImGui::PushID("Default");
		BeginPropertyRow("Default", "What it begins as");
		if (Variable.Type.bList)
		{
			EditList(Context, Variable.Type, Variable.Default);
		}
		else
		{
			EditValue(Context, Variable.Type, Variable.Default, SaveValue(MakeDefaultValue(Variable.Type), &Assets));
		}
		ImGui::PopID();

		ImGui::PushID("Editable");
		BeginPropertyRow("Editable", "Entities can have other values of their own, in the Details panel");
		ImGui::BeginDisabled(Variable.Type.bList);
		ImGui::Checkbox("##Value", &Variable.bEditable);
		ImGui::EndDisabled();
		ImGui::PopID();

		ImGui::PushID("Description");
		BeginPropertyRow("Description", "What the editor says about it");
		EditorInputMultiLineText("##Value", Variable.Description);
		ImGui::PopID();
		ImGui::EndTable();
		bDelete = ImGui::Button("Delete");
	}
	if (bDelete)
	{
		Blueprint.Variables.erase(Blueprint.Variables.begin() + static_cast<std::ptrdiff_t>(Index));
		SelectedVariable.clear();
	}
}

void FBlueprintEditor::DrawNodeDetails(const FBlueprintContext& Context, uint32 Id)
{
	FBlueprint& Blueprint = History.Current;
	const FBlueprintNode& Node = *Blueprint.FindNode(Id);
	ImGui::PushID(static_cast<int>(Id));
	ImGui::SeparatorText(GetBlueprintNodeTitle(Node).c_str());
	if (const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type))
	{
		DescriptionText(Type->Tooltip);
		if (BeginPropertyRows())
		{
			DrawSettings(Context, Id);
			DrawInputs(Context, *Blueprint.FindNode(Id));
			ImGui::EndTable();
		}
		if (Node.Type == "CustomEvent")
		{
			DrawParameters(Context, Id);
		}
	}
	ImGui::PopID();
}

void FBlueprintEditor::DrawSettings(const FBlueprintContext& Context, uint32 Id)
{
	FBlueprint& Blueprint = History.Current;
	const FBlueprintNode& Node = *Blueprint.FindNode(Id);
	const auto IsNameTaken = [&Blueprint](const std::string& Name)
	{ return MakeBlueprintName(Blueprint, Name) != Name; };
	for (const FBlueprintSettingType& Setting : FindBlueprintNodeType(Node.Type)->Settings)
	{
		ImGui::PushID(Setting.Name);
		BeginPropertyRow(Setting.Name, Setting.Tooltip);
		std::string Value = GetBlueprintSetting(Node, Setting.Name);
		if (Node.Type == "CustomEvent" && std::string_view(Setting.Name) == "Name")
		{
			std::string NewName;
			if (EditName("##Value", Value, IsNameTaken, NewName))
			{
				RenameBlueprintEvent(Blueprint, Value, NewName);
			}
		}
		else if (Setting.Type == EBlueprintSetting::Text)
		{
			if (EditorInputText("##Value", Value))
			{
				SetBlueprintSetting(Blueprint, Context, Id, Setting.Name, Value);
			}
		}
		else
		{
			// A class can be left out: then it is the Blueprint's own, for most.
			const bool bCanBeNone = Setting.Type == EBlueprintSetting::Class;
			if (ChooseName("##Value",
						   Value,
						   bCanBeNone ? "This one" : nullptr,
						   [&]
						   { return ListBlueprintChoices(Blueprint, Context, Settings.Get().Input, Node, Setting); }))
			{
				SetBlueprintSetting(Blueprint, Context, Id, Setting.Name, Value);
			}
		}
		ImGui::PopID();
	}
}

void FBlueprintEditor::DrawParameters(const FBlueprintContext& Context, uint32 Id)
{
	FBlueprint& Blueprint = History.Current;
	std::vector<FBlueprintParameter>& Parameters = Blueprint.FindNode(Id)->Parameters;
	const auto IsTaken = [&Parameters](const std::string& Name)
	{
		return std::any_of(Parameters.begin(),
						   Parameters.end(),
						   [&Name](const FBlueprintParameter& Each) { return Each.Name == Name; });
	};
	bool bChanged = false;
	if (HeadingWithButton("Parameters", "Adds something that the event is given"))
	{
		std::string Name = "Value";
		for (int32 Number = 2; IsTaken(Name); ++Number)
		{
			Name = "Value" + std::to_string(Number);
		}
		Parameters.push_back({Name, EValueKind::Float});
	}
	std::optional<size_t> Removed;
	for (size_t Index = 0; Index < Parameters.size(); ++Index)
	{
		FBlueprintParameter& Parameter = Parameters[Index];
		ImGui::PushID(static_cast<int>(Index));
		const float Width = ImGui::GetContentRegionAvail().x - ImGui::GetFrameHeight() - 16.0f;
		ImGui::SetNextItemWidth(Width * 0.5f);
		std::string NewName;
		if (EditName("##Name", Parameter.Name, IsTaken, NewName))
		{
			RenameBlueprintParameter(Blueprint, Id, Index, NewName);
		}
		ImGui::SameLine(0.0f, 4.0f);
		ImGui::SetNextItemWidth(Width * 0.5f);
		bChanged |= EditType(Parameter.Type);
		ImGui::SameLine(0.0f, 4.0f);
		if (ImGui::Button("X"))
		{
			Removed = Index;
		}
		ImGui::PopID();
	}
	if (Removed)
	{
		Parameters.erase(Parameters.begin() + static_cast<std::ptrdiff_t>(*Removed));
		bChanged = true;
	}
	if (bChanged)
	{
		RemoveLostPins(Blueprint, Context, Id);
		for (const uint32 Caller : FindBlueprintCalls(Blueprint, Blueprint.FindNode(Id)->GetSetting("Name")))
		{
			RemoveLostPins(Blueprint, Context, Caller);
		}
	}
}

void FBlueprintEditor::DrawInputs(const FBlueprintContext& Context, FBlueprintNode& Node)
{
	const FBlueprint& Blueprint = History.Current;
	for (const FBlueprintPin& Pin : GetBlueprintPins(Blueprint, Node, Context).Inputs)
	{
		if (Pin.Type.Kind == EValueKind::Exec)
		{
			continue;
		}
		ImGui::PushID(Pin.Name.c_str());
		BeginPropertyRow(Pin.Name.c_str(), LexToString(Pin.Type) + (Pin.Tooltip.empty() ? "" : ": " + Pin.Tooltip));
		const auto Link = Node.Inputs.find(Pin.Name);
		const FBlueprintNode* const From = Link != Node.Inputs.end() ? Blueprint.FindNode(Link->second.Node) : nullptr;
		if (From != nullptr)
		{
			ImGui::TextDisabled("%s", GetBlueprintNodeTitle(*From).c_str());
		}
		else if (Pin.Type.bList || Pin.Type.Kind == EValueKind::Actor)
		{
			ImGui::TextDisabled(Pin.bSelf ? "Self" : "None");
		}
		else
		{
			const auto Own = Node.Values.find(Pin.Name);
			const bool bOwn = Own != Node.Values.end();
			FJson Value = bOwn ? Own->second : FJson();
			if (EditValue(Context, Pin.Type, Value, SaveValue(Pin.Default, &Assets)))
			{
				if (Value.is_null())
				{
					Node.Values.erase(Pin.Name);
				}
				else
				{
					Node.Values[Pin.Name] = Value;
				}
			}
			if (ImGui::BeginPopupContextItem("##InputMenu"))
			{
				if (ImGui::MenuItem("Use the Default", nullptr, false, bOwn))
				{
					Node.Values.erase(Pin.Name);
				}
				ImGui::EndPopup();
			}
		}
		ImGui::PopID();
	}
}

// ---- Widgets ----

bool FBlueprintEditor::EditName(const char* Label,
								const std::string& Name,
								const std::function<bool(const std::string&)>& IsTaken,
								std::string& OutName)
{
	const ImGuiID Id = ImGui::GetID(Label);
	std::string Text = NameEdit.Id == Id ? NameEdit.Text : Name;
	EditorInputText(Label, Text);
	if (ImGui::IsItemActive())
	{
		NameEdit = {Id, Text};
		return false;
	}
	const bool bDone = ImGui::IsItemDeactivatedAfterEdit();
	if (NameEdit.Id == Id)
	{
		NameEdit = {};
	}
	if (!bDone || Text == Name)
	{
		return false;
	}
	std::string Problem = CheckBlueprintName(Text);
	if (Problem.empty() && IsTaken(Text))
	{
		Problem = "there is another " + Text;
	}
	if (!Problem.empty())
	{
		PP_LOG(Editor, Warning, "%s keeps its name: %s", Name.c_str(), Problem.c_str());
		return false;
	}
	OutName = std::move(Text);
	return true;
}

bool FBlueprintEditor::ChooseName(const char* Label,
								  std::string& Name,
								  const char* NoneLabel,
								  const std::function<std::vector<std::string>()>& GetNames)
{
	bool bChanged = false;
	const char* const Preview = Name.empty() && NoneLabel != nullptr ? NoneLabel : Name.c_str();
	if (ImGui::BeginCombo(Label, Preview, ImGuiComboFlags_HeightLarge))
	{
		if (ImGui::IsWindowAppearing())
		{
			NameFilter.Clear();
			ImGui::SetKeyboardFocusHere();
		}
		NameFilter.Draw("##Filter");
		if (NoneLabel != nullptr && ImGui::Selectable(NoneLabel, Name.empty()) && !Name.empty())
		{
			Name.clear();
			bChanged = true;
		}
		for (const std::string& Choice : GetNames())
		{
			if (NameFilter.PassFilter(Choice.c_str()) && ImGui::Selectable(Choice.c_str(), Choice == Name) &&
				Choice != Name)
			{
				Name = Choice;
				bChanged = true;
			}
		}
		ImGui::EndCombo();
	}
	return bChanged;
}

bool FBlueprintEditor::EditValue(const FBlueprintContext& Context,
								 const FValueType& Type,
								 FJson& Value,
								 const FJson& Shown)
{
	const FJson& Current = Value.is_null() ? Shown : Value;
	if (Type.Kind == EValueKind::Actor)
	{
		ImGui::TextDisabled("None");
		ImGui::SetItemTooltip("Actors are in a scene: the graph finds them, or is given one");
		return false;
	}
	if (Type.Kind == EValueKind::Asset || Type.Kind == EValueKind::Class)
	{
		std::string Text = Current.is_string() ? Current.get<std::string>() : std::string();
		const auto GetClassNames = [&Context]
		{
			std::vector<std::string> Names;
			for (const UClass* const Class : Context.Classes->GetClasses())
			{
				if (!Class->IsAbstract())
				{
					Names.push_back(Class->GetName());
				}
			}
			return Names;
		};
		const bool bChanged = Type.Kind == EValueKind::Asset
								  ? Files.Edit("##Value", Text, "None", GetFileEndings(Type.Asset))
								  : ChooseName("##Value", Text, "None", GetClassNames);
		if (bChanged)
		{
			Value = Text.empty() && Type.Kind == EValueKind::Asset ? FJson() : FJson(Text);
		}
		return bChanged;
	}
	FDynamicValue Typed = MakeDefaultValue(Type);
	FJson Written = Current;
	if (Type.Kind == EValueKind::Color && Written.is_array() && Written.size() == 3)
	{
		Written.push_back(1.0f);
	}
	// What cannot be read is a problem that is shown elsewhere, and goes with the first change.
	LoadValue(Written, Typed, nullptr);
	if (!EditPlainValue(Type, Typed))
	{
		return false;
	}
	Value = SaveValue(Typed, nullptr);
	return true;
}

bool FBlueprintEditor::EditList(const FBlueprintContext& Context, const FValueType& Type, FJson& Value)
{
	FValueType Element = Type;
	Element.bList = false;
	const FJson Shown = SaveValue(MakeDefaultValue(Element), &Assets);
	const size_t Num = Value.is_array() ? Value.size() : 0;
	bool bChanged = false;
	std::optional<size_t> Removed;
	for (size_t Index = 0; Index < Num; ++Index)
	{
		ImGui::PushID(static_cast<int>(Index));
		ImGui::SetNextItemWidth(-(ImGui::GetFrameHeight() + 8.0f));
		bChanged |= EditValue(Context, Element, Value[Index], Shown);
		ImGui::SameLine(0.0f, 4.0f);
		if (ImGui::Button("X"))
		{
			Removed = Index;
		}
		ImGui::PopID();
	}
	if (Removed)
	{
		Value.erase(*Removed);
		bChanged = true;
	}
	ImGui::BeginDisabled(Element.Kind == EValueKind::Actor);
	if (ImGui::Button("Add"))
	{
		if (Num == 0)
		{
			Value = FJson::array();
		}
		Value.push_back(Shown);
		bChanged = true;
	}
	ImGui::EndDisabled();
	if (bChanged && Value.empty())
	{
		Value = nullptr;
	}
	return bChanged;
}
