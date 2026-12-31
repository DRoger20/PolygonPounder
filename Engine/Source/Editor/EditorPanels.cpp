#include "Editor/EditorPanels.h"

#include "Core/Components.h"
#include "Core/Log.h"
#include "Core/Prefab.h"
#include "Core/Skeleton.h"
#include "Core/WidgetLayout.h"
#include "Gameplay/GameTypes.h"
#include "Ui/ImGuiRenderer.h"

#include <imgui.h>
#include <imgui_internal.h>

#include <glm/gtc/epsilon.hpp>
#include <glm/gtc/quaternion.hpp>
#include <glm/gtc/type_ptr.hpp>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstring>
#include <string_view>
#include <system_error>
#include <variant>

namespace
{
// ---- Hierarchy ----

std::string GetEntityLabel(const FScene& Scene, FEntity Entity)
{
	const FNameComponent* Name = Scene.GetRegistry().FindComponent<FNameComponent>(Entity);
	return Name != nullptr && !Name->Name.empty() ? Name->Name : std::string("(unnamed)");
}

/** A change the hierarchy panel applies after drawing the tree, because changing the tree while walking it is unsafe.
 */
struct FHierarchyAction
{
	enum class EKind : uint8
	{
		Reparent,
		Create,
		Duplicate,
		Destroy,
		Instantiate,
		SavePrefab,
	};
	EKind Kind = EKind::Create;
	FEntity Entity = NullEntity;
	FEntity Target = NullEntity;
	std::string Path;
};

std::string ReadAssetPayload(const ImGuiPayload& Payload)
{
	return std::string(static_cast<const char*>(Payload.Data), static_cast<size_t>(Payload.DataSize));
}

void AcceptHierarchyDrops(FEntity Target, std::vector<FHierarchyAction>& Actions)
{
	if (!ImGui::BeginDragDropTarget())
	{
		return;
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragEntity))
	{
		FEntity Dragged;
		std::memcpy(&Dragged, Payload->Data, sizeof(Dragged));
		Actions.push_back({FHierarchyAction::EKind::Reparent, Dragged, Target, {}});
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
	{
		Actions.push_back({FHierarchyAction::EKind::Instantiate, NullEntity, Target, ReadAssetPayload(*Payload)});
	}
	ImGui::EndDragDropTarget();
}

void DrawEntityNode(FEditorSession& Session, FEntity Entity, std::vector<FHierarchyAction>& Actions)
{
	const FScene& Scene = Session.GetScene();
	const std::vector<FEntity>& Children = Scene.GetChildren(Entity);
	const std::string Label = GetEntityLabel(Scene, Entity);

	ImGuiTreeNodeFlags Flags =
		ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth;
	if (Children.empty())
	{
		Flags |= ImGuiTreeNodeFlags_Leaf;
	}
	if (Session.GetSelection() == Entity)
	{
		Flags |= ImGuiTreeNodeFlags_Selected;
	}
	ImGui::PushID(static_cast<int>(Entity.Index));
	ImGui::PushID(static_cast<int>(Entity.Generation));
	const bool bOpen = ImGui::TreeNodeEx("##Entity", Flags, "%s", Label.c_str());
	if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
	{
		Session.Select(Entity);
	}
	if (ImGui::BeginDragDropSource())
	{
		ImGui::SetDragDropPayload(EditorDragEntity, &Entity, sizeof(Entity));
		ImGui::TextUnformatted(Label.c_str());
		ImGui::EndDragDropSource();
	}
	AcceptHierarchyDrops(Entity, Actions);
	if (ImGui::BeginPopupContextItem())
	{
		Session.Select(Entity);
		if (ImGui::MenuItem("Create Child"))
		{
			Actions.push_back({FHierarchyAction::EKind::Create, NullEntity, Entity, {}});
		}
		if (ImGui::MenuItem("Duplicate"))
		{
			Actions.push_back({FHierarchyAction::EKind::Duplicate, Entity, NullEntity, {}});
		}
		if (ImGui::MenuItem("Save as Prefab...", nullptr, false, !Session.IsPlaying()))
		{
			Actions.push_back({FHierarchyAction::EKind::SavePrefab, Entity, NullEntity, {}});
		}
		if (ImGui::MenuItem("Delete"))
		{
			Actions.push_back({FHierarchyAction::EKind::Destroy, Entity, NullEntity, {}});
		}
		ImGui::EndPopup();
	}
	if (bOpen)
	{
		// A copy: an action recorded for later may not change the list, but drawing must not depend on that.
		const std::vector<FEntity> Copy = Children;
		for (FEntity Child : Copy)
		{
			DrawEntityNode(Session, Child, Actions);
		}
		ImGui::TreePop();
	}
	ImGui::PopID();
	ImGui::PopID();
}

std::filesystem::path MakeProjectPath(const FAssetManager* Assets, const std::string& Reference)
{
	const std::filesystem::path Relative(std::u8string(Reference.begin(), Reference.end()));
	return Assets != nullptr ? Assets->GetProjectRoot() / Relative : Relative;
}

/** Returns true if the selection is to be saved as a prefab (DrawOutlinerPanel). */
bool ApplyHierarchyActions(FEditorSession& Session,
						   const FAssetManager* Assets,
						   const std::vector<FHierarchyAction>& Actions)
{
	bool bSavePrefab = false;
	for (const FHierarchyAction& Action : Actions)
	{
		switch (Action.Kind)
		{
			case FHierarchyAction::EKind::Reparent:
				if (Action.Entity != Action.Target && !Session.SetParent(Action.Entity, Action.Target, true))
				{
					PP_LOG(Editor, Warning, "Cannot move an entity under its own descendant");
				}
				break;
			case FHierarchyAction::EKind::Create:
				Session.CreateEntity("Entity", Action.Target);
				break;
			case FHierarchyAction::EKind::Duplicate:
				Session.DuplicateEntity(Action.Entity);
				break;
			case FHierarchyAction::EKind::Destroy:
				Session.DestroyEntity(Action.Entity);
				break;
			case FHierarchyAction::EKind::SavePrefab:
				Session.Select(Action.Entity);
				bSavePrefab = true;
				break;
			case FHierarchyAction::EKind::Instantiate:
			{
				std::string Error;
				std::vector<std::string> Warnings;
				Session.InstantiateFile(Assets != nullptr ? Assets->GetProjectRoot() : std::filesystem::path(),
										MakeProjectPath(Assets, Action.Path),
										Action.Target,
										Error,
										Warnings);
				if (!Error.empty())
				{
					PP_LOG(Editor, Error, "Cannot instantiate '%s': %s", Action.Path.c_str(), Error.c_str());
				}
				for (const std::string& Warning : Warnings)
				{
					PP_LOG(Editor, Warning, "'%s': %s", Action.Path.c_str(), Warning.c_str());
				}
				break;
			}
		}
	}
	return bSavePrefab;
}

// ---- Log ----

ImVec4 GetLogColor(ELogVerbosity Verbosity)
{
	switch (Verbosity)
	{
		case ELogVerbosity::Fatal:
		case ELogVerbosity::Error:
			return ImVec4(1.0f, 0.4f, 0.4f, 1.0f);
		case ELogVerbosity::Warning:
			return ImVec4(1.0f, 0.8f, 0.3f, 1.0f);
		case ELogVerbosity::Verbose:
			return ImVec4(0.6f, 0.6f, 0.6f, 1.0f);
		case ELogVerbosity::Log:
			break;
	}
	return ImVec4(0.9f, 0.9f, 0.9f, 1.0f);
}

bool HasSuffix(std::string_view Text, std::string_view Suffix)
{
	return Text.size() >= Suffix.size() && Text.substr(Text.size() - Suffix.size()) == Suffix;
}

// ---- Inspector ----

int ResizeStringCallback(ImGuiInputTextCallbackData* Data)
{
	if (Data->EventFlag == ImGuiInputTextFlags_CallbackResize)
	{
		std::string* Text = static_cast<std::string*>(Data->UserData);
		Text->resize(static_cast<size_t>(Data->BufTextLen));
		Data->Buf = Text->data();
	}
	return 0;
}

/** InputText over a std::string, growing it as needed. */
bool InputString(const char* Label,
				 std::string& Text,
				 ImGuiInputTextFlags Flags = ImGuiInputTextFlags_None,
				 const char* Hint = nullptr)
{
	return ImGui::InputTextWithHint(Label,
									Hint,
									Text.data(),
									Text.capacity() + 1,
									Flags | ImGuiInputTextFlags_CallbackResize,
									&ResizeStringCallback,
									&Text);
}

/** Starts a property row: the name in the first column, the widget (full width) in the second. */
void BeginPropertyRow(const char* Name, const std::string& Description)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(Name);
	if (!Description.empty() && ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", Description.c_str());
	}
	ImGui::TableSetColumnIndex(1);
	ImGui::SetNextItemWidth(-FLT_MIN);
}

