#include "Editor/EditorPanels.h"

#include "Core/Components.h"
#include "Core/Log.h"
#include "Core/Material.h"
#include "Core/PathUtf8.h"
#include "Core/Prefab.h"
#include "Core/Skeleton.h"
#include "Core/WidgetLayout.h"
#include "Editor/PropertyEdits.h"
#include "Editor/SelectionTools.h"
#include "Gameplay/Blueprint.h"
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
#include <iterator>
#include <string_view>
#include <system_error>
#include <unordered_set>
#include <variant>

namespace
{
// ---- Prefabs ----

/** Instances of prefabs, and what they change. */
constexpr ImVec4 InstanceColor(0.40f, 0.70f, 1.0f, 1.0f);
/** An instance whose prefab cannot be read. */
constexpr ImVec4 MissingPrefabColor(1.0f, 0.45f, 0.40f, 1.0f);

bool IsPrefabMissing(const FScene& Scene, FEntity Instance)
{
	const FPrefabLinksComponent* const Links = Scene.GetRegistry().FindComponent<FPrefabLinksComponent>(Instance);
	return Links != nullptr && Links->Kept.has_value();
}

void ApplyPrefabAndLog(FEditorSession& Session, FEntity Entity)
{
	const std::string Prefab = Session.GetPrefab(Entity);
	std::string Error;
	if (Session.ApplyPrefab(Entity, Error))
	{
		PP_LOG(Editor, Log, "Saved the prefab %s", Prefab.c_str());
	}
	else
	{
		PP_LOG(Editor, Error, "Cannot apply it to the prefab %s: %s", Prefab.c_str(), Error.c_str());
	}
}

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
		/** These are done with all that is selected. */
		Duplicate,
		Destroy,
		Group,
		Ungroup,
		Instantiate,
		/** These are about the prefab of the one that is selected. */
		SavePrefab,
		OpenPrefab,
		ApplyPrefab,
		RevertPrefab,
		BreakPrefabLink,
	};
	EKind Kind = EKind::Create;
	std::vector<FEntity> Entities;
	FEntity Target = NullEntity;
	std::string Path;
};

/** What the Outliner's rows need to know of its frame, and gather. */
struct FOutlinerRows
{
	std::unordered_set<FEntity> Selected;
	/** The entities that have a row, from top to bottom, for selecting from one to another. */
	std::vector<FEntity> Shown;
	/** An entity whose row is to be scrolled into view, with those above it opened, or null. */
	FEntity Reveal = NullEntity;
	std::vector<FHierarchyAction> Actions;
};

/** An entity as what ImGui's multi-selection calls its items by. */
ImGuiSelectionUserData ToSelectionItem(FEntity Entity)
{
	return static_cast<ImGuiSelectionUserData>((static_cast<uint64>(Entity.Generation) << 32) | Entity.Index);
}

FEntity FromSelectionItem(ImGuiSelectionUserData Item)
{
	const uint64 Bits = static_cast<uint64>(Item);
	return FEntity{static_cast<uint32>(Bits), static_cast<uint32>(Bits >> 32)};
}

/** Does what clicks and keys on the rows ask for. */
void ApplySelectionRequests(FEditorSession& Session,
							const ImGuiMultiSelectIO& Requests,
							const std::vector<FEntity>& Shown)
{
	for (const ImGuiSelectionRequest& Request : Requests.Requests)
	{
		if (Request.Type == ImGuiSelectionRequestType_SetAll)
		{
			Session.SetSelection(Request.Selected ? std::span<const FEntity>(Shown) : std::span<const FEntity>());
			continue;
		}
		auto First = std::find(Shown.begin(), Shown.end(), FromSelectionItem(Request.RangeFirstItem));
		auto Last = std::find(Shown.begin(), Shown.end(), FromSelectionItem(Request.RangeLastItem));
		// The one that the range began at may have no row any more.
		First = First != Shown.end() ? First : Last;
		Last = Last != Shown.end() ? Last : First;
		if (First == Shown.end())
		{
			continue;
		}
		std::vector<FEntity> Range(std::min(First, Last), std::max(First, Last) + 1);
		std::vector<FEntity> Entities = Session.GetSelectedEntities();
		if (Request.Selected)
		{
			// The one that was clicked is the last of the selection.
			if (Request.RangeDirection < 0)
			{
				std::reverse(Range.begin(), Range.end());
			}
			Entities.insert(Entities.end(), Range.begin(), Range.end());
		}
		else
		{
			const std::unordered_set<FEntity> Out(Range.begin(), Range.end());
			std::erase_if(Entities, [&Out](FEntity Entity) { return Out.contains(Entity); });
		}
		Session.SetSelection(Entities);
	}
}

void AcceptHierarchyDrops(FEntity Target, std::vector<FHierarchyAction>& Actions)
{
	if (!ImGui::BeginDragDropTarget())
	{
		return;
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragEntity))
	{
		std::vector<FEntity> Dragged(static_cast<size_t>(Payload->DataSize) / sizeof(FEntity));
		std::memcpy(Dragged.data(), Payload->Data, Dragged.size() * sizeof(FEntity));
		Actions.push_back({FHierarchyAction::EKind::Reparent, std::move(Dragged), Target, {}});
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
	{
		Actions.push_back({FHierarchyAction::EKind::Instantiate, {}, Target, ReadAssetPayload(*Payload)});
	}
	ImGui::EndDragDropTarget();
}

