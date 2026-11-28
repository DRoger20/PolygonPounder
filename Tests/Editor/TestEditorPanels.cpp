#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"

#include <doctest/doctest.h>

#include <imgui.h>

#include <functional>

namespace
{
/**
 * An ImGui context without a renderer or window, for driving panels headless: frames are built and ended, but
 * nothing is drawn. Input is queued on the IO before a frame.
 */
struct FHeadlessImGui
{
	FHeadlessImGui()
	{
		Context = ImGui::CreateContext();
		ImGuiIO& Io = ImGui::GetIO();
		Io.IniFilename = nullptr;
		Io.DisplaySize = ImVec2(1280.0f, 720.0f);
		// Claims texture support so the font atlas waits for a renderer that never comes, instead of asserting.
		Io.BackendFlags |= ImGuiBackendFlags_RendererHasTextures;
	}

	~FHeadlessImGui() { ImGui::DestroyContext(Context); }

	FHeadlessImGui(const FHeadlessImGui&) = delete;
	FHeadlessImGui& operator=(const FHeadlessImGui&) = delete;

	void Frame(const std::function<void()>& Draw)
	{
		ImGui::GetIO().DeltaTime = 1.0f / 60.0f;
		ImGui::NewFrame();
		Draw();
		ImGui::Render();
	}

	ImGuiContext* Context = nullptr;
};

FTypeRegistry MakeTypes()
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	return Types;
}
} // namespace

TEST_CASE("The hierarchy panel draws nested entities and deletes the selection with the Delete key")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Parent = Session.CreateEntity("Parent");
	const FEntity Child = Session.CreateEntity("Child", Parent);
	Session.CreateEntity("Grandchild", Child);
	const FEntity Other = Session.CreateEntity("Other");
	Session.Select(Child);

	FHeadlessImGui Ui;
	Ui.Frame(
		[&Session]
		{
			ImGui::SetNextWindowFocus();
			DrawHierarchyPanel(Session, nullptr);
		});
	CHECK(Session.GetScene().GetRegistry().IsValid(Child));

	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, true);
	Ui.Frame([&Session] { DrawHierarchyPanel(Session, nullptr); });
	ImGui::GetIO().AddKeyEvent(ImGuiKey_Delete, false);
	Ui.Frame([&Session] { DrawHierarchyPanel(Session, nullptr); });

	CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(Child));
	CHECK(Session.GetScene().GetRegistry().IsValid(Parent));
	CHECK(Session.GetScene().GetRegistry().IsValid(Other));
	CHECK(Session.GetSelection().IsNull());
}

TEST_CASE("The inspector draws every engine component and every kind of script field")
{
	const FTypeRegistry Types = MakeTypes();
	const std::filesystem::path Root = std::filesystem::temp_directory_path();
	FAssetManager Assets(Root);
	FEditorSession Session(Types, &Assets);
	const FEntity Target = Session.CreateEntity("Target");
	const FEntity Entity = Session.CreateEntity("Everything");
	FRegistry& Registry = Session.GetScene().GetRegistry();
	for (const std::unique_ptr<FComponentTypeInfo>& Type : Types.GetComponentTypes())
	{
		Session.AddComponent(Entity, *Type);
	}
	FScriptEntry Entry;
	Entry.ClassName = "Game.Everything";
	Entry.Fields = {
		{"Bool", FDynamicValue(true)},
		{"Int", FDynamicValue(int32(-3))},
		{"UInt", FDynamicValue(uint32(3))},
		{"Float", FDynamicValue(1.5f)},
		{"Vec2", FDynamicValue(glm::vec2(1.0f))},
		{"Vec3", FDynamicValue(glm::vec3(1.0f))},
		{"Vec4", FDynamicValue(glm::vec4(1.0f))},
		{"Quat", FDynamicValue(glm::quat(1.0f, 0.0f, 0.0f, 0.0f))},
		{"String", FDynamicValue(std::string("Text"))},
		{"Entity", FDynamicValue(Target)},
		{"MissingEntity", FDynamicValue(FEntity{4000, 1})},
		{"Asset", FDynamicValue(FAssetRef{EAssetType::Sound, InvalidAssetId})},
	};
	Registry.GetComponent<FScriptComponent>(Entity).Scripts.push_back(Entry);
	Registry.GetComponent<FScriptComponent>(Entity).Scripts.emplace_back();

	FHeadlessImGui Ui;
	Session.Select(Entity);
	const FEditorSession& ConstSession = Session;
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Ui.Frame([&Session, &Assets] { DrawInspectorPanel(Session, &Assets); });
		Ui.Frame([&Session] { DrawInspectorPanel(Session, nullptr); });
	}
	// Drawing alone changes nothing.
	CHECK(Registry.GetComponent<FScriptComponent>(Entity).Scripts.size() == 2);
	CHECK(Registry.GetComponent<FScriptComponent>(Entity).Scripts[0] == Entry);
	CHECK(ConstSession.GetScene().GetRegistry().IsValid(Entity));

	Session.Select(NullEntity);
	Ui.Frame([&Session, &Assets] { DrawInspectorPanel(Session, &Assets); });
}

TEST_CASE("The log and content panels draw without input changing anything")
{
	FEditorLog Log;
	for (int32 Index = 0; Index < 200; ++Index)
	{
		Log.Add(Index % 2 == 0 ? ELogVerbosity::Error : ELogVerbosity::Log, "Test", "Line " + std::to_string(Index));
	}
	FContentBrowser Browser(std::filesystem::path(PP_TEST_DATA_DIR));
	REQUIRE_FALSE(Browser.GetEntries().empty());

	FHeadlessImGui Ui;
	std::optional<std::filesystem::path> SceneToOpen;
	for (int32 Frame = 0; Frame < 3; ++Frame)
	{
		Ui.Frame(
			[&]
			{
				DrawLogPanel(Log);
				SceneToOpen = Browser.Draw();
			});
	}
	CHECK(Log.GetNumLines() == 200);
	CHECK_FALSE(SceneToOpen.has_value());
	CHECK(Browser.GetFolder().empty());
}

TEST_CASE("EditorInputText edits a std::string of any length")
{
	FHeadlessImGui Ui;
	std::string Text = "Hello";
	bool bChanged = false;
	const auto Draw = [&](bool bFocus)
	{
		ImGui::Begin("Text");
		if (bFocus)
		{
			ImGui::SetKeyboardFocusHere();
		}
		bChanged |= EditorInputText("##Text", Text);
		ImGui::End();
	};
	// Focus is requested in one frame and the field becomes active in the next.
	Ui.Frame([&] { Draw(true); });
	Ui.Frame([&] { Draw(false); });
	CHECK_FALSE(bChanged);

	const std::string Long(300, 'x');
	ImGui::GetIO().AddInputCharactersUTF8(Long.c_str());
	Ui.Frame([&] { Draw(false); });
	Ui.Frame([&] { Draw(false); });
	CHECK(bChanged);
	// Focusing from code may select the old text, so typing replaces it or appends to it.
	CHECK(Text.size() >= Long.size());
	CHECK(Text.find(Long) != std::string::npos);
}