bool EditVector(float* Values, int Count, bool bColor)
{
	if (bColor)
	{
		return Count == 3 ? ImGui::ColorEdit3("##Value", Values, ImGuiColorEditFlags_Float)
						  : ImGui::ColorEdit4("##Value", Values, ImGuiColorEditFlags_Float);
	}
	return ImGui::DragScalarN("##Value", ImGuiDataType_Float, Values, Count, 0.05f);
}

bool EditRotation(glm::quat& Rotation)
{
	return EditorInputRotation("##Value", Rotation);
}

/** An entity reference: shows the entity's name, accepts an entity dropped from the hierarchy, clears from its menu. */
bool EditEntity(const FEditorSession& Session, FEntity& Entity)
{
	bool bChanged = false;
	const FScene& Scene = Session.GetScene();
	std::string Label = "None";
	if (!Entity.IsNull())
	{
		Label = Scene.GetRegistry().IsValid(Entity) ? GetEntityLabel(Scene, Entity) : std::string("(missing)");
	}
	ImGui::Button((Label + "##Value").c_str(), ImVec2(-FLT_MIN, 0.0f));
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragEntity))
		{
			std::memcpy(&Entity, Payload->Data, sizeof(Entity));
			bChanged = true;
		}
		ImGui::EndDragDropTarget();
	}
	if (ImGui::BeginPopupContextItem("##EntityMenu"))
	{
		if (ImGui::MenuItem("Clear"))
		{
			Entity = NullEntity;
			bChanged = true;
		}
		ImGui::EndPopup();
	}
	return bChanged;
}

/** Makes the next item leave room on its line for ChooseText. */
void ReserveTextChooser()
{
	ImGui::SetNextItemWidth(ImGui::CalcItemWidth() - ImGui::GetFrameHeight() - ImGui::GetStyle().ItemInnerSpacing.x);
}

/**
 * An arrow after the last item, which opens a list of texts to choose from. GetChoices is only called while the list is
 * open. Returns the one that was clicked.
 */
template <typename TGetChoices>
std::optional<std::string> ChooseText(const std::string& Current, TGetChoices&& GetChoices)
{
	std::optional<std::string> Chosen;
	ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
	if (ImGui::BeginCombo("##Choose", nullptr, ImGuiComboFlags_NoPreview | ImGuiComboFlags_PopupAlignLeft))
	{
		const std::vector<std::string> Choices = GetChoices();
		for (size_t Index = 0; Index < Choices.size(); ++Index)
		{
			// Names can repeat, such as those of bones.
			ImGui::PushID(static_cast<int>(Index));
			if (ImGui::Selectable(Choices[Index].c_str(), Choices[Index] == Current))
			{
				Chosen = Choices[Index];
			}
			ImGui::PopID();
		}
		if (Choices.empty())
		{
			ImGui::TextDisabled("None");
		}
		ImGui::EndCombo();
	}
	return Chosen;
}

/** The name of a bone of the model that an entity is attached to: typed, or chosen from the ones it has. */
bool EditBone(const FEditorSession& Session, FEntity Entity, std::string& Bone)
{
	ReserveTextChooser();
	bool bChanged = InputString("##Value", Bone);
	const auto GetBoneNames = [&Session, Entity]
	{
		const FScene& Scene = Session.GetScene();
		const FEntity Player = Scene.FindAnimationPlayer(Scene.GetParent(Entity));
		std::vector<std::string> Names;
		if (const FSkeleton* Skeleton =
				Player.IsNull()
					? nullptr
					: Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Player).Pose.Skeleton.get())
		{
			for (const FSkeletonBone& Candidate : Skeleton->GetBones())
			{
				Names.push_back(Candidate.Name);
			}
		}
		return Names;
	};
	if (std::optional<std::string> Chosen = ChooseText(Bone, GetBoneNames))
	{
		Bone = std::move(*Chosen);
		bChanged = true;
	}
	return bChanged;
}

/** The rules of a scene: the project's while it is empty, or a class that is typed or chosen from the game's. */
bool EditGameMode(IEditorScripting* Gameplay, std::string& GameMode)
{
	ReserveTextChooser();
	bool bChanged = InputString("##Value", GameMode, ImGuiInputTextFlags_None, "The project's");
	const auto GetGameModes = [Gameplay]
	{
		std::vector<std::string> Names = Gameplay != nullptr ? Gameplay->GetGameModes() : std::vector<std::string>();
		Names.insert(Names.begin(), FWorldSettingsComponent::NoGameMode);
		return Names;
	};
	if (std::optional<std::string> Chosen = ChooseText(GameMode, GetGameModes))
	{
		GameMode = std::move(*Chosen);
		bChanged = true;
	}
	return bChanged;
}

/**
 * An asset reference: its path, which can be typed (Enter loads it) or dropped from the content browser, and cleared
 * from its menu. For a part of a file, such as one of a model's animations, the others can be chosen. Without an asset
 * manager only the raw id is shown.
 */
bool EditAsset(FAssetManager* Assets, EAssetType Type, uint32& Id)
{
	if (Assets == nullptr)
	{
		ImGui::Text("%s id %u", LexToString(Type), Id);
		return false;
	}
	bool bChanged = false;
	const std::string Current = Id == InvalidAssetId ? std::string() : Assets->GetAssetPath(Type, Id);
	std::string Path = Current;
	const bool bHasParts = !Current.empty() && Assets->CanListParts(Type);
	if (bHasParts)
	{
		ReserveTextChooser();
	}
	if (InputString("##Value", Path, ImGuiInputTextFlags_EnterReturnsTrue))
	{
		const uint32 Loaded = Path.empty() ? InvalidAssetId : Assets->Load(Type, Path);
		if (Path.empty() || Loaded != InvalidAssetId)
		{
			Id = Loaded;
			bChanged = true;
		}
	}
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
		{
			const uint32 Loaded = Assets->Load(Type, ReadAssetPayload(*Payload));
			if (Loaded != InvalidAssetId)
			{
				Id = Loaded;
				bChanged = true;
			}
		}
		ImGui::EndDragDropTarget();
	}
	if (ImGui::BeginPopupContextItem("##AssetMenu"))
	{
		if (ImGui::MenuItem("Clear"))
		{
			Id = InvalidAssetId;
			bChanged = true;
		}
		ImGui::EndPopup();
	}
	if (bHasParts)
	{
		const std::optional<std::string> Chosen = ChooseText(Current, [&] { return Assets->ListParts(Type, Current); });
		const uint32 Loaded = Chosen ? Assets->Load(Type, *Chosen) : InvalidAssetId;
		if (Loaded != InvalidAssetId)
		{
			Id = Loaded;
			bChanged = true;
		}
	}
	return bChanged;
}

template <typename... TFuncs>
struct TOverloaded : TFuncs...
{
	using TFuncs::operator()...;
};