/** The menu of an entity's row, which is about all that is selected with it. */
void DrawEntityMenu(FEditorSession& Session, FEntity Entity, std::vector<FHierarchyAction>& Actions)
{
	using EKind = FHierarchyAction::EKind;
	if (!Session.IsSelected(Entity))
	{
		Session.Select(Entity);
	}
	const std::vector<FEntity> Selected = Session.GetSelectedEntities();
	const bool bOne = Selected.size() == 1;
	if (ImGui::MenuItem("Create Child", nullptr, false, bOne))
	{
		Actions.push_back({EKind::Create, {}, Entity, {}});
	}
	if (ImGui::MenuItem("Duplicate", "Ctrl+D"))
	{
		Actions.push_back({EKind::Duplicate, {}, NullEntity, {}});
	}
	if (ImGui::MenuItem("Save as Prefab...", nullptr, false, bOne && !Session.IsPlaying()))
	{
		Actions.push_back({EKind::SavePrefab, {}, NullEntity, {}});
	}
	if (bOne && !Session.GetPrefabInstance(Entity).IsNull() && ImGui::BeginMenu("Prefab", !Session.IsPlaying()))
	{
		if (ImGui::MenuItem("Open Prefab"))
		{
			Actions.push_back({EKind::OpenPrefab, {}, NullEntity, {}});
		}
		if (ImGui::MenuItem("Apply to Prefab"))
		{
			Actions.push_back({EKind::ApplyPrefab, {}, NullEntity, {}});
		}
		if (ImGui::MenuItem("Revert to Prefab"))
		{
			Actions.push_back({EKind::RevertPrefab, {}, NullEntity, {}});
		}
		if (ImGui::MenuItem("Break Prefab Link"))
		{
			Actions.push_back({EKind::BreakPrefabLink, {}, NullEntity, {}});
		}
		ImGui::EndMenu();
	}
	if (ImGui::MenuItem("Group", "Ctrl+G"))
	{
		Actions.push_back({EKind::Group, {}, NullEntity, {}});
	}
	const bool bAnyGroup =
		std::any_of(Selected.begin(), Selected.end(), [&Session](FEntity Each) { return Session.IsGroup(Each); });
	if (ImGui::MenuItem("Ungroup", "Shift+G", false, bAnyGroup))
	{
		Actions.push_back({EKind::Ungroup, {}, NullEntity, {}});
	}
	if (ImGui::MenuItem("Delete", "Del"))
	{
		Actions.push_back({EKind::Destroy, {}, NullEntity, {}});
	}
}