/** A script field's saved value, with the widget for the type it holds. */
bool EditDynamicValue(const FEditorSession& Session, FAssetManager* Assets, FDynamicValue& Value)
{
	return std::visit(
		TOverloaded{
			[](bool& Bool) { return ImGui::Checkbox("##Value", &Bool); },
			[](int32& Int) { return ImGui::DragScalar("##Value", ImGuiDataType_S32, &Int); },
			[](uint32& UInt) { return ImGui::DragScalar("##Value", ImGuiDataType_U32, &UInt); },
			[](float& Float) { return ImGui::DragFloat("##Value", &Float, 0.05f); },
			[](glm::vec2& Vector) { return EditVector(glm::value_ptr(Vector), 2, false); },
			[](glm::vec3& Vector) { return EditVector(glm::value_ptr(Vector), 3, false); },
			[](glm::vec4& Vector) { return EditVector(glm::value_ptr(Vector), 4, false); },
			[](glm::quat& Rotation) { return EditRotation(Rotation); },
			[](std::string& Text) { return InputString("##Value", Text); },
			[&Session](FEntity& Entity) { return EditEntity(Session, Entity); },
			[Assets](FAssetRef& Asset) { return EditAsset(Assets, Asset.Type, Asset.Id); },
		},
		Value);
}

/** The width a small button takes on a line, with the spacing before it. */
float SmallButtonWidth(const char* Label)
{
	const ImGuiStyle& Style = ImGui::GetStyle();
	return ImGui::CalcTextSize(Label).x + Style.FramePadding.x * 2.0f + Style.ItemSpacing.x;
}

/** A small button at the end of a row, with a tooltip. */
bool RowButton(const char* Label, const char* Tooltip)
{
	ImGui::SameLine();
	const bool bClicked = ImGui::SmallButton(Label);
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", Tooltip);
	}
	return bClicked;
}

/**
 * The scripts of an entity, or its C++ classes (bNative): each class name and its fields, plus buttons to add and
 * remove them. If Scripting knows the classes, every field of the class shows, with its saved value or (dimmed) the
 * class's own; editing a field saves a value for it, and R removes a saved value again. Without, only the saved values
 * show.
 */
bool EditScripts(const FEditorSession& Session,
				 FAssetManager* Assets,
				 IEditorScripting* Scripting,
				 bool bNative,
				 std::vector<FScriptEntry>& Scripts)
{
	bool bChanged = false;
	std::optional<size_t> Removed;
	for (size_t Index = 0; Index < Scripts.size(); ++Index)
	{
		FScriptEntry& Entry = Scripts[Index];
		ImGui::PushID(static_cast<int>(Index));
		const float Buttons = SmallButtonWidth("X") + (Scripting != nullptr ? SmallButtonWidth("...") : 0.0f);
		ImGui::SetNextItemWidth(-Buttons);
		bChanged |= InputString("##Class", Entry.ClassName);
		// Not while the name is being typed: every partial name would be looked up (and reported unknown).
		const bool bTypingName = ImGui::IsItemActive();
		if (Scripting != nullptr && RowButton("...", bNative ? "Choose a C++ class" : "Choose a script class"))
		{
			ImGui::OpenPopup("##Classes");
		}
		if (Scripting != nullptr && ImGui::BeginPopup("##Classes"))
		{
			bChanged |= DrawScriptClassPicker(*Scripting, Entry.ClassName);
			ImGui::EndPopup();
		}
		if (RowButton("X", bNative ? "Remove this class" : "Remove this script"))
		{
			Removed = Index;
		}
		const std::vector<FScriptField>* Described = nullptr;
		if (Scripting != nullptr && !bTypingName && !Entry.ClassName.empty())
		{
			Described = Scripting->DescribeScript(Entry.ClassName);
			if (Described == nullptr)
			{
				ImGui::TextDisabled("No %s class has this name (yet)", bNative ? "C++" : "script");
			}
		}
		const std::vector<FScriptFieldRow> Rows = GetScriptFieldRows(Entry, Described);
		if (!Rows.empty() && ImGui::BeginTable("##Fields", 2, ImGuiTableFlags_SizingStretchProp))
		{
			std::optional<std::string> Reset;
			for (const FScriptFieldRow& Row : Rows)
			{
				ImGui::PushID(Row.Name.c_str());
				ImGui::TableNextRow();
				ImGui::TableSetColumnIndex(0);
				ImGui::AlignTextToFramePadding();
				if (Row.State == FScriptFieldRow::EState::Default)
				{
					ImGui::TextDisabled("%s", Row.Name.c_str());
				}
				else
				{
					ImGui::TextUnformatted(Row.Name.c_str());
				}
				if (Row.State == FScriptFieldRow::EState::Stale && ImGui::IsItemHovered())
				{
					ImGui::SetTooltip("The class has no field of this name and type: new instances skip this value");
				}
				ImGui::TableSetColumnIndex(1);
				const bool bHasButton = Row.State != FScriptFieldRow::EState::Default;
				ImGui::SetNextItemWidth(bHasButton ? -ImGui::GetFrameHeightWithSpacing() : -FLT_MIN);
				FDynamicValue Value = Row.Value;
				if (EditDynamicValue(Session, Assets, Value))
				{
					SetScriptFieldValue(Entry, Row.Name, Value);
					bChanged = true;
				}
				if (bHasButton &&
					RowButton(Row.State == FScriptFieldRow::EState::Stale ? "X" : "R",
							  Row.State == FScriptFieldRow::EState::Stale ? "Remove this value"
																		  : "Reset to the class's own value"))
				{
					Reset = Row.Name;
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
			if (Reset)
			{
				bChanged |= ResetScriptField(Entry, *Reset);
			}
		}
		ImGui::PopID();
	}
	if (Removed)
	{
		Scripts.erase(Scripts.begin() + static_cast<std::ptrdiff_t>(*Removed));
		bChanged = true;
	}
	if (ImGui::Button(bNative ? "Add Class" : "Add Script"))
	{
		Scripts.emplace_back();
		bChanged = true;
	}
	return bChanged;
}

bool EditEnum(const FPropertyInfo& Property, void* Component)
{
	const int64 Current = Property.GetEnumValue(Component);
	const FEnumEntry* CurrentEntry = Property.Enum->FindByValue(Current);
	bool bChanged = false;
	if (ImGui::BeginCombo("##Value", CurrentEntry != nullptr ? CurrentEntry->Name.c_str() : "?"))
	{
		for (const FEnumEntry& Entry : Property.Enum->Entries)
		{
			if (ImGui::Selectable(Entry.Name.c_str(), Entry.Value == Current) && Entry.Value != Current)
			{
				Property.SetEnumValue(Component, Entry.Value);
				bChanged = true;
			}
		}
		ImGui::EndCombo();
	}
	return bChanged;
}

bool EditProperty(const FEditorSession& Session,
				  FEntity Entity,
				  FAssetManager* Assets,
				  IEditorScripting* Scripting,
				  IEditorScripting* Gameplay,
				  const FPropertyInfo& Property,
				  void* Component)
{
	const bool bColor = Property.HasFlag(EPropertyFlags::Color);
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			return ImGui::Checkbox("##Value", &Property.GetRef<bool>(Component));
		case EPropertyType::Int32:
			return ImGui::DragScalar("##Value", ImGuiDataType_S32, &Property.GetRef<int32>(Component));
		case EPropertyType::UInt32:
			if (Property.HasFlag(EPropertyFlags::Bits))
			{
				return EditorInputBits("##Value", Property.GetRef<uint32>(Component));
			}
			return ImGui::DragScalar("##Value", ImGuiDataType_U32, &Property.GetRef<uint32>(Component));
		case EPropertyType::Float:
			return ImGui::DragFloat("##Value", &Property.GetRef<float>(Component), 0.05f);
		case EPropertyType::Vec2:
			return EditVector(glm::value_ptr(Property.GetRef<glm::vec2>(Component)), 2, false);
		case EPropertyType::Vec3:
			return EditVector(glm::value_ptr(Property.GetRef<glm::vec3>(Component)), 3, bColor);
		case EPropertyType::Vec4:
			return EditVector(glm::value_ptr(Property.GetRef<glm::vec4>(Component)), 4, bColor);
		case EPropertyType::Quat:
			return EditRotation(Property.GetRef<glm::quat>(Component));
		case EPropertyType::String:
			if (Property.HasFlag(EPropertyFlags::MultiLine))
			{
				return EditorInputMultiLineText("##Value", Property.GetRef<std::string>(Component));
			}
			if (Property.HasFlag(EPropertyFlags::Bone))
			{
				return EditBone(Session, Entity, Property.GetRef<std::string>(Component));
			}
			if (Property.HasFlag(EPropertyFlags::GameMode))
			{
				return EditGameMode(Gameplay, Property.GetRef<std::string>(Component));
			}
			return InputString("##Value", Property.GetRef<std::string>(Component));
		case EPropertyType::Enum:
			return EditEnum(Property, Component);
		case EPropertyType::Entity:
			return EditEntity(Session, Property.GetRef<FEntity>(Component));
		case EPropertyType::Asset:
			return EditAsset(Assets, Property.AssetType, Property.GetRef<uint32>(Component));
		case EPropertyType::Scripts:
		{
			const bool bNative = Property.HasFlag(EPropertyFlags::Native);
			return EditScripts(Session,
							   Assets,
							   bNative ? Gameplay : Scripting,
							   bNative,
							   *static_cast<std::vector<FScriptEntry>*>(Property.Access(Component)));
		}
	}
	return false;
}
} // namespace

bool EditorInputText(const char* Label, std::string& Text, ImGuiInputTextFlags Flags, const char* Hint)
{
	return InputString(Label, Text, Flags, Hint);
}

bool EditorInputMultiLineText(const char* Label, std::string& Text)
{
	constexpr std::ptrdiff_t MinLines = 2;
	constexpr std::ptrdiff_t MaxLines = 6;
	const std::ptrdiff_t NumLines = std::clamp(std::count(Text.begin(), Text.end(), '\n') + 1, MinLines, MaxLines);
	const float Height =
		static_cast<float>(NumLines) * ImGui::GetTextLineHeight() + 2.0f * ImGui::GetStyle().FramePadding.y;
	return ImGui::InputTextMultiline(Label,
									 Text.data(),
									 Text.capacity() + 1,
									 ImVec2(0.0f, Height),
									 ImGuiInputTextFlags_CallbackResize,
									 &ResizeStringCallback,
									 &Text);
}

bool EditorInputRotation(const char* Label, glm::quat& Rotation)
{
	ImGui::PushID(Label);
	// The angles last set here and the rotation they made, kept with the widget: x, y, z, w, pitch, yaw, roll.
	ImGuiStorage& Storage = *ImGui::GetStateStorage();
	std::array<ImGuiID, 7> Keys;
	std::array<float, 7> Kept;
	for (int32 Index = 0; Index < 7; ++Index)
	{
		Keys[static_cast<size_t>(Index)] = ImGui::GetID(Index);
		Kept[static_cast<size_t>(Index)] = Storage.GetFloat(Keys[static_cast<size_t>(Index)], 0.0f);
	}
	const ImGuiID HasKept = ImGui::GetID("##Kept");
	const glm::vec4 Current(Rotation.x, Rotation.y, Rotation.z, Rotation.w);
	const bool bKept = Storage.GetBool(HasKept) &&
					   glm::all(glm::epsilonEqual(Current, glm::vec4(Kept[0], Kept[1], Kept[2], Kept[3]), 1e-6f));
	const FRotator Angles = bKept ? FRotator(Kept[4], Kept[5], Kept[6]) : FRotator(Rotation);
	float Values[3] = {Angles.Pitch, Angles.Yaw, Angles.Roll};

	// Three fields, under the X, Y and Z of a vector above them.
	constexpr std::array<const char*, 3> Ids = {"##Pitch", "##Yaw", "##Roll"};
	constexpr std::array<const char*, 3> Tooltips = {
		"Pitch: degrees around X; positive looks up",
		"Yaw: degrees around Y; positive turns left",
		"Roll: degrees around Z; positive tilts to the left",
	};
	bool bChanged = false;
	ImGui::BeginGroup();
	ImGui::PushMultiItemsWidths(3, ImGui::CalcItemWidth());
	for (size_t Index = 0; Index < 3; ++Index)
	{
		if (Index > 0)
		{
			ImGui::SameLine(0.0f, ImGui::GetStyle().ItemInnerSpacing.x);
		}
		bChanged |= ImGui::DragFloat(Ids[Index], &Values[Index], 0.5f, 0.0f, 0.0f, "%.1f\xC2\xB0");
		ImGui::SetItemTooltip("%s", Tooltips[Index]);
		ImGui::PopItemWidth();
	}
	ImGui::EndGroup();

	if (bChanged)
	{
		Rotation = glm::normalize(FRotator(Values[0], Values[1], Values[2]).Quaternion());
		const std::array<float, 7> Store = {
			Rotation.x, Rotation.y, Rotation.z, Rotation.w, Values[0], Values[1], Values[2]};
		for (size_t Index = 0; Index < Store.size(); ++Index)
		{
			Storage.SetFloat(Keys[Index], Store[Index]);
		}
		Storage.SetBool(HasKept, true);
	}
	ImGui::PopID();
	return bChanged;
}

bool EditorInputBits(const char* Label, uint32& Bits)
{
	constexpr uint32 AllBits = 0xFFFFFFFFu;
	std::string Preview;
	if (Bits == AllBits)
	{
		Preview = "All";
	}
	else
	{
		for (uint32 Bit = 0; Bit < 32; ++Bit)
		{
			if ((Bits & (1u << Bit)) != 0)
			{
				Preview += (Preview.empty() ? "" : ", ") + std::to_string(Bit);
			}
		}
	}
	if (!ImGui::BeginCombo(Label, Preview.empty() ? "None" : Preview.c_str(), ImGuiComboFlags_HeightLargest))
	{
		return false;
	}
	const uint32 Before = Bits;
	if (ImGui::Button("All"))
	{
		Bits = AllBits;
	}
	ImGui::SameLine();
	if (ImGui::Button("None"))
	{
		Bits = 0;
	}
	constexpr uint32 NumColumns = 4;
	if (ImGui::BeginTable("##Bits", static_cast<int>(NumColumns)))
	{
		for (uint32 Bit = 0; Bit < 32; ++Bit)
		{
			ImGui::TableNextColumn();
			ImGui::CheckboxFlags(std::to_string(Bit).c_str(), &Bits, 1u << Bit);
		}
		ImGui::EndTable();
	}
	ImGui::EndCombo();
	return Bits != Before;
}

bool DrawOutlinerPanel(FEditorSession& Session, const FAssetManager* Assets)
{
	if (!ImGui::Begin(OutlinerPanelName))
	{
		ImGui::End();
		return false;
	}
	std::vector<FHierarchyAction> Actions;
	if (ImGui::Button("+ Entity"))
	{
		Actions.push_back({FHierarchyAction::EKind::Create, NullEntity, NullEntity, {}});
	}
	ImGui::Separator();

	// Roots in creation order, the order scene files use.
	std::vector<FEntity> Roots;
	Session.GetScene().GetRegistry().ForEach<FHierarchyComponent>(
		[&Roots](FEntity Entity, const FHierarchyComponent& Hierarchy)
		{
			if (Hierarchy.Parent.IsNull())
			{
				Roots.push_back(Entity);
			}
		});
	std::sort(Roots.begin(), Roots.end(), [](FEntity A, FEntity B) { return A.Index < B.Index; });
	for (FEntity Root : Roots)
	{
		DrawEntityNode(Session, Root, Actions);
	}

	// The space below the tree: drop here to make an entity a root, right click to create one.
	const ImVec2 Free = ImGui::GetContentRegionAvail();
	ImGui::InvisibleButton("##HierarchyBackground", ImVec2(std::max(Free.x, 1.0f), std::max(Free.y, 32.0f)));
	if (ImGui::IsItemClicked())
	{
		Session.Select(NullEntity);
	}
	AcceptHierarchyDrops(NullEntity, Actions);
	if (ImGui::BeginPopupContextItem("##HierarchyBackgroundMenu"))
	{
		if (ImGui::MenuItem("Create Entity"))
		{
			Actions.push_back({FHierarchyAction::EKind::Create, NullEntity, NullEntity, {}});
		}
		ImGui::EndPopup();
	}
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Delete) &&
		!Session.GetSelection().IsNull())
	{
		Actions.push_back({FHierarchyAction::EKind::Destroy, Session.GetSelection(), NullEntity, {}});
	}
	ImGui::End();
	return ApplyHierarchyActions(Session, Assets, Actions);
}