void DrawEntityNode(FEditorSession& Session, FEntity Entity, FOutlinerRows& Rows)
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
	const bool bSelected = Rows.Selected.contains(Entity);
	if (bSelected)
	{
		Flags |= ImGuiTreeNodeFlags_Selected;
	}
	if (!Rows.Reveal.IsNull() && Scene.IsAncestorOf(Entity, Rows.Reveal))
	{
		ImGui::SetNextItemOpen(true);
	}
	ImGui::PushID(static_cast<int>(Entity.Index));
	ImGui::PushID(static_cast<int>(Entity.Generation));
	ImGui::SetNextItemSelectionUserData(ToSelectionItem(Entity));
	Rows.Shown.push_back(Entity);
	const FEntity Instance = Session.GetPrefabInstance(Entity);
	if (!Instance.IsNull())
	{
		ImVec4 Color = IsPrefabMissing(Scene, Entity) ? MissingPrefabColor : InstanceColor;
		// The parts are less bright than the instance itself.
		Color.w = Instance == Entity ? 1.0f : 0.7f;
		if (bSelected)
		{
			// Blue could not be read on the selection's blue.
			Color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
		}
		ImGui::PushStyleColor(ImGuiCol_Text, Color);
	}
	const bool bOpen = ImGui::TreeNodeEx("##Entity", Flags, "%s", Label.c_str());
	if (!Instance.IsNull())
	{
		ImGui::PopStyleColor();
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip))
		{
			ImGui::SetTooltip("%s%s",
							  IsPrefabMissing(Scene, Entity) ? "Cannot be read: " : "Prefab: ",
							  Session.GetPrefab(Entity).c_str());
		}
	}
	if (Entity == Rows.Reveal && !ImGui::IsItemVisible())
	{
		ImGui::SetScrollHereY();
	}
	if (ImGui::BeginDragDropSource())
	{
		// The one under the mouse, and with it all that are selected if it is one of them.
		std::vector<FEntity> Dragged = {Entity};
		if (bSelected)
		{
			const std::vector<FEntity> Roots = Session.GetSelectedRoots();
			std::copy_if(Roots.begin(),
						 Roots.end(),
						 std::back_inserter(Dragged),
						 [Entity](FEntity Root) { return Root != Entity; });
		}
		ImGui::SetDragDropPayload(EditorDragEntity, Dragged.data(), Dragged.size() * sizeof(FEntity));
		ImGui::TextUnformatted(
			(Dragged.size() == 1 ? Label : Label + " and " + std::to_string(Dragged.size() - 1) + " more").c_str());
		ImGui::EndDragDropSource();
	}
	AcceptHierarchyDrops(Entity, Rows.Actions);
	if (ImGui::BeginPopupContextItem())
	{
		DrawEntityMenu(Session, Entity, Rows.Actions);
		ImGui::EndPopup();
	}
	if (bOpen)
	{
		// A copy: an action recorded for later may not change the list, but drawing must not depend on that.
		const std::vector<FEntity> Copy = Children;
		for (FEntity Child : Copy)
		{
			DrawEntityNode(Session, Child, Rows);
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

EPrefabRequest ApplyHierarchyActions(FEditorSession& Session,
									 const FAssetManager* Assets,
									 const FRenderer* Renderer,
									 const std::vector<FHierarchyAction>& Actions)
{
	EPrefabRequest Request = EPrefabRequest::None;
	for (const FHierarchyAction& Action : Actions)
	{
		switch (Action.Kind)
		{
			case FHierarchyAction::EKind::Reparent:
				if (Action.Entities != std::vector<FEntity>{Action.Target} &&
					!Session.SetParents(Action.Entities, Action.Target, true))
				{
					PP_LOG(Editor, Warning, "Cannot move an entity under its own descendant");
				}
				break;
			case FHierarchyAction::EKind::Create:
				Session.CreateEntity("Entity", Action.Target);
				break;
			case FHierarchyAction::EKind::Duplicate:
				Session.DuplicateEntities(Session.GetSelectedEntities());
				break;
			case FHierarchyAction::EKind::Destroy:
				Session.DestroyEntities(Session.GetSelectedEntities());
				break;
			case FHierarchyAction::EKind::Group:
				GroupSelection(Session, Renderer);
				break;
			case FHierarchyAction::EKind::Ungroup:
				Session.UngroupEntities(Session.GetSelectedEntities());
				break;
			case FHierarchyAction::EKind::SavePrefab:
				Request = EPrefabRequest::SaveAs;
				break;
			case FHierarchyAction::EKind::OpenPrefab:
				Request = EPrefabRequest::Open;
				break;
			case FHierarchyAction::EKind::ApplyPrefab:
				ApplyPrefabAndLog(Session, Session.GetSelection());
				break;
			case FHierarchyAction::EKind::RevertPrefab:
				Session.RevertPrefab(Session.GetSelection());
				break;
			case FHierarchyAction::EKind::BreakPrefabLink:
				Session.BreakPrefabLink(Session.GetSelection());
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
	return Request;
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

// ---- Inspector ----

/** The name of a value that is not the same in all selected entities. */
constexpr ImVec4 MixedColor(1.0f, 0.65f, 0.25f, 1.0f);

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

/** The name of a bone of the model that an entity is attached to, or has a layer on: typed, or chosen from its. */
bool EditBone(const FEditorSession& Session, FEntity Entity, std::string& Bone)
{
	ReserveTextChooser();
	bool bChanged = InputString("##Value", Bone);
	const auto GetBoneNames = [&Session, Entity]
	{
		const FScene& Scene = Session.GetScene();
		// What is attached to a model is below it, and a layer can be on the model's own entity.
		const bool bLayer = Scene.GetRegistry().HasComponent<FAnimationLayerComponent>(Entity);
		const FEntity Player = Scene.FindAnimationPlayer(bLayer ? Entity : Scene.GetParent(Entity));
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

/** The path of a scene file, which is typed or dropped from the Content Browser. */
bool EditSceneFile(std::string& Path)
{
	bool bChanged = InputString("##Value", Path, ImGuiInputTextFlags_None, "A scene file");
	if (ImGui::BeginDragDropTarget())
	{
		if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
		{
			Path = ReadAssetPayload(*Payload);
			bChanged = true;
		}
		ImGui::EndDragDropTarget();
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
		if (Scripting != nullptr &&
			RowButton("...", bNative ? "Choose a C++ class or a Blueprint" : "Choose a script class"))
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
				ImGui::TextDisabled(bNative ? "No C++ class or Blueprint has this name (yet)"
											: "No script class has this name (yet)");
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
			if (Property.HasFlag(EPropertyFlags::SceneFile))
			{
				return EditSceneFile(Property.GetRef<std::string>(Component));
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

bool BeginPropertyRows(float NameWeight)
{
	if (!ImGui::BeginTable("##Rows", 2, ImGuiTableFlags_SizingStretchProp))
	{
		return false;
	}
	ImGui::TableSetupColumn("Name", ImGuiTableColumnFlags_WidthStretch, NameWeight);
	ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 3.0f);
	return true;
}

void BeginPropertyRow(const char* Name, const std::string& Description, EPropertyMark Mark)
{
	ImGui::TableNextRow();
	ImGui::TableSetColumnIndex(0);
	ImGui::AlignTextToFramePadding();
	switch (Mark)
	{
		case EPropertyMark::None:
			ImGui::TextUnformatted(Name);
			break;
		case EPropertyMark::Mixed:
			ImGui::TextColored(MixedColor, "%s", Name);
			break;
		case EPropertyMark::Changed:
			ImGui::TextColored(InstanceColor, "%s", Name);
			break;
	}
	if (!Description.empty() && ImGui::IsItemHovered())
	{
		ImGui::SetTooltip("%s", Description.c_str());
	}
	ImGui::TableSetColumnIndex(1);
	ImGui::SetNextItemWidth(Mark == EPropertyMark::Changed ? -SmallButtonWidth("R") : -FLT_MIN);
}

std::string ReadAssetPayload(const ImGuiPayload& Payload)
{
	return std::string(static_cast<const char*>(Payload.Data), static_cast<size_t>(Payload.DataSize));
}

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

EPrefabRequest DrawOutlinerPanel(FEditorSession& Session, const FAssetManager* Assets, const FRenderer* Renderer)
{
	if (!ImGui::Begin(OutlinerPanelName))
	{
		ImGui::End();
		return EPrefabRequest::None;
	}
	FOutlinerRows Rows;
	std::vector<FHierarchyAction>& Actions = Rows.Actions;
	if (ImGui::Button("+ Entity"))
	{
		Actions.push_back({FHierarchyAction::EKind::Create, {}, NullEntity, {}});
	}
	ImGui::Separator();

	// What was selected since the last frame, here or elsewhere, is shown. Kept in two halves, with 0 for nothing.
	ImGuiStorage& Storage = *ImGui::GetStateStorage();
	const std::array<ImGuiID, 2> Keys = {ImGui::GetID("##ShownIndex"), ImGui::GetID("##ShownGeneration")};
	const FEntity Selection = Session.GetSelection();
	const int ShownIndex = Selection.IsNull() ? 0 : static_cast<int>(Selection.Index) + 1;
	const int ShownGeneration = Selection.IsNull() ? 0 : static_cast<int>(Selection.Generation);
	if (Storage.GetInt(Keys[0]) != ShownIndex || Storage.GetInt(Keys[1]) != ShownGeneration)
	{
		Storage.SetInt(Keys[0], ShownIndex);
		Storage.SetInt(Keys[1], ShownGeneration);
		Rows.Reveal = Selection;
	}

	// A click selects when it ends, so that an entity can be dragged to where the Details panel of another takes one.
	// Select All is a shortcut of the editor's (Ctrl+A).
	constexpr ImGuiMultiSelectFlags SelectFlags = ImGuiMultiSelectFlags_NoSelectAll |
												  ImGuiMultiSelectFlags_ClearOnEscape |
												  ImGuiMultiSelectFlags_SelectOnClickRelease;
	// In a scope of their own: ImGui clears the selection when the keyboard leaves the scope for the button above.
	ImGui::PushID("Entities");
	const ImGuiMultiSelectIO* Requests =
		ImGui::BeginMultiSelect(SelectFlags, static_cast<int>(Session.GetSelectedEntities().size()));
	ApplySelectionRequests(Session, *Requests, Rows.Shown);
	const std::vector<FEntity> Selected = Session.GetSelectedEntities();
	Rows.Selected.insert(Selected.begin(), Selected.end());
	for (FEntity Root : Session.GetScene().GetRoots())
	{
		DrawEntityNode(Session, Root, Rows);
	}
	Requests = ImGui::EndMultiSelect();
	ImGui::PopID();
	ApplySelectionRequests(Session, *Requests, Rows.Shown);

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
			Actions.push_back({FHierarchyAction::EKind::Create, {}, NullEntity, {}});
		}
		ImGui::EndPopup();
	}
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyPressed(ImGuiKey_Delete))
	{
		Actions.push_back({FHierarchyAction::EKind::Destroy, {}, NullEntity, {}});
	}
	ImGui::End();
	return ApplyHierarchyActions(Session, Assets, Renderer, Actions);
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

namespace
{
/** What the Details panel does once its components are drawn. */
struct FPrefabActions
{
	EPrefabRequest Request = EPrefabRequest::None;
	bool bApply = false;
	bool bRevert = false;
	bool bBreak = false;
	/** To give the prefab's value again; the whole component without a property. */
	const FComponentTypeInfo* Component = nullptr;
	std::string Property;
};

/** Which prefab the selected entity belongs to, and what can be done about it. */
void DrawPrefabBar(const FEditorSession& Session, FEntity Entity, FPrefabActions& Actions)
{
	const FEntity Instance = Session.GetPrefabInstance(Entity);
	if (Instance.IsNull())
	{
		return;
	}
	const bool bMissing = IsPrefabMissing(Session.GetScene(), Instance);
	const std::string Prefab = Session.GetPrefab(Entity);
	ImGui::PushID("Prefab");
	ImGui::PushStyleColor(ImGuiCol_Text, bMissing ? MissingPrefabColor : InstanceColor);
	ImGui::TextWrapped(bMissing ? "The prefab %s cannot be read" : "Prefab: %s", Prefab.c_str());
	ImGui::PopStyleColor();
	const auto Button = [](const char* Label, const char* Tooltip)
	{
		const bool bClicked = ImGui::Button(Label);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
		{
			ImGui::SetTooltip("%s", Tooltip);
		}
		ImGui::SameLine();
		return bClicked;
	};
	ImGui::BeginDisabled(Session.IsPlaying());
	ImGui::BeginDisabled(bMissing);
	if (Button("Open", "Open the prefab, to change it for all its instances"))
	{
		Actions.Request = EPrefabRequest::Open;
	}
	Actions.bApply = Button("Apply", "Make what this instance changes, and what was added to it, a part of the prefab");
	Actions.bRevert = Button("Revert", "Make this instance as the prefab is, where it stands");
	ImGui::EndDisabled();
	Actions.bBreak = Button("Unlink", "Make this instance plain entities, which do not follow the prefab");
	ImGui::EndDisabled();
	ImGui::NewLine();
	ImGui::PopID();
}

void RunPrefabActions(FEditorSession& Session, FEntity Entity, const FPrefabActions& Actions)
{
	if (Actions.bApply)
	{
		ApplyPrefabAndLog(Session, Entity);
	}
	else if (Actions.bRevert)
	{
		Session.RevertPrefab(Entity);
	}
	else if (Actions.bBreak)
	{
		Session.BreakPrefabLink(Entity);
	}
	else if (Actions.Component != nullptr)
	{
		Session.RevertToPrefab(Entity, Actions.Component->Name, Actions.Property);
	}
}
} // namespace

EPrefabRequest DrawDetailsPanel(FEditorSession& Session,
								FAssetManager* Assets,
								IEditorScripting* Scripting,
								IEditorScripting* Gameplay)
{
	if (!ImGui::Begin(DetailsPanelName))
	{
		ImGui::End();
		return EPrefabRequest::None;
	}
	const FEntity Entity = Session.GetSelection();
	std::vector<FEntity> Others = Session.GetSelectedEntities();
	std::erase(Others, Entity);
	if (Entity.IsNull())
	{
		ImGui::TextDisabled("Nothing selected");
		ImGui::End();
		return EPrefabRequest::None;
	}
	FRegistry& Registry = Session.GetScene().GetRegistry();
	if (Others.empty())
	{
		const FNameComponent* NameComponent = Registry.FindComponent<FNameComponent>(Entity);
		std::string Name = NameComponent != nullptr ? NameComponent->Name : std::string();
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (InputString("##Name", Name))
		{
			Session.RenameEntity(Entity, std::move(Name));
		}
	}
	else
	{
		ImGui::Text("%zu entities selected", Others.size() + 1);
		ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
		ImGui::TextWrapped("Shows the values of %s. What you change is changed in all.",
						   GetEntityLabel(Session.GetScene(), Entity).c_str());
		ImGui::PopStyleColor();
		ImGui::TextColored(MixedColor, "This colour: not the same in all");
	}

	FPrefabActions PrefabActions;
	FJson PrefabChanges = FJson::object();
	if (Others.empty())
	{
		DrawPrefabBar(Session, Entity, PrefabActions);
		// What a game does to it while it plays is no change that could be kept.
		PrefabChanges = Session.IsPlaying() ? FJson::object() : Session.GetPrefabChanges(Entity);
	}
	const FJson ChangedComponents = PrefabChanges.value("Components", FJson::object());

	const FComponentTypeInfo* ToRemove = nullptr;
	for (const std::unique_ptr<FComponentTypeInfo>& Type : Session.GetTypes().GetComponentTypes())
	{
		void* Component = Type->Find(Registry, Entity);
		std::vector<void*> OtherComponents;
		for (FEntity Other : Others)
		{
			OtherComponents.push_back(Type->Find(Registry, Other));
		}
		if (Component == nullptr ||
			std::find(OtherComponents.begin(), OtherComponents.end(), nullptr) != OtherComponents.end())
		{
			continue;
		}
		ImGui::PushID(Type->Name.c_str());
		const bool bOpen = ImGui::CollapsingHeader(Type->Name.c_str(), ImGuiTreeNodeFlags_DefaultOpen);
		if (!Type->Description.empty() && ImGui::IsItemHovered())
		{
			ImGui::SetTooltip("%s", Type->Description.c_str());
		}
		const auto Changed = ChangedComponents.find(Type->Name);
		const bool bComponentChanged = Changed != ChangedComponents.end();
		const auto IsChanged = [&](const FPropertyInfo& Property)
		{ return bComponentChanged && Changed->contains(Property.Name); };
		const auto DrawRevertButton = [&](const FPropertyInfo& Property)
		{
			if (RowButton("R", "Give it the prefab's value again"))
			{
				PrefabActions.Component = Type.get();
				PrefabActions.Property = Property.Name;
			}
		};
		const bool bRemovable = Type->ComponentTypeId != GetComponentTypeId<FTransformComponent>();
		if ((bRemovable || bComponentChanged) && ImGui::BeginPopupContextItem())
		{
			if (ImGui::MenuItem("Revert to Prefab", nullptr, false, bComponentChanged))
			{
				PrefabActions.Component = Type.get();
			}
			if (ImGui::MenuItem("Remove Component", nullptr, false, bRemovable))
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
			const FPropertyValue Before =
				OtherComponents.empty() ? FPropertyValue() : GetPropertyValue(Property, Component);
			ImGui::BeginDisabled(bReadOnly);
			if (EditProperty(Session, Entity, Assets, Scripting, Gameplay, Property, Component) && !bReadOnly)
			{
				for (void* Other : OtherComponents)
				{
					ApplyPropertyChange(Property, Other, Before, GetPropertyValue(Property, Component));
				}
				Session.MarkModified("Edit " + Type->Name);
			}
			ImGui::EndDisabled();
		};
		const auto IsMixed = [&](const FPropertyInfo& Property)
		{
			return std::any_of(OtherComponents.begin(),
							   OtherComponents.end(),
							   [&](const void* Other)
							   { return GetPropertyValue(Property, Other) != GetPropertyValue(Property, Component); });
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
				const bool bChanged = IsChanged(Property);
				BeginPropertyRow(Property.Name.c_str(),
								 Property.Description,
								 bChanged			 ? EPropertyMark::Changed
								 : IsMixed(Property) ? EPropertyMark::Mixed
													 : EPropertyMark::None);
				EditOne(Property);
				if (bChanged)
				{
					DrawRevertButton(Property);
				}
				ImGui::PopID();
			}
			ImGui::EndTable();
		}
		for (const FPropertyInfo& Property : Type->Properties)
		{
			if (!bOpen || !IsScripts(Property))
			{
				continue;
			}
			const auto GetScripts = [&Property](void* From) -> const std::vector<FScriptEntry>&
			{ return *static_cast<const std::vector<FScriptEntry>*>(Property.Access(From)); };
			if (!std::all_of(OtherComponents.begin(),
							 OtherComponents.end(),
							 [&](void* Other) { return HaveSameClasses(GetScripts(Other), GetScripts(Component)); }))
			{
				ImGui::TextDisabled("Not the same classes in all of them");
				continue;
			}
			if (IsMixed(Property))
			{
				ImGui::TextColored(MixedColor, "Not the same values in all of them");
			}
			ImGui::PushID(Property.Name.c_str());
			if (IsChanged(Property))
			{
				ImGui::TextColored(InstanceColor, "Not as in the prefab");
				DrawRevertButton(Property);
			}
			EditOne(Property);
			ImGui::PopID();
		}
		ImGui::PopID();
	}
	for (const FJson& Removed : PrefabChanges.value("RemovedComponents", FJson::array()))
	{
		const std::string& Name = Removed.get_ref<const std::string&>();
		ImGui::PushID(Name.c_str());
		ImGui::TextColored(InstanceColor, "%s: removed", Name.c_str());
		if (RowButton("R", "Have the prefab's again"))
		{
			PrefabActions.Component = Session.GetTypes().FindComponentType(Name);
		}
		ImGui::PopID();
	}
	const std::vector<FEntity> Selected = Session.GetSelectedEntities();
	if (ToRemove != nullptr)
	{
		Session.BeginEditGroup("Remove " + ToRemove->Name);
		for (FEntity Each : Selected)
		{
			Session.RemoveComponent(Each, *ToRemove);
		}
		Session.EndEditGroup();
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
			const bool bInAll =
				std::all_of(Selected.begin(), Selected.end(), [&](FEntity Each) { return Type->Has(Registry, Each); });
			if (!bInAll && ImGui::MenuItem(Type->Name.c_str()))
			{
				Session.BeginEditGroup("Add " + Type->Name);
				for (FEntity Each : Selected)
				{
					Session.AddComponent(Each, *Type);
				}
				Session.EndEditGroup();
			}
		}
		ImGui::EndPopup();
	}
	ImGui::End();
	RunPrefabActions(Session, Entity, PrefabActions);
	return PrefabActions.Request;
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

/** Whether something placed on a surface stands on it, rather than hanging from it or sticking to it. */
bool IsFloor(const glm::vec3& Normal)
{
	constexpr float SteepestFloor = 0.7f;
	return Normal.y >= SteepestFloor;
}

/** Moves what was placed at a wall or a ceiling out of it: its middle in front of Place, and its box touching it. */
void PutAgainstWall(FEditorSession& Session, const FRenderer& Renderer, const FPlacement& Place)
{
	const FScene& Scene = Session.GetScene();
	const std::vector<FEntity> Roots = Session.GetSelectedRoots();
	const std::optional<FBounds> Bounds = Renderer.GetWorldBounds(Scene, Scene.GetSubtrees(Roots));
	if (IsFloor(Place.Normal) || !Bounds)
	{
		return;
	}
	const float Depth = glm::dot(Bounds->GetExtent() * 0.5f, glm::abs(Place.Normal));
	const glm::vec3 Way = Place.Offset.World + Place.Normal * Depth - Bounds->GetCenter();
	for (FEntity Root : Roots)
	{
		if (HasPlaceInWorld(Scene, Root))
		{
			Session.SetWorldMatrix(Root, glm::translate(glm::mat4(1.0f), Way) * Scene.GetWorldMatrix(Root));
		}
	}
}
} // namespace

void FViewportPanel::Place(FEditorSession& Session,
						   const FRenderer& Renderer,
						   const FJson& Document,
						   const FPlacement& Place,
						   const std::string& Source)
{
	Session.BeginEditGroup(GetPlaceDescription(Document));
	if (!PlaceDocumentAndLog(Session, Document, Place.Offset, Source).IsNull())
	{
		PutAgainstWall(Session, Renderer, Place);
	}
	Session.EndEditGroup();
}

void FViewportPanel::AcceptDrops(FEditorSession& Session,
								 const FRenderer& Renderer,
								 FAssetManager* Assets,
								 const glm::vec2& Origin)
{
	if (!ImGui::BeginDragDropTargetCustom(ImRect(Origin.x, Origin.y, Origin.x + ImageSize.x, Origin.y + ImageSize.y),
										  ImGui::GetID("##SceneDrop")))
	{
		return;
	}
	const ImVec2 Mouse = ImGui::GetMousePos();
	const FPlacement Place =
		GetPlacement(Session.GetScene(), Renderer, glm::vec2(Mouse.x - Origin.x, Mouse.y - Origin.y));
	if (const ImGuiPayload* Dragged = ImGui::GetDragDropPayload();
		Dragged->IsDataType(EditorDragPlaceActor) || Dragged->IsDataType(EditorDragAsset))
	{
		DrawPlacementMark(Place);
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragPlaceActor))
	{
		const std::string_view Text(static_cast<const char*>(Payload->Data), static_cast<size_t>(Payload->DataSize));
		if (const std::optional<FJson> Document = ParseJson(Text))
		{
			this->Place(Session, Renderer, *Document, Place, "the dropped actor");
		}
	}
	if (const ImGuiPayload* Payload = ImGui::AcceptDragDropPayload(EditorDragAsset))
	{
		const std::string Path = ReadAssetPayload(*Payload);
		if (Path.ends_with(BlueprintFileSuffix) && Classes != nullptr)
		{
			if (const std::optional<FPlaceableActor> Actor =
					FindPlaceableClass(*Classes, GetBlueprintClassName(PathFromUtf8(Path))))
			{
				this->Place(Session, Renderer, MakePlaceableDocument(*Actor), Place, "'" + Path + "'");
			}
			else
			{
				PP_LOG(Editor, Warning, "'%s' makes nothing that can be placed in a scene", Path.c_str());
			}
			ImGui::EndDragDropTarget();
			return;
		}
		if (IsMaterialFileName(Path))
		{
			GiveMaterial(Session, Renderer, Assets, Path, glm::vec2(Mouse.x - Origin.x, Mouse.y - Origin.y));
			ImGui::EndDragDropTarget();
			return;
		}
		FPrefabDocumentResult Loaded = Session.LoadFile(
			Assets != nullptr ? Assets->GetProjectRoot() : std::filesystem::path(), MakeProjectPath(Assets, Path));
		for (const std::string& Warning : Loaded.Warnings)
		{
			PP_LOG(Editor, Warning, "'%s': %s", Path.c_str(), Warning.c_str());
		}
		if (Loaded.Document)
		{
			// A prefab's widgets are laid out already.
			FPlacement InWorld = Place;
			InWorld.Offset.Widget = glm::vec2(0.0f);
			this->Place(Session, Renderer, *Loaded.Document, InWorld, "'" + Path + "'");
		}
		else
		{
			PP_LOG(Editor, Error, "Cannot place '%s': %s", Path.c_str(), Loaded.Error.c_str());
		}
	}
	ImGui::EndDragDropTarget();
}

void FViewportPanel::GiveMaterial(FEditorSession& Session,
								  const FRenderer& Renderer,
								  FAssetManager* Assets,
								  const std::string& Path,
								  const glm::vec2& Pixel) const
{
	const std::optional<FSurfaceHit> Surface = FindSurface(Session.GetScene(), Renderer, Pixel);
	FRegistry& Registry = Session.GetScene().GetRegistry();
	if (!Surface || Assets == nullptr || !Registry.HasComponent<FMeshRendererComponent>(Surface->Entity))
	{
		PP_LOG(Editor, Warning, "There is no mesh where '%s' was dropped", Path.c_str());
		return;
	}
	const FMaterialId Material = Assets->Load(EAssetType::Material, Path);
	if (Material != InvalidMaterialId)
	{
		Registry.GetComponent<FMeshRendererComponent>(Surface->Entity).MaterialId = Material;
		Session.Select(Surface->Entity);
		Session.MarkModified("Set Material");
		Session.Commit();
	}
}

std::optional<FSurfaceHit>
FViewportPanel::FindSurface(const FScene& Scene, const FRenderer& Renderer, const glm::vec2& Pixel) const
{
	const glm::vec2 Size = glm::max(ImageSize, glm::vec2(1.0f));
	const glm::vec2 Ndc(Pixel.x / Size.x * 2.0f - 1.0f, 1.0f - Pixel.y / Size.y * 2.0f);
	return Renderer.Raycast(
		Scene, Camera.GetPosition(), Camera.GetRayDirection(Ndc, Size.x / Size.y), Camera.Lens.FarPlane);
}

FPlacement FViewportPanel::GetPlacement(const FScene& Scene, const FRenderer& Renderer, const glm::vec2& Pixel) const
{
	const glm::vec2 Size = glm::max(ImageSize, glm::vec2(1.0f));
	const glm::vec2 Ndc(Pixel.x / Size.x * 2.0f - 1.0f, 1.0f - Pixel.y / Size.y * 2.0f);
	FPlacement Place;
	Place.Offset.Widget = (Pixel - Size * 0.5f) / GetWidgetScale(Size);
	const std::optional<FSurfaceHit> Surface = FindSurface(Scene, Renderer, Pixel);
	Place.Offset.World = Surface ? Surface->Position : Camera.GetGroundPoint(Ndc, Size.x / Size.y);
	Place.Normal = Surface ? Surface->Normal : glm::vec3(0.0f, 1.0f, 0.0f);
	return Place;
}

void FViewportPanel::DrawPlacementMark(const FPlacement& Place) const
{
	// A ring on the surface and a line that stands on it, as large on the screen wherever they are.
	constexpr int32 NumSides = 32;
	constexpr float RadiusAtOneMetre = 0.03f;
	const glm::vec3 Middle = Place.Offset.World;
	const glm::vec3 Normal = Place.Normal;
	const float Radius = RadiusAtOneMetre * glm::distance(Camera.GetPosition(), Middle);
	const glm::vec3 Side = glm::normalize(
		glm::cross(Normal, std::abs(Normal.y) < 0.9f ? glm::vec3(0.0f, 1.0f, 0.0f) : glm::vec3(1.0f, 0.0f, 0.0f)));
	const glm::vec3 Other = glm::cross(Normal, Side);
	const auto GetRingPoint = [&](int32 Index)
	{
		const float Angle = glm::two_pi<float>() * static_cast<float>(Index) / static_cast<float>(NumSides);
		return Middle + (Side * std::cos(Angle) + Other * std::sin(Angle)) * Radius;
	};
	std::vector<FWorldLine> Lines = {{Middle, Middle + Normal * Radius}};
	for (int32 Index = 0; Index < NumSides; ++Index)
	{
		Lines.push_back({GetRingPoint(Index), GetRingPoint(Index + 1)});
	}
	DrawLines(Lines, Camera.GetView());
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
	// Once for a whole stroke of the brush, not for every frame of it.
	if (DragMode != EDragMode::Sculpt)
	{
		Navigation.Update(Scene, static_cast<double>(ImGui::GetIO().DeltaTime));
	}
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

void FViewportPanel::DrawLines(const std::vector<FWorldLine>& Lines, const FRenderView& View) const
{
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

void FViewportPanel::ShowEntityVisuals(const FScene& Scene,
									   std::span<const FEntity> Selected,
									   FRenderer& Renderer,
									   FRenderView& View)
{
	for (size_t Index = 0; Index < NumEntityIcons; ++Index)
	{
		if (IconTextures[Index] == InvalidTextureId)
		{
			IconTextures[Index] = Renderer.CreateTexture(MakeEntityIcon(static_cast<EEntityIcon>(Index)));
		}
	}
	View.Icons = GetEntityIcons(Scene, IconTextures);

	for (FEntity Entity : Selected)
	{
		DrawLines(GetEntityShape(Scene, Entity), View);
	}
}

void FViewportPanel::DragWidgets(FEditorSession& Session)
{
	// Nothing until the mouse has moved enough to be no click.
	const ImVec2 Dragged = ImGui::GetMouseDragDelta(ImGuiMouseButton_Left);
	for (const FDraggedWidget& Dragging : DraggedWidgets)
	{
		FWidgetComponent* const Widget =
			Session.GetScene().GetRegistry().FindComponent<FWidgetComponent>(Dragging.Entity);
		const glm::vec2 Position = Dragging.Start + glm::vec2(Dragged.x, Dragged.y) / GetWidgetScale(ImageSize);
		if (Widget != nullptr && Position != Widget->Position)
		{
			Widget->Position = Position;
			Session.MarkModified("Move Widget");
			bSelectOnRelease = false;
		}
	}
}

void FViewportPanel::DragBox(FEditorSession& Session, const FRenderer& Renderer, const FRenderView& View)
{
	if (!ImGui::IsMouseDragging(ImGuiMouseButton_Left))
	{
		return;
	}
	const ImVec2 Mouse = ImGui::GetMousePos();
	const glm::vec2 Corner = glm::clamp(glm::vec2(Mouse.x, Mouse.y) - ImageOrigin, glm::vec2(0.0f), ImageSize);
	const glm::vec2 Min = glm::min(BoxStart, Corner);
	const glm::vec2 Max = glm::max(BoxStart, Corner);
	std::vector<FEntity> Selected = SelectedBeforeBox;
	const std::vector<FEntity> Found = FindEntitiesInBox(Session.GetScene(), Renderer, View, ImageSize, Min, Max);
	Selected.insert(Selected.end(), Found.begin(), Found.end());
	Session.SetSelection(Selected);

	const ImVec2 From(ImageOrigin.x + Min.x, ImageOrigin.y + Min.y);
	const ImVec2 To(ImageOrigin.x + Max.x, ImageOrigin.y + Max.y);
	ImGui::GetWindowDrawList()->AddRectFilled(From, To, IM_COL32(90, 160, 255, 40));
	ImGui::GetWindowDrawList()->AddRect(From, To, IM_COL32(120, 180, 255, 220));
}

void FViewportPanel::ClickScene(FEditorSession& Session, FRenderer& Renderer, const FRenderView& View)
{
	const ImGuiIO& Io = ImGui::GetIO();
	const glm::vec2 Pixel = glm::vec2(Io.MousePos.x, Io.MousePos.y) - ImageOrigin;
	const FScene& Scene = Session.GetScene();
	const FEntity Picked = Renderer.Pick(Scene, View, glm::uvec2(ImageSize), Pixel);
	const bool bAdds = Io.KeyCtrl || Io.KeyShift;
	bSelectOnRelease = false;
	if (bAdds)
	{
		if (!Picked.IsNull() && (Io.KeyCtrl || !Session.IsSelected(Picked)))
		{
			Session.ToggleSelected(Picked);
		}
	}
	else if (!Picked.IsNull() && !HasPlaceInWorld(Scene, Picked) && Session.IsSelected(Picked))
	{
		// All that are selected may be about to be dragged. If they are not, this one is meant.
		bSelectOnRelease = true;
	}
	else
	{
		Session.Select(Picked);
	}

	// The gizmo moves those in the world.
	if (Session.IsSelected(Picked) && !HasPlaceInWorld(Scene, Picked))
	{
		DragMode = EDragMode::Widget;
		DraggedWidgets.clear();
		for (FEntity Root : Session.GetSelectedRoots())
		{
			if (!HasPlaceInWorld(Scene, Root))
			{
				DraggedWidgets.push_back({Root, Scene.GetRegistry().GetComponent<FWidgetComponent>(Root).Position});
			}
		}
		return;
	}
	DragMode = EDragMode::Box;
	BoxStart = Pixel;
	SelectedBeforeBox = Session.GetSelectedEntities();
}

void FViewportPanel::MoveSelection(FEditorSession& Session, const FRenderView& View)
{
	const FScene& Scene = Session.GetScene();
	const FEntity Pivot = Session.GetSelectedRoot();
	if (!Gizmo.IsUsing())
	{
		GizmoStart.clear();
	}
	if (!HasPlaceInWorld(Scene, Pivot))
	{
		return;
	}
	const glm::mat4 Before = Scene.GetWorldMatrix(Pivot);
	glm::mat4 World = Before;
	if (!Gizmo.Manipulate(View, ImageOrigin, ImageSize, World, ImGui::GetIO().KeyCtrl))
	{
		return;
	}
	if (GizmoStart.empty())
	{
		// Where all are when the drag begins, the pivot first: from there, small errors do not add up.
		GizmoStart.push_back({Pivot, Before});
		for (FEntity Root : Session.GetSelectedRoots())
		{
			if (Root != Pivot && HasPlaceInWorld(Scene, Root))
			{
				GizmoStart.push_back({Root, Scene.GetWorldMatrix(Root)});
			}
		}
	}
	Session.SetWorldMatrix(Pivot, World);
	for (size_t Index = 1; Index < GizmoStart.size(); ++Index)
	{
		const FGizmoStart& Other = GizmoStart[Index];
		Session.SetWorldMatrix(Other.Entity,
							   FollowGizmo(Gizmo.Operation, GizmoStart.front().World, World, Other.World));
	}
}

void FViewportPanel::Sculpt(FEditorSession& Session,
							FLandscapeSculptor& Sculptor,
							FAssetManager& Assets,
							const FRenderView& View,
							bool bHovered)
{
	if (!bHovered && DragMode != EDragMode::Sculpt)
	{
		return;
	}
	const ImGuiIO& Io = ImGui::GetIO();
	const glm::vec2 Pixel = glm::vec2(Io.MousePos.x, Io.MousePos.y) - ImageOrigin;
	const glm::vec2 Ndc(Pixel.x / ImageSize.x * 2.0f - 1.0f, 1.0f - Pixel.y / ImageSize.y * 2.0f);
	Sculptor.PointAt(Session, Camera.GetPosition(), Camera.GetRayDirection(Ndc, ImageSize.x / ImageSize.y));
	if (DragMode == EDragMode::Sculpt)
	{
		std::string Error;
		if (!Sculptor.Stroke(Session, Assets, Io.DeltaTime, Io.KeyShift, Error))
		{
			PP_LOG(Editor, Error, "The ground stays as it is: %s", Error.c_str());
			Sculptor.EndStroke();
			DragMode = EDragMode::None;
		}
	}
	DrawLines(Sculptor.GetOutline(Session), View);
}

void FViewportPanel::FrameSelection(const FEditorSession& Session, const FRenderer& Renderer)
{
	const FScene& Scene = Session.GetScene();
	std::vector<FEntity> Entities = Session.GetSelectedRoots();
	std::erase_if(Entities, [&Scene](FEntity Entity) { return !HasPlaceInWorld(Scene, Entity); });
	if (Entities.empty())
	{
		return;
	}
	// Around the meshes of the selection and its children, or a metre around entities without any.
	if (const std::optional<FBounds> Bounds = Renderer.GetWorldBounds(Scene, Scene.GetSubtrees(Entities)))
	{
		Camera.Frame(Bounds->GetCenter(), glm::length(Bounds->GetExtent()) * 0.5f);
		return;
	}
	const glm::vec3 First(Scene.GetWorldMatrix(Entities.front())[3]);
	FBounds Places{First, First};
	for (FEntity Entity : Entities)
	{
		const glm::vec3 Place(Scene.GetWorldMatrix(Entity)[3]);
		Places.Min = glm::min(Places.Min, Place);
		Places.Max = glm::max(Places.Max, Place);
	}
	Camera.Frame(Places.GetCenter(), 1.0f + glm::length(Places.GetExtent()) * 0.5f);
}

void FViewportPanel::Draw(FEditorSession& Session,
						  FRenderer& Renderer,
						  FRenderDevice& Device,
						  FAssetManager* Assets,
						  INavigationSystem* Navigation,
						  FLandscapeSculptor* Sculptor)
{
	Gizmo.BeginFrame();
	bSceneClicked = false;
	const bool bSculpts = Sculptor != nullptr && Assets != nullptr && !bSceneCamera && Sculptor->IsUsable(Session);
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
		SceneTexture =
			Device.CreateRenderTarget(Width, Height, FImGuiRenderer::GetImageFormat(TargetFormat), "Editor Viewport");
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
			if (ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				DragWidgets(Session);
				break;
			}
			if (bSelectOnRelease)
			{
				Session.Select(Renderer.Pick(Session.GetScene(),
											 Camera.GetView(),
											 glm::uvec2(Width, Height),
											 glm::vec2(Io.MousePos.x, Io.MousePos.y) - ImageOrigin));
			}
			DragMode = EDragMode::None;
			break;
		case EDragMode::Box:
			// The box is drawn and selects further down, where the view is known.
			if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				DragMode = EDragMode::None;
			}
			break;
		case EDragMode::Sculpt:
			if (!bSculpts || !ImGui::IsMouseDown(ImGuiMouseButton_Left))
			{
				if (Sculptor != nullptr)
				{
					Sculptor->EndStroke();
				}
				DragMode = EDragMode::None;
			}
			break;
	}

	// Shortcuts, unless a text field has the keyboard, a Ctrl (Cmd) shortcut is meant, or the game playing in here has
	// it.
	bFocused = ImGui::IsWindowFocused();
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
		else if (ImGui::IsKeyPressed(ImGuiKey_F, false))
		{
			FrameSelection(Session, Renderer);
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_End, false))
		{
			SnapSelectionToFloor(Session, Renderer);
		}
		else if (ImGui::IsKeyPressed(ImGuiKey_Delete, false))
		{
			Session.DestroyEntities(Session.GetSelectedEntities());
		}
		else if (bSculpts)
		{
			constexpr float Step = 1.15f;
			if (ImGui::IsKeyPressed(ImGuiKey_LeftBracket))
			{
				Sculptor->SetRadius(Sculptor->Brush.Radius / Step);
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_RightBracket))
			{
				Sculptor->SetRadius(Sculptor->Brush.Radius * Step);
			}
			else if (ImGui::IsKeyPressed(ImGuiKey_Escape, false) && DragMode == EDragMode::None)
			{
				Sculptor->bActive = false;
			}
		}
	}

	// Before the toolbar, which is over the lines.
	FRenderView View = Camera.GetView();
	if (!bSceneCamera)
	{
		ShowEntityVisuals(Session.GetScene(), Session.GetSelectedEntities(), Renderer, View);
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
	View.bWorkLight = bWorkLight && !bSceneCamera;
	if (!bSceneCamera && !bSculpts)
	{
		MoveSelection(Session, View);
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
		else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left) && bSculpts)
		{
			DragMode = EDragMode::Sculpt;
		}
		else if (ImGui::IsMouseClicked(ImGuiMouseButton_Left))
		{
			ClickScene(Session, Renderer, View);
		}
		// While flying, the wheel changes the speed instead.
		if (DragMode != EDragMode::Look && Io.MouseWheel != 0.0f)
		{
			Camera.Zoom(Io.MouseWheel);
		}
	}

	if (!bSceneCamera)
	{
		if (DragMode == EDragMode::Box)
		{
			DragBox(Session, Renderer, View);
		}
		if (bSculpts)
		{
			Sculpt(Session, *Sculptor, *Assets, View, bHovered);
		}
		// Things dropped here are placed where the mouse points.
		AcceptDrops(Session, Renderer, Assets, glm::vec2(Origin.x, Origin.y));
	}

	// Once the selection is what it will be in this frame.
	const std::vector<FEntity> Selected = Session.GetSelectedEntities();
	View.Outlined = Session.GetScene().GetSubtrees(Selected);
	// The frame of a widget is enough: those of the widgets in it would only clutter it.
	const std::unordered_set<FEntity> Framed(Selected.begin(), Selected.end());
	const FRegistry& Registry = Session.GetScene().GetRegistry();
	std::erase_if(View.Outlined,
				  [&](FEntity Entity)
				  { return !Framed.contains(Entity) && Registry.HasComponent<FWidgetComponent>(Entity); });
	if (bSculpts)
	{
		// Around the ground it would only be in the way.
		View.Outlined.clear();
	}
	if (!bSceneCamera)
	{
		if (Navigation != nullptr &&
			(bShowNavMesh ||
			 std::any_of(Selected.begin(),
						 Selected.end(),
						 [&](FEntity Entity) { return Registry.HasComponent<FNavMeshBoundsComponent>(Entity); })))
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