bool DrawScriptClassPicker(IEditorScripting& Scripting, std::string& ClassName)
{
	static ImGuiTextFilter Filter;
	if (ImGui::IsWindowAppearing())
	{
		Filter.Clear();
		ImGui::SetKeyboardFocusHere();
	}
	ImGui::SetNextItemWidth(240.0f);
	Filter.Draw("##Filter");
	const std::vector<std::string>& Classes = Scripting.GetScriptClasses();
	if (Classes.empty())
	{
		ImGui::TextDisabled("No classes are loaded");
	}
	bool bPicked = false;
	for (const std::string& Class : Classes)
	{
		if (Filter.PassFilter(Class.c_str()) && ImGui::Selectable(Class.c_str(), Class == ClassName))
		{
			bPicked = Class != ClassName;
			ClassName = Class;
			ImGui::CloseCurrentPopup();
		}
	}
	return bPicked;
}

std::vector<FScriptFieldRow> GetScriptFieldRows(const FScriptEntry& Entry, const std::vector<FScriptField>* Described)
{
	std::vector<FScriptFieldRow> Rows;
	const auto FindSaved = [&Entry](const std::string& Name) -> const FScriptField*
	{
		const auto Found = std::find_if(Entry.Fields.begin(),
										Entry.Fields.end(),
										[&Name](const FScriptField& Field) { return Field.Name == Name; });
		return Found != Entry.Fields.end() ? &*Found : nullptr;
	};
	if (Described == nullptr)
	{
		for (const FScriptField& Field : Entry.Fields)
		{
			Rows.push_back({Field.Name, Field.Value, FScriptFieldRow::EState::Saved});
		}
		return Rows;
	}
	for (const FScriptField& Field : *Described)
	{
		const FScriptField* Saved = FindSaved(Field.Name);
		if (Saved != nullptr && Saved->Value.index() == Field.Value.index())
		{
			Rows.push_back({Field.Name, Saved->Value, FScriptFieldRow::EState::Saved});
		}
		else
		{
			Rows.push_back({Field.Name, Field.Value, FScriptFieldRow::EState::Default});
		}
	}
	for (const FScriptField& Saved : Entry.Fields)
	{
		const auto Match =
			std::find_if(Described->begin(),
						 Described->end(),
						 [&Saved](const FScriptField& Field)
						 { return Field.Name == Saved.Name && Field.Value.index() == Saved.Value.index(); });
		if (Match == Described->end())
		{
			Rows.push_back({Saved.Name, Saved.Value, FScriptFieldRow::EState::Stale});
		}
	}
	return Rows;
}

void SetScriptFieldValue(FScriptEntry& Entry, const std::string& Name, const FDynamicValue& Value)
{
	for (FScriptField& Field : Entry.Fields)
	{
		if (Field.Name == Name)
		{
			Field.Value = Value;
			return;
		}
	}
	Entry.Fields.push_back({Name, Value});
}

bool ResetScriptField(FScriptEntry& Entry, std::string_view Name)
{
	return std::erase_if(Entry.Fields, [Name](const FScriptField& Field) { return Field.Name == Name; }) > 0;
}

void DrawDetailsPanel(FEditorSession& Session,
					  FAssetManager* Assets,
					  IEditorScripting* Scripting,
					  IEditorScripting* Gameplay)
{
	if (!ImGui::Begin(DetailsPanelName))
	{
		ImGui::End();
		return;
	}
	const FEntity Entity = Session.GetSelection();
	if (Entity.IsNull())
	{
		ImGui::TextDisabled("Nothing selected");
		ImGui::End();
		return;
	}
	FRegistry& Registry = Session.GetScene().GetRegistry();
	const FNameComponent* NameComponent = Registry.FindComponent<FNameComponent>(Entity);
	std::string Name = NameComponent != nullptr ? NameComponent->Name : std::string();
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (InputString("##Name", Name))
	{
		Session.RenameEntity(Entity, std::move(Name));
	}

	const FComponentTypeInfo* ToRemove = nullptr;
	for (const std::unique_ptr<FComponentTypeInfo>& Type : Session.GetTypes().GetComponentTypes())
	{
		void* Component = Type->Find(Registry, Entity);
		if (Component == nullptr)
		{
			continue;
		}
		ImGui::PushID(Type->Name.c_str());
		const bool bOpen = ImGui::CollapsingHeader(Type->Name.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
		if (!Type->Description.empty() && ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", Type->Description.c_str());
		}
		if (Type->ComponentTypeId != GetComponentTypeId<FTransformComponent>() && ImGui::BeginPopupContextItem())
		{
			if (ImGui::MenuItem("Remove Component"))
			{
				ToRemove = Type.get();
			}
			ImGui::EndPopup();
		}
		// Script lists hold tables of their own and get the panel's whole width, after the other properties.
		const auto IsScripts = [](const FPropertyInfo& Property) { return Property.Type == EPropertyType::Scripts; };
		const auto EditOne = [&](const FPropertyInfo& Property)
		{
			// Runtime state is shown for reference; the system that owns it would overwrite an edit.
			const bool bReadOnly = Property.HasFlag(EPropertyFlags::Transient);
			ImGui::BeginDisabled(bReadOnly);
			if (EditProperty(Session, Entity, Assets, Scripting, Gameplay, Property, Component) && !bReadOnly)
			{
				Session.MarkModified("Edit " + Type->Name);
			}
			ImGui::EndDisabled();
		};
		const bool bHasPlain = !std::all_of(Type->Properties.begin(), Type->Properties.end(), IsScripts);
		if (bOpen && bHasPlain && ImGui::BeginTable("##Properties", 2, ImGuiTableFlags_SizingStretchProp))
		{
			ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthFixed, 110.0f);
			ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch);
			for (const FPropertyInfo& Property : Type->Properties)
			{
				if (IsScripts(Property))
				{
					continue;
				}
				ImGui::PushID(Property.Name.c_str());
				BeginPropertyRow(Property.Name.c_str(), Property.Description);
				EditOne(Property);
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		for (const FPropertyInfo& Property : Type->Properties)
		{
			if (bOpen && IsScripts(Property))
			{
				ImGui::PushID(Property.Name.c_str());
				EditOne(Property);
				ImGui::PopID();
			}
		}
		ImGui::PopID();
	}
	if (ToRemove != nullptr)
	{
		Session.RemoveComponent(Entity, *ToRemove);
	}

	ImGui::Separator();
	if (ImGui::Button("Add Component", ImVec2(-FLT_MIN, 0.0f)))
	{
		ImGui::OpenPopup("##AddComponent");
	}
	if (ImGui::BeginPopup("##AddComponent"))
	{
		for (const std::unique_ptr<FComponentTypeInfo>& Type : Session.GetTypes().GetComponentTypes())
		{
			if (!Type->Has(Registry, Entity) && ImGui::MenuItem(Type->Name.c_str()))
			{
				Session.AddComponent(Entity, *Type);
			}
		}
		ImGui::EndPopup();
	}
	ImGui::End();
}

void DrawOutputLogPanel(FEditorLog& Log)
{
	if (!ImGui::Begin(OutputLogPanelName))
	{
		ImGui::End();
		return;
	}
	static ImGuiTextFilter Filter;
	if (ImGui::Button("Clear"))
	{
		Log.Clear();
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(200.0f);
	Filter.Draw("Filter");
	ImGui::Separator();
	if (ImGui::BeginChild("##LogLines", ImVec2(0.0f, 0.0f), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar))
	{
		const bool bAtBottom = ImGui::GetScrollY() >= ImGui::GetScrollMaxY();
		Log.ForEach(
			[](const FEditorLogLine& Line)
			{
				if (!Filter.PassFilter(Line.Message.c_str()) && !Filter.PassFilter(Line.Category.c_str()))
				{
					return;
				}
				ImGui::PushStyleColor(ImGuiCol_Text, GetLogColor(Line.Verbosity));
				ImGui::Text("[%s] %s: %s", LexToString(Line.Verbosity), Line.Category.c_str(), Line.Message.c_str());
				ImGui::PopStyleColor();
			});
		// Follow new lines while the view is at the bottom, so scrolling up to read stays put.
		if (bAtBottom)
		{
			ImGui::SetScrollHereY(1.0f);
		}
	}
	ImGui::EndChild();
	ImGui::End();
}

// ---- Content browser ----

FContentBrowser::FContentBrowser(std::filesystem::path InRoot) : Root(std::move(InRoot))
{
	Refresh();
}

bool FContentBrowser::OpenFolder(const std::string& RelativeFolder)
{
	std::string Normalized;
	if (!RelativeFolder.empty())
	{
		const std::optional<std::string> Reference = FAssetManager::NormalizeReference(RelativeFolder);
		if (!Reference)
		{
			return false;
		}
		Normalized = *Reference;
	}
	std::error_code Error;
	const std::filesystem::path Path =
		Root / std::filesystem::path(std::u8string(Normalized.begin(), Normalized.end()));
	if (!std::filesystem::is_directory(Path, Error))
	{
		return false;
	}
	Folder = std::move(Normalized);
	Refresh();
	return true;
}

void FContentBrowser::Refresh()
{
	Entries.clear();
	std::error_code Error;
	const std::filesystem::path Path = Root / std::filesystem::path(std::u8string(Folder.begin(), Folder.end()));
	for (std::filesystem::directory_iterator It(Path, Error), End; !Error && It != End; It.increment(Error))
	{
		const std::u8string Name = It->path().filename().u8string();
		std::error_code TypeError;
		Entries.push_back({std::string(Name.begin(), Name.end()), It->is_directory(TypeError)});
	}
	std::sort(Entries.begin(),
			  Entries.end(),
			  [](const FEntry& A, const FEntry& B) { return A.bFolder != B.bFolder ? A.bFolder : A.Name < B.Name; });
}

std::optional<std::filesystem::path> FContentBrowser::Draw()
{
	std::optional<std::filesystem::path> SceneToOpen;
	if (!ImGui::Begin(ContentBrowserPanelName))
	{
		ImGui::End();
		return SceneToOpen;
	}
	if (!Folder.empty())
	{
		if (ImGui::Button("Up"))
		{
			const size_t Slash = Folder.rfind('/');
			OpenFolder(Slash == std::string::npos ? std::string() : Folder.substr(0, Slash));
		}
		ImGui::SameLine();
	}
	if (ImGui::Button("Refresh"))
	{
		Refresh();
	}
	ImGui::SameLine();
	ImGui::TextUnformatted(Folder.empty() ? "(project)" : Folder.c_str());
	ImGui::Separator();

	std::string FolderToOpen;
	bool bOpenFolder = false;
	for (const FEntry& Entry : Entries)
	{
		const std::string Path = Folder.empty() ? Entry.Name : Folder + "/" + Entry.Name;
		const std::string Label = (Entry.bFolder ? "[" + Entry.Name + "]" : Entry.Name) + "##" + Path;
		if (ImGui::Selectable(Label.c_str(), false, ImGuiSelectableFlags_AllowDoubleClick))
		{
			if (Entry.bFolder)
			{
				FolderToOpen = Path;
				bOpenFolder = true;
			}
			else if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && HasSuffix(Entry.Name, ".scene.json"))
			{
				SceneToOpen = Root / std::filesystem::path(std::u8string(Path.begin(), Path.end()));
			}
		}
		if (!Entry.bFolder && ImGui::BeginDragDropSource())
		{
			ImGui::SetDragDropPayload(EditorDragAsset, Path.data(), Path.size());
			ImGui::TextUnformatted(Path.c_str());
			ImGui::EndDragDropSource();
		}
	}
	ImGui::End();
	if (bOpenFolder)
	{
		OpenFolder(FolderToOpen);
	}
	return SceneToOpen;
}

// ---- Viewport ----

namespace
{
/** A toolbar button drawn pressed while its mode is on. Returns true when clicked. */
bool ToolbarButton(const char* Label, const char* Tooltip, bool bActive)
{
	if (bActive)
	{
		ImGui::PushStyleColor(ImGuiCol_Button, ImGui::GetStyleColorVec4(ImGuiCol_ButtonActive));
	}
	const bool bClicked = ImGui::Button(Label);
	if (bActive)
	{
		ImGui::PopStyleColor();
	}
	if (ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", Tooltip);
	}
	return bClicked;
}

/** An entity and all of its descendants (none if it is null). */
std::vector<FEntity> CollectSubtree(const FScene& Scene, FEntity Root)
{
	std::vector<FEntity> Entities;
	if (Root.IsNull())
	{
		return Entities;
	}
	Entities.push_back(Root);
	for (size_t Index = 0; Index < Entities.size(); ++Index)
	{
		const std::vector<FEntity>& Children = Scene.GetChildren(Entities[Index]);
		Entities.insert(Entities.end(), Children.begin(), Children.end());
	}
	return Entities;
}
} // namespace

void FViewportPanel::AcceptDrops(FEditorSession& Session, const FAssetManager* Assets, const glm::vec2& Origin)
{
	if (!ImGui::BeginDragDropTargetCustom(ImRect(Origin.x, Origin.y, Origin.x + ImageSize.x, Origin.y + ImageSize.y),
										  ImGui::GetID("##SceneDrop")))
	{
		return;
	}
	const ImVec2 Mouse = ImGui::GetMousePos();
	const FPlacementOffset Place = GetPlacement(glm::vec2(Mouse.x - Origin.x, Mouse.y - Origin.y));
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragPlaceActor))
	{
		const std::string_view Text(static_cast<const char*>(Payload->Data), static_cast<size_t>(Payload->DataSize));
		if (const std::optional<FJson> Document = ParseJson(Text))
		{
			PlaceDocumentAndLog(Session, *Document, Place, "the dropped actor");
		}
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
	{
		const std::string Path = ReadAssetPayload(*Payload);
		FPrefabDocumentResult Loaded = LoadPrefabDocument(
			Assets != nullptr ? Assets->GetProjectRoot() : std::filesystem::path(), MakeProjectPath(Assets, Path));
		for (const std::string& Warning : Loaded.Warnings)
		{
			PP_LOG(Editor, Warning, "'%s': %s", Path.c_str(), Warning.c_str());
		}
		if (Loaded.Document)
		{
			// A prefab's widgets are laid out already.
			PlaceDocumentAndLog(Session, *Loaded.Document, FPlacementOffset{Place.World, {}}, "'" + Path + "'");
		}
		else
		{
			PP_LOG(Editor, Error, "Cannot place '%s': %s", Path.c_str(), Loaded.Error.c_str());
		}
	}
	ImGui::EndDragDropTarget();
}

FPlacementOffset FViewportPanel::GetPlacement(const glm::vec2& Pixel) const
{
	const glm::vec2 Size = glm::max(ImageSize, glm::vec2(1.0f));
	const glm::vec2 Ndc(Pixel.x / Size.x * 2.0f - 1.0f, 1.0f - Pixel.y / Size.y * 2.0f);
	return {Camera.GetGroundPoint(Ndc, Size.x / Size.y), (Pixel - Size * 0.5f) / GetWidgetScale(Size)};
}

std::vector<glm::vec3> MakeNavMeshOverlay(const INavigationSystem& Navigation)
{
	// It is made of small steps, so the ground may be a little above it in places.
	constexpr float Lift = 0.1f;
	std::vector<glm::vec3> Triangles = Navigation.GetSurface();
	for (glm::vec3& Corner : Triangles)
	{
		Corner.y += Lift;
	}
	return Triangles;
}

void FViewportPanel::ShowNavMesh(const FScene& Scene, INavigationSystem& Navigation, FRenderView& View)
{
	Navigation.Update(Scene, static_cast<double>(ImGui::GetIO().DeltaTime));
	if (NavMeshBuild != Navigation.GetBuildCount())
	{
		NavMeshBuild = Navigation.GetBuildCount();
		NavMeshOverlay = MakeNavMeshOverlay(Navigation);
	}
	View.Overlay = NavMeshOverlay;
	if (Navigation.HasNavMesh())
	{
		return;
	}
	bool bHasBounds = false;
	Scene.GetRegistry().ForEach<FNavMeshBoundsComponent>([&bHasBounds](FEntity, const FNavMeshBoundsComponent&)
														 { bHasBounds = true; });
	const char* Message = bHasBounds
							  ? "No nav mesh: no solid ground to walk on in the Nav Mesh Bounds Volume"
							  : "No nav mesh: put a Nav Mesh Bounds Volume (Place Actors, Volumes) around the ground";
	const ImVec2 TextSize = ImGui::CalcTextSize(Message);
	ImGui::GetWindowDrawList()->AddText(
		ImVec2(ImageOrigin.x + (ImageSize.x - TextSize.x) * 0.5f, ImageOrigin.y + ImageSize.y - TextSize.y * 2.0f),
		ImGui::GetColorU32(ImGuiCol_Text),
		Message);
}

void FViewportPanel::ShowEntityVisuals(const FScene& Scene, FEntity Selected, FRenderer& Renderer, FRenderView& View)
{
	for (size_t Index = 0; Index < NumEntityIcons; ++Index)
	{
		if (IconTextures[Index] == InvalidTextureId)
		{
			IconTextures[Index] = Renderer.CreateTexture(MakeEntityIcon(static_cast<EEntityIcon>(Index)));
		}
	}
	View.Icons = GetEntityIcons(Scene, IconTextures);

	const std::vector<FWorldLine> Lines = GetEntityShape(Scene, Selected);
	const glm::mat4 ViewProjection = View.GetViewProjectionMatrix(ImageSize.x / ImageSize.y);
	ImDrawList& DrawList = *ImGui::GetWindowDrawList();
	DrawList.PushClipRect(
		ImVec2(ImageOrigin.x, ImageOrigin.y), ImVec2(ImageOrigin.x + ImageSize.x, ImageOrigin.y + ImageSize.y), true);
	for (const FWorldLine& Line : Lines)
	{
		if (const std::optional<std::array<glm::vec2, 2>> Pixels = ProjectLine(Line, ViewProjection, ImageSize))
		{
			const glm::vec2 From = ImageOrigin + (*Pixels)[0];
			const glm::vec2 To = ImageOrigin + (*Pixels)[1];
			DrawList.AddLine(ImVec2(From.x, From.y),
							 ImVec2(To.x, To.y),
							 Line.bFaint ? IM_COL32(190, 225, 255, 90) : IM_COL32(190, 225, 255, 210),
							 1.5f);
		}
	}
	DrawList.PopClipRect();
}

void FViewportPanel::Draw(FEditorSession& Session,
						  FRenderer& Renderer,
						  FRenderDevice& Device,
						  const FAssetManager* Assets,
						  INavigationSystem* Navigation)
{
	Gizmo.BeginFrame();
	bSceneClicked = false;
	if (bFocusRequested)
	{
		ImGui::SetNextWindowFocus();
		bFocusRequested = false;
	}
	ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
	const ImGuiWindowFlags Flags = ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse |
								   (bGameHasKeys ? ImGuiWindowFlags_NoNavInputs : ImGuiWindowFlags_None);
	const bool bVisible = ImGui::Begin(ViewportPanelName, nullptr, Flags);
	ImGui::PopStyleVar();
	if (!bVisible)
	{
		DragMode = EDragMode::None;
		ImGui::End();
		return;
	}
	const ImVec2 Available = ImGui::GetContentRegionAvail();
	const uint32 Width = static_cast<uint32>(std::max(Available.x, 1.0f));
	const uint32 Height = static_cast<uint32>(std::max(Available.y, 1.0f));
	if (!SceneTexture || SceneTexture->getDesc().width != Width || SceneTexture->getDesc().height != Height)
	{
		// An sRGB frame needs an sRGB scene texture: sampling decodes it, and the frame encodes the result again.
		const bool bSrgb = TargetFormat == nvrhi::Format::SRGBA8_UNORM || TargetFormat == nvrhi::Format::SBGRA8_UNORM;
		SceneTexture = Device.CreateRenderTarget(
			Width, Height, bSrgb ? nvrhi::Format::SRGBA8_UNORM : nvrhi::Format::RGBA8_UNORM, "Editor Viewport");
	}
	// The image is not an ImGui item, so nothing stops the gizmo from taking the mouse over it. The scene is rendered
	// into it at the end, once this frame's edits are made; the UI is drawn after that.
	const ImVec2 Origin = ImGui::GetCursorScreenPos();
	const ImVec2 End(Origin.x + static_cast<float>(Width), Origin.y + static_cast<float>(Height));
	const glm::vec2 Size(static_cast<float>(Width), static_cast<float>(Height));
	ImageOrigin = glm::vec2(Origin.x, Origin.y);
	ImageSize = Size;
	ImGui::GetWindowDrawList()->AddImage(ImTextureRef(FImGuiRenderer::GetTextureId(SceneTexture)), Origin, End);
	const ImGuiIO& Io = ImGui::GetIO();
	const bool bHovered = ImGui::IsWindowHovered() && ImGui::IsMouseHoveringRect(Origin, End);

	// Camera drags continue while their button is held, even outside the panel.
	const glm::vec2 Delta(Io.MouseDelta.x, Io.MouseDelta.y);
	constexpr float RadiansPerPixel = 0.008f;
	switch (DragMode)
	{
		case EDragMode::None:
			break;
		case EDragMode::Look:
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Right))
			{
				DragMode = EDragMode::None;
				break;
			}
			Camera.Look(-Delta.x * RadiansPerPixel, -Delta.y * RadiansPerPixel);
			{
				const auto Axis = [](ImGuiKey Positive, ImGuiKey Negative)
				{ return (ImGui::IsKeyDown(Positive) ? 1.0f : 0.0f) - (ImGui::IsKeyDown(Negative) ? 1.0f : 0.0f); };
				Camera.Fly(
					glm::vec3(Axis(ImGuiKey_D, ImGuiKey_A), Axis(ImGuiKey_E, ImGuiKey_Q), Axis(ImGuiKey_S, ImGuiKey_W)),
					Io.DeltaTime);
			}
			Camera.ChangeFlySpeed(Io.MouseWheel);
			break;
		case EDragMode::Orbit:
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				DragMode = EDragMode::None;
				break;
			}
			Camera.Orbit(-Delta.x * RadiansPerPixel, -Delta.y * RadiansPerPixel);
			break;
		case EDragMode::Dolly:
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Right))
			{
				DragMode = EDragMode::None;
				break;
			}
			// Right or up comes closer.
			Camera.Zoom((Delta.x - Delta.y) * 0.02f);
			break;
		case EDragMode::Pan:
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Middle))
			{
				DragMode = EDragMode::None;
				break;
			}
			Camera.Pan(Delta, Size.y);
			break;
		case EDragMode::Widget:
			if (FWidgetComponent* Widget =
					Session.GetScene().GetRegistry().FindComponent<FWidgetComponent>(Session.GetSelection());
				Widget != nullptr && ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				// Nothing until the mouse has moved enough to be no click.
				const ImVec2 Dragged = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
				const glm::vec2 Position = DragStart + glm::vec2(Dragged.x, Dragged.y) / GetWidgetScale(Size);
				if (Position != Widget->Position)
				{
					Widget->Position = Position;
					Session.MarkModified("Move Widget");
				}
				break;
			}
			DragMode = EDragMode::None;
			break;
	}

	// Shortcuts, unless a text field has the keyboard, a Ctrl (Cmd) shortcut is meant, or the game playing in here has
	// it.
	bFocused = ImGui::IsWindowFocused();
	FEntity Selected = Session.GetSelection();
	const auto IsWidget = [&Session](FEntity Entity)
	{ return Session.GetScene().GetRegistry().HasComponent<FWidgetComponent>(Entity); };
	// Widgets are on the screen, where their transform means nothing, but for those that say they are in the world.
	const auto HasPlaceInWorld = [&Session](FEntity Entity)
	{
		const FWidgetComponent* Widget = Session.GetScene().GetRegistry().FindComponent<FWidgetComponent>(Entity);
		return !Entity.IsNull() && (Widget == nullptr || Widget->Space == EWidgetSpace::World);
	};
	if ((bHovered || bFocused) && !Io.WantTextInput && !Io.KeyCtrl && !Session.IsPlaying() && !Gizmo.IsUsing() &&
		DragMode != EDragMode::Look)
	{
		if (ImGui::IsKeyPressed(ImGuiKey_W, false))
		{
			Gizmo.Operation = EGizmoOperation::Translate;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_E, false))
		{
			Gizmo.Operation = EGizmoOperation::Rotate;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_R, false))
		{
			Gizmo.Operation = EGizmoOperation::Scale;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_P, false) && Navigation != nullptr)
		{
			bShowNavMesh = !bShowNavMesh;
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_F, false) && HasPlaceInWorld(Selected))
		{
			// Around the meshes of the selection and its children, or a metre around an entity without any.
			const std::vector<FEntity> Subtree = CollectSubtree(Session.GetScene(), Selected);
			if (const std::optional<FBounds> Bounds = Renderer.GetWorldBounds(Session.GetScene(), Subtree))
			{
				Camera.Frame(Bounds->GetCenter(), glm::length(Bounds->GetExtent()) * 0.5f);
			}
			else
			{
				Camera.Frame(glm::vec3(Session.GetScene().GetWorldMatrix(Selected)[3]), 1.0f);
			}
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false) && !Selected.IsNull())
		{
			Session.DestroyEntity(Selected);
		}
	}
	// The keys may have deleted it.
	Selected = Session.GetSelection();

	// Before the toolbar, which is over the lines.
	FRenderView View = Camera.GetView();
	if (!bSceneCamera)
	{
		ShowEntityVisuals(Session.GetScene(), Selected, Renderer, View);
	}

	ImGui::SetCursorScreenPos(ImVec2(Origin.x + 8.0f, Origin.y + 8.0f));
	if (ToolbarButton("Move", "Move along axes and planes (W)", Gizmo.Operation == EGizmoOperation::Translate))
	{
		Gizmo.Operation = EGizmoOperation::Translate;
	}
	ImGui::SameLine();
	if (ToolbarButton("Rotate", "Rotate around axes (E)", Gizmo.Operation == EGizmoOperation::Rotate))
	{
		Gizmo.Operation = EGizmoOperation::Rotate;
	}
	ImGui::SameLine();
	if (ToolbarButton("Scale", "Scale along the object's axes (R)", Gizmo.Operation == EGizmoOperation::Scale))
	{
		Gizmo.Operation = EGizmoOperation::Scale;
	}
	ImGui::SameLine();
	const bool bLocal = Gizmo.Space == EGizmoSpace::Local;
	if (ToolbarButton(bLocal ? "Local" : "World",
					  "Handles follow the object's axes (Local) or the world's (World). Hold Ctrl to snap.",
					  false))
	{
		Gizmo.Space = bLocal ? EGizmoSpace::World : EGizmoSpace::Local;
	}
	ImGui::SameLine();
	if (ToolbarButton("Scene Camera",
					  "Look through the scene's first camera, as the game does, instead of the editor's",
					  bSceneCamera))
	{
		bSceneCamera = !bSceneCamera;
	}
	ImGui::SameLine();
	if (ToolbarButton("UI", "Show the user interface over the scene, to select and drag its widgets", bShowWidgets))
	{
		bShowWidgets = !bShowWidgets;
	}
	if (Navigation != nullptr)
	{
		ImGui::SameLine();
		if (ToolbarButton("Nav Mesh",
						  "Show the nav mesh through the editor's camera: where characters can walk (P)",
						  bShowNavMesh))
		{
			bShowNavMesh = !bShowNavMesh;
		}
	}

	// Through the scene's camera the editor's tools (gizmo, picking, camera controls) have no view to work in.
	View.bDrawWidgets = bShowWidgets;
	// The frame of a widget is enough: those of the widgets in it would only clutter it.
	View.Outlined = CollectSubtree(Session.GetScene(), Selected);
	std::erase_if(View.Outlined, [&](FEntity Entity) { return Entity != Selected && IsWidget(Entity); });
	if (!bSceneCamera && HasPlaceInWorld(Selected))
	{
		glm::mat4 World = Session.GetScene().GetWorldMatrix(Selected);
		if (Gizmo.Manipulate(View, glm::vec2(Origin.x, Origin.y), Size, World, Io.KeyCtrl))
		{
			Session.SetWorldMatrix(Selected, World);
		}
	}

	bSceneClicked =
		bHovered && !Gizmo.IsHovered() && !ImGui::IsAnyItemHovered() && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
	// Clicks on the scene itself (not on a handle or the toolbar): camera drags, or picking with the left button.
	if (!bSceneCamera && bHovered && DragMode == EDragMode::None && !Gizmo.IsHovered() && !ImGui::IsAnyItemHovered())
	{
		if (ImGui::IsMouseClicked(ImGuiMouseButton_Right))
		{
			DragMode = Io.KeyAlt ? EDragMode::Dolly : EDragMode::Look;
		}
		else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && Io.KeyAlt)
		{
			DragMode = EDragMode::Orbit;
		}
		else if (ImGui::IsMouseClicked(ImGuiMouseButton_Middle))
		{
			DragMode = EDragMode::Pan;
		}
		else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			const glm::vec2 Pixel(Io.MousePos.x - Origin.x, Io.MousePos.y - Origin.y);
			Session.Select(Renderer.Pick(Session.GetScene(), View, glm::uvec2(Width, Height), Pixel));
			// The gizmo moves those in the world.
			if (const FEntity Picked = Session.GetSelection(); !Picked.IsNull() && !HasPlaceInWorld(Picked))
			{
				DragMode = EDragMode::Widget;
				DragStart = Session.GetScene().GetRegistry().GetComponent<FWidgetComponent>(Picked).Position;
			}
		}
		// While flying, the wheel changes the speed instead.
		if (DragMode != EDragMode::Look && Io.MouseWheel != 0.0f)
		{
			Camera.Zoom(Io.MouseWheel);
		}
	}

	// Things dropped here are placed where the mouse points, on the ground.
	if (!bSceneCamera)
	{
		AcceptDrops(Session, Assets, glm::vec2(Origin.x, Origin.y));
	}

	if (!bSceneCamera)
	{
		// The selection may have changed since.
		if (Navigation != nullptr &&
			(bShowNavMesh ||
			 Session.GetScene().GetRegistry().HasComponent<FNavMeshBoundsComponent>(Session.GetSelection())))
		{
			ShowNavMesh(Session.GetScene(), *Navigation, View);
		}
		Renderer.Render(Session.GetScene(), SceneTexture, &View);
	}
	else if (!Renderer.Render(Session.GetScene(), SceneTexture) && !HasScreenWidgets(Session.GetScene()))
	{
		const char* Message = "The scene has no camera";
		const ImVec2 TextSize = ImGui::CalcTextSize(Message);
		ImGui::GetWindowDrawList()->AddText(
			ImVec2(Origin.x + (Size.x - TextSize.x) * 0.5f, Origin.y + (Size.y - TextSize.y) * 0.5f),
			ImGui::GetColorU32(ImGuiCol_Text),
			Message);
	}
	ImGui::End();
}
