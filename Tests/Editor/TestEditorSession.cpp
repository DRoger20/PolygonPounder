#include "Core/Animation.h"
#include "Core/AssetManager.h"
#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Log.h"
#include "Editor/EditorCamera.h"
#include "Editor/EditorLog.h"
#include "Editor/EditorPanels.h"
#include "Editor/EditorSession.h"

#include <doctest/doctest.h>

#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/quaternion.hpp>

#include <fstream>
#include <memory>
#include <utility>

namespace
{
FTypeRegistry MakeTypes()
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);
	return Types;
}

std::string GetName(const FScene& Scene, FEntity Entity)
{
	const FNameComponent* Name = Scene.GetRegistry().FindComponent<FNameComponent>(Entity);
	return Name != nullptr ? Name->Name : std::string();
}

/** A fresh, empty directory under the system temp directory, removed again when the test ends. */
struct FScopedTempDir
{
	explicit FScopedTempDir(const char* Name) : Path(std::filesystem::temp_directory_path() / Name)
	{
		std::filesystem::remove_all(Path);
		std::filesystem::create_directories(Path);
	}

	~FScopedTempDir()
	{
		std::error_code Error;
		std::filesystem::remove_all(Path, Error);
	}

	FScopedTempDir(const FScopedTempDir&) = delete;
	FScopedTempDir& operator=(const FScopedTempDir&) = delete;

	std::filesystem::path Path;
};

void WriteFile(const std::filesystem::path& Path, const char* Text)
{
	std::ofstream File(Path, std::ios::binary | std::ios::trunc);
	File << Text;
}

bool Near(const glm::vec3& A, const glm::vec3& B, float Tolerance = 1e-4f)
{
	return glm::all(glm::lessThanEqual(glm::abs(A - B), glm::vec3(Tolerance)));
}
} // namespace

// ---- Session ----

TEST_CASE("A new session has an empty, unmodified scene without a file or selection")
{
	const FTypeRegistry Types = MakeTypes();
	const FEditorSession Session(Types);
	CHECK(Session.GetScene().GetRegistry().Num() == 0);
	CHECK(Session.GetSelection().IsNull());
	CHECK_FALSE(Session.IsModified());
	CHECK(Session.GetScenePath().empty());
}

TEST_CASE("Creating entities selects them, under a parent when one is given")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Parent = Session.CreateEntity("Parent");
	CHECK(Session.GetSelection() == Parent);
	CHECK(Session.IsModified());

	const FEntity Child = Session.CreateEntity("Child", Parent);
	CHECK(Session.GetSelection() == Child);
	CHECK(Session.GetScene().GetParent(Child) == Parent);
	CHECK(GetName(Session.GetScene(), Child) == "Child");

	// An invalid parent creates a root.
	const FEntity Root = Session.CreateEntity("Root", FEntity{1234, 0});
	CHECK(Session.GetScene().GetParent(Root).IsNull());
}

TEST_CASE("The selection is always a valid entity")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Entity = Session.CreateEntity();
	Session.Select(FEntity{999, 3});
	CHECK(Session.GetSelection().IsNull());

	Session.Select(Entity);
	// Destroyed behind the session's back: the selection reads as empty.
	Session.GetScene().DestroyEntity(Entity);
	CHECK(Session.GetSelection().IsNull());
}

TEST_CASE("Destroying an entity clears the selection when it was the entity or a descendant")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Parent = Session.CreateEntity("Parent");
	const FEntity Child = Session.CreateEntity("Child", Parent);
	const FEntity Other = Session.CreateEntity("Other");

	Session.Select(Other);
	Session.DestroyEntity(Child);
	CHECK(Session.GetSelection() == Other);

	const FEntity Grandchild = Session.CreateEntity("Grandchild", Session.CreateEntity("Child", Parent));
	CHECK(Session.GetSelection() == Grandchild);
	Session.DestroyEntity(Parent);
	CHECK(Session.GetSelection().IsNull());
	CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(Grandchild));
	CHECK(Session.GetScene().GetRegistry().IsValid(Other));

	// Destroying an invalid entity changes nothing.
	const FEditorSession& ConstSession = Session;
	Session.DestroyEntity(Parent);
	CHECK(ConstSession.GetScene().GetRegistry().Num() == 1);
}

TEST_CASE("Duplicating copies a subtree next to the original, with references pointing into the copy")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	FScene& Scene = Session.GetScene();
	const FEntity Root = Session.CreateEntity("Root");
	const FEntity Original = Session.CreateEntity("Crate", Root);
	const FEntity Lid = Session.CreateEntity("Lid", Original);
	Scene.GetRegistry().GetComponent<FTransformComponent>(Original).Position = glm::vec3(1.0f, 2.0f, 3.0f);
	// A script field referencing the lid: in the copy it must reference the copied lid.
	FScriptEntry Entry;
	Entry.ClassName = "Game.Lid";
	Entry.Fields.push_back({"Target", FDynamicValue(Lid)});
	Scene.GetRegistry().AddComponent<FScriptComponent>(Original).Scripts.push_back(Entry);

	const FEntity Copy = Session.DuplicateEntity(Original);
	REQUIRE_FALSE(Copy.IsNull());
	CHECK(Copy != Original);
	CHECK(Session.GetSelection() == Copy);
	CHECK(Scene.GetParent(Copy) == Root);
	CHECK(GetName(Scene, Copy) == "Crate");
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Copy).Position == glm::vec3(1.0f, 2.0f, 3.0f));
	REQUIRE(Scene.GetChildren(Copy).size() == 1);
	const FEntity CopiedLid = Scene.GetChildren(Copy).front();
	CHECK(CopiedLid != Lid);
	const FScriptComponent& Scripts = Scene.GetRegistry().GetComponent<FScriptComponent>(Copy);
	REQUIRE(Scripts.Scripts.size() == 1);
	REQUIRE(Scripts.Scripts[0].Fields.size() == 1);
	CHECK(std::get<FEntity>(Scripts.Scripts[0].Fields[0].Value) == CopiedLid);

	CHECK(Session.DuplicateEntity(FEntity{777, 0}).IsNull());
}

TEST_CASE("Reparenting refuses cycles and keeps the scene unchanged then")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity A = Session.CreateEntity("A");
	const FEntity B = Session.CreateEntity("B", A);
	Session.SaveSceneAs(std::filesystem::temp_directory_path() / "pp_editor_reparent.scene.json");
	CHECK_FALSE(Session.IsModified());

	FLog::SetSink([](ELogVerbosity, const char*, const std::string&) {});
	CHECK_FALSE(Session.SetParent(A, B));
	FLog::SetSink(nullptr);
	CHECK_FALSE(Session.IsModified());
	CHECK(Session.GetScene().GetParent(B) == A);

	CHECK(Session.SetParent(B, NullEntity));
	CHECK(Session.GetScene().GetParent(B).IsNull());
	CHECK(Session.IsModified());
	std::filesystem::remove(std::filesystem::temp_directory_path() / "pp_editor_reparent.scene.json");
}

TEST_CASE("Reparenting keeps the place under the parent, or in the world when asked to")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Character = Session.CreateEntity("Character");
	const FEntity Tag = Session.CreateEntity("Tag");
	const auto GetTransform = [&Session](FEntity Entity) -> FTransformComponent&
	{ return Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Entity); };
	GetTransform(Character).Position = glm::vec3(5.0f, 1.0f, 0.0f);
	GetTransform(Character).Scale = glm::vec3(2.0f);
	GetTransform(Tag).Position = glm::vec3(5.0f, 4.0f, 0.0f);
	Session.MarkModified("Move");

	REQUIRE(Session.SetParent(Tag, Character, true));
	CHECK(glm::distance(GetTransform(Tag).Position, glm::vec3(0.0f, 1.5f, 0.0f)) < 1e-5f);
	CHECK(glm::distance(GetTransform(Tag).Scale, glm::vec3(0.5f)) < 1e-5f);
	CHECK(glm::distance(glm::vec3(Session.GetScene().GetWorldMatrix(Tag)[3]), glm::vec3(5.0f, 4.0f, 0.0f)) < 1e-5f);
	// It is one step, and undoing it puts the entity back where it was.
	CHECK(Session.GetUndoDescription() == "Reparent");
	REQUIRE(Session.Undo());
	const FEntity Back = Session.GetScene().FindEntityByName("Tag");
	CHECK(Session.GetScene().GetParent(Back).IsNull());
	CHECK(GetTransform(Back).Position == glm::vec3(5.0f, 4.0f, 0.0f));

	REQUIRE(Session.SetParent(Back, Session.GetScene().FindEntityByName("Character")));
	CHECK(GetTransform(Back).Position == glm::vec3(5.0f, 4.0f, 0.0f));
	// Below one scaled to nothing there is no such place: it keeps the local one.
	const FEntity Flat = Session.CreateEntity("Flat");
	GetTransform(Flat).Scale = glm::vec3(0.0f);
	REQUIRE(Session.SetParent(Back, NullEntity));
	REQUIRE(Session.SetParent(Back, Flat, true));
	CHECK(GetTransform(Back).Position == glm::vec3(5.0f, 4.0f, 0.0f));
}

TEST_CASE("Setting a world matrix moves an entity under its parent")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	FScene& Scene = Session.GetScene();
	const FEntity Parent = Session.CreateEntity("Parent");
	FTransformComponent& ParentTransform = Scene.GetRegistry().GetComponent<FTransformComponent>(Parent);
	ParentTransform.Position = glm::vec3(1.0f, 2.0f, 3.0f);
	ParentTransform.Rotation = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
	ParentTransform.Scale = glm::vec3(2.0f);
	const FEntity Child = Session.CreateEntity("Child", Parent);
	Session.SaveSceneAs(std::filesystem::temp_directory_path() / "pp_editor_world.scene.json");

	FTransformComponent Target;
	Target.Position = glm::vec3(-4.0f, 0.5f, 7.0f);
	Target.Rotation = glm::angleAxis(glm::radians(30.0f), glm::vec3(1.0f, 0.0f, 0.0f));
	Target.Scale = glm::vec3(1.0f, 3.0f, 1.0f);
	REQUIRE(Session.SetWorldMatrix(Child, Target.GetLocalMatrix()));
	CHECK(Session.IsModified());
	const glm::mat4 World = Scene.GetWorldMatrix(Child);
	const glm::mat4 Expected = Target.GetLocalMatrix();
	for (int32 Column = 0; Column < 4; ++Column)
	{
		CHECK(Near(glm::vec3(World[Column]), glm::vec3(Expected[Column])));
	}
	// Stored relative to the parent, which is unchanged.
	CHECK(Near(Scene.GetRegistry().GetComponent<FTransformComponent>(Child).Scale, glm::vec3(0.5f, 1.5f, 0.5f)));
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Parent).Position == glm::vec3(1.0f, 2.0f, 3.0f));

	// A root takes the matrix as its local transform.
	REQUIRE(Session.SetWorldMatrix(Parent, Target.GetLocalMatrix()));
	CHECK(Near(Scene.GetRegistry().GetComponent<FTransformComponent>(Parent).Position, Target.Position));

	// What is attached to a bone is placed relative to that, wherever it is now.
	std::vector<FSkeletonBone> Bones(1);
	Bones[0].Name = "Hand";
	Bones[0].Rest.Position = glm::vec3(0.0f, 1.0f, 0.0f);
	FAnimationLibrary Library;
	Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Parent).SkeletonId =
		Library.AddSkeleton(FSkeleton(std::move(Bones)));
	Scene.GetRegistry().AddComponent<FBoneAttachmentComponent>(Child).Bone = "Hand";
	Library.UpdatePoses(Scene);
	const glm::mat4 InHand = Target.GetLocalMatrix() * glm::translate(glm::mat4(1.0f), glm::vec3(0.5f, 1.0f, 0.0f));
	REQUIRE(Session.SetWorldMatrix(Child, InHand));
	CHECK(Near(Scene.GetRegistry().GetComponent<FTransformComponent>(Child).Position, glm::vec3(0.5f, 0.0f, 0.0f)));
	CHECK(Near(glm::vec3(Scene.GetWorldMatrix(Child)[3]), glm::vec3(InHand[3])));

	// Unusable matrices and invalid entities change nothing.
	const FTransformComponent Before = Scene.GetRegistry().GetComponent<FTransformComponent>(Child);
	CHECK_FALSE(Session.SetWorldMatrix(Child, glm::mat4(0.0f)));
	CHECK(Scene.GetRegistry().GetComponent<FTransformComponent>(Child).Position == Before.Position);
	CHECK_FALSE(Session.SetWorldMatrix(FEntity{321, 0}, glm::mat4(1.0f)));
	std::filesystem::remove(std::filesystem::temp_directory_path() / "pp_editor_world.scene.json");
}

TEST_CASE("An entity can be moved under a parent of any size and rotation")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	FScene& Scene = Session.GetScene();
	const FEntity Parent = Session.CreateEntity("Parent");
	const FEntity Child = Session.CreateEntity("Child", Parent);
	const glm::mat4 Target = glm::translate(glm::mat4(1.0f), glm::vec3(1.0f, 2.0f, 3.0f));
	int32 NumRefused = 0;
	for (int32 Index = 1; Index <= 500; ++Index)
	{
		// Most of these have no exact inverse, and that must not matter.
		FTransformComponent& Transform = Scene.GetRegistry().GetComponent<FTransformComponent>(Parent);
		const float Number = static_cast<float>(Index);
		Transform.Scale = glm::vec3(0.07f * Number, 0.13f * Number, 0.11f * Number);
		Transform.Rotation = glm::angleAxis(0.1f * Number, glm::normalize(glm::vec3(1.0f, 2.0f, 3.0f)));
		NumRefused += Session.SetWorldMatrix(Child, Target) ? 0 : 1;
	}
	CHECK(NumRefused == 0);
	CHECK(Near(glm::vec3(Scene.GetWorldMatrix(Child)[3]), glm::vec3(1.0f, 2.0f, 3.0f)));
}

TEST_CASE("Renaming sets the name, adding a name component if needed")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Entity = Session.CreateEntity("Old");
	CHECK(Session.RenameEntity(Entity, "New"));
	CHECK(GetName(Session.GetScene(), Entity) == "New");

	Session.GetScene().GetRegistry().RemoveComponent<FNameComponent>(Entity);
	CHECK(Session.RenameEntity(Entity, "Again"));
	CHECK(GetName(Session.GetScene(), Entity) == "Again");
	CHECK_FALSE(Session.RenameEntity(FEntity{55, 0}, "Nobody"));
}

TEST_CASE("Components are added and removed through reflection, but the transform stays")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Entity = Session.CreateEntity();
	const FComponentTypeInfo* Light = Types.FindComponentType("DirectionalLight");
	const FComponentTypeInfo* Transform = Types.FindComponentType("Transform");
	REQUIRE(Light != nullptr);
	REQUIRE(Transform != nullptr);
	FRegistry& Registry = Session.GetScene().GetRegistry();

	CHECK(Session.AddComponent(Entity, *Light));
	CHECK(Registry.HasComponent<FDirectionalLightComponent>(Entity));
	// Adding again keeps the existing component and its values.
	Registry.GetComponent<FDirectionalLightComponent>(Entity).Intensity = 7.0f;
	CHECK(Session.AddComponent(Entity, *Light));
	CHECK(Registry.GetComponent<FDirectionalLightComponent>(Entity).Intensity == 7.0f);

	CHECK(Session.RemoveComponent(Entity, *Light));
	CHECK_FALSE(Registry.HasComponent<FDirectionalLightComponent>(Entity));
	CHECK(Session.RemoveComponent(Entity, *Light));

	CHECK_FALSE(Session.RemoveComponent(Entity, *Transform));
	CHECK(Registry.HasComponent<FTransformComponent>(Entity));

	CHECK_FALSE(Session.AddComponent(FEntity{42, 0}, *Light));
	CHECK_FALSE(Session.RemoveComponent(FEntity{42, 0}, *Light));
}

TEST_CASE("Scenes are saved, reopened and replaced by new ones")
{
	const FTypeRegistry Types = MakeTypes();
	const FScopedTempDir Dir("pp_editor_session_files");
	const std::filesystem::path File = Dir.Path / "Level.scene.json";

	FEditorSession Session(Types);
	CHECK_FALSE(Session.SaveScene());
	const FEntity Parent = Session.CreateEntity("Parent");
	Session.CreateEntity("Child", Parent);
	REQUIRE(Session.SaveSceneAs(File));
	CHECK(Session.GetScenePath() == File);
	CHECK_FALSE(Session.IsModified());

	Session.RenameEntity(Parent, "Renamed");
	CHECK(Session.IsModified());
	REQUIRE(Session.SaveScene());
	CHECK_FALSE(Session.IsModified());

	Session.NewScene();
	CHECK(Session.GetScene().GetRegistry().Num() == 0);
	CHECK(Session.GetScenePath().empty());

	std::string Error;
	std::vector<std::string> Warnings;
	REQUIRE(Session.OpenScene(File, Error, Warnings));
	CHECK(Warnings.empty());
	CHECK(Session.GetScenePath() == File);
	CHECK_FALSE(Session.IsModified());
	const FScene& Scene = Session.GetScene();
	CHECK(Scene.GetRegistry().Num() == 2);
	bool bFoundRenamed = false;
	Scene.GetRegistry().ForEach<FNameComponent>(
		[&](FEntity Entity, const FNameComponent& Name)
		{
			if (Name.Name == "Renamed")
			{
				bFoundRenamed = true;
				CHECK(Scene.GetChildren(Entity).size() == 1);
			}
		});
	CHECK(bFoundRenamed);

	CHECK_FALSE(Session.SaveSceneAs(Dir.Path / "Missing" / "Folder.scene.json"));
	CHECK(Session.GetScenePath() == File);
}

TEST_CASE("A scene that fails to open leaves the current one, and warnings are reported")
{
	const FTypeRegistry Types = MakeTypes();
	const FScopedTempDir Dir("pp_editor_session_open");
	FEditorSession Session(Types);
	const FEntity Entity = Session.CreateEntity("Keep");

	std::string Error;
	std::vector<std::string> Warnings;
	WriteFile(Dir.Path / "Broken.scene.json", "{ \"Format\": \"Something else\" }");
	CHECK_FALSE(Session.OpenScene(Dir.Path / "Broken.scene.json", Error, Warnings));
	CHECK_FALSE(Error.empty());
	CHECK_FALSE(Session.OpenScene(Dir.Path / "Missing.scene.json", Error, Warnings));
	CHECK(Session.GetScene().GetRegistry().IsValid(Entity));
	CHECK(Session.IsModified());

	WriteFile(Dir.Path / "Odd.scene.json",
			  "{ \"Format\": \"PolygonPounderScene\", \"Version\": 2, \"Entities\": ["
			  "{ \"Id\": 0, \"Name\": \"A\", \"Components\": { \"NoSuchComponent\": {} } } ] }");
	REQUIRE(Session.OpenScene(Dir.Path / "Odd.scene.json", Error, Warnings));
	CHECK(Warnings.size() == 1);
	// Entity ids start over in the new scene, so compare by name.
	std::vector<std::string> Names;
	Session.GetScene().GetRegistry().ForEach<FNameComponent>([&Names](FEntity, const FNameComponent& Name)
															 { Names.push_back(Name.Name); });
	CHECK(Names == std::vector<std::string>{"A"});
}

TEST_CASE("Prefabs are instantiated under a parent and their first root is selected")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Parent = Session.CreateEntity("Shelf");
	Session.MarkModified();

	std::string Error;
	std::vector<std::string> Warnings;
	const std::optional<FJson> Crate =
		LoadJsonFile(std::filesystem::path(PP_TEST_DATA_DIR) / "Prefabs" / "Crate.prefab.json");
	REQUIRE(Crate.has_value());
	const FEntity Instance = Session.InstantiatePrefab(*Crate, Parent, Error, Warnings);
	REQUIRE_FALSE(Instance.IsNull());
	CHECK(Session.GetSelection() == Instance);
	CHECK(Session.GetScene().GetParent(Instance) == Parent);
	CHECK(GetName(Session.GetScene(), Instance) == "Crate");
	CHECK(Session.GetScene().GetChildren(Instance).size() == 1);

	const FEntity AtRoot = Session.InstantiatePrefab(*Crate, NullEntity, Error, Warnings);
	CHECK(Session.GetScene().GetParent(AtRoot).IsNull());
	CHECK(Session.GetUndoDescription() == "Instantiate Prefab");

	// A document that is not a scene adds nothing and records no step.
	const size_t NumEntities = Session.GetScene().GetRegistry().Num();
	CHECK(Session.InstantiatePrefab(FJson{{"Format", "Something else"}}, NullEntity, Error, Warnings).IsNull());
	CHECK_FALSE(Error.empty());
	CHECK(Session.GetScene().GetRegistry().Num() == NumEntities);
	CHECK(Session.GetSelection() == AtRoot);
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == NumEntities - 2);
}

TEST_CASE("Files are instantiated from prefabs as they are, and from models in the project as a node hierarchy")
{
	const FTypeRegistry Types = MakeTypes();
	const std::filesystem::path Root = std::filesystem::temp_directory_path() / "pp_test_session_models";
	std::filesystem::remove_all(Root);
	std::filesystem::create_directories(Root / "Models");
	std::ofstream(Root / "Models" / "Pair.obj") << "o Left\nv 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n"
												   "o Right\nv 2 0 0\nv 3 0 0\nv 2 1 0\nf 4 5 6\nl 4 5\n";
	FAssetManager Assets(Root);
	Assets.Register(EAssetType::Mesh, "builtin:Cube", 7);
	uint32 NextPartId = 100;
	Assets.SetPartLoader(EAssetType::Mesh,
						 [&NextPartId](const std::filesystem::path&, std::string_view) { return NextPartId++; });
	FEditorSession Session(Types, &Assets);
	const FEntity Shelf = Session.CreateEntity("Shelf");

	std::string Error;
	std::vector<std::string> Warnings;
	const FEntity Pair = Session.InstantiateFile(Root, Root / "Models" / "Pair.obj", Shelf, Error, Warnings);
	REQUIRE_MESSAGE(!Pair.IsNull(), Error);
	CHECK(Error.empty());
	// The import's warning comes through.
	CHECK(Warnings ==
		  std::vector<std::string>{"Pair.obj: skipped 1 points and lines (faces with fewer than three corners)"});
	CHECK(Session.GetSelection() == Pair);
	CHECK(Session.GetScene().GetParent(Pair) == Shelf);
	CHECK(GetName(Session.GetScene(), Pair) == "Pair");
	REQUIRE(Session.GetScene().GetChildren(Pair).size() == 2);
	const FEntity Right = Session.GetScene().GetChildren(Pair)[1];
	CHECK(GetName(Session.GetScene(), Right) == "Right");
	const FMeshRendererComponent& Mesh = Session.GetScene().GetRegistry().GetComponent<FMeshRendererComponent>(Right);
	CHECK(Assets.GetAssetPath(EAssetType::Mesh, Mesh.MeshId) == "Models/Pair.obj#Right");
	CHECK(Session.GetUndoDescription() == "Instantiate Prefab");

	const FEntity Crate = Session.InstantiateFile(
		Root, std::filesystem::path(PP_TEST_DATA_DIR) / "Prefabs" / "Crate.prefab.json", NullEntity, Error, Warnings);
	CHECK(GetName(Session.GetScene(), Crate) == "Crate");

	// Models outside the project and missing files change nothing.
	const size_t NumEntities = Session.GetScene().GetRegistry().Num();
	const std::string Description = Session.GetUndoDescription();
	CHECK(Session.InstantiateFile(Root / "Models" / "Inside", Root / "Models" / "Pair.obj", NullEntity, Error, Warnings)
			  .IsNull());
	CHECK(Error.find("inside the project") != std::string::npos);
	CHECK(Session.InstantiateFile(Root, Root / "Models" / "Missing.obj", NullEntity, Error, Warnings).IsNull());
	CHECK(Error.find("Cannot read") != std::string::npos);
	CHECK(Session.GetScene().GetRegistry().Num() == NumEntities);
	CHECK(Session.GetUndoDescription() == Description);
	std::filesystem::remove_all(Root);
}

// ---- Undo ----

TEST_CASE("Undo and redo step through edits, restoring names, hierarchy and selection")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	CHECK_FALSE(Session.CanUndo());
	CHECK_FALSE(Session.CanRedo());
	CHECK(Session.GetUndoDescription().empty());

	const FEntity Parent = Session.CreateEntity("Parent");
	Session.CreateEntity("Child", Parent);
	CHECK(Session.CanUndo());
	CHECK(Session.GetUndoDescription() == "Create Entity");
	CHECK(Session.GetScene().GetRegistry().Num() == 2);

	// Undoing the child's creation selects what was selected before it: the parent.
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 1);
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Parent");
	CHECK(Session.CanRedo());
	CHECK(Session.GetRedoDescription() == "Create Entity");

	REQUIRE(Session.Redo());
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
	const FEntity Child = Session.GetSelection();
	CHECK(GetName(Session.GetScene(), Child) == "Child");
	CHECK(GetName(Session.GetScene(), Session.GetScene().GetParent(Child)) == "Parent");

	REQUIRE(Session.Undo());
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 0);
	CHECK(Session.GetSelection().IsNull());
	CHECK_FALSE(Session.Undo());
	CHECK_FALSE(Session.CanUndo());

	// A new edit forgets what could be redone.
	REQUIRE(Session.Redo());
	Session.CreateEntity("Other");
	CHECK_FALSE(Session.CanRedo());
	CHECK_FALSE(Session.Redo());
}

TEST_CASE("Gestures stay uncommitted until Commit, which makes them one step")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	Session.CreateEntity("Mover");

	// A gizmo drag: many SetWorldMatrix calls, one step.
	for (int32 Frame = 1; Frame <= 5; ++Frame)
	{
		REQUIRE(Session.SetWorldMatrix(
			Session.GetSelection(), glm::translate(glm::mat4(1.0f), glm::vec3(static_cast<float>(Frame), 0.0f, 0.0f))));
	}
	CHECK(Session.HasUncommittedChanges());
	CHECK(Session.GetUndoDescription() == "Transform");
	Session.Commit();
	CHECK_FALSE(Session.HasUncommittedChanges());
	CHECK(Session.GetUndoDescription() == "Transform");

	REQUIRE(Session.Undo());
	const FEntity Restored = Session.GetSelection();
	CHECK(GetName(Session.GetScene(), Restored) == "Mover");
	CHECK(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Restored).Position == glm::vec3(0.0f));
	REQUIRE(Session.Redo());
	CHECK(Near(Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Session.GetSelection()).Position,
			   glm::vec3(5.0f, 0.0f, 0.0f)));

	// Undoing a gesture selects what was selected when it began.
	const FEntity Other = Session.CreateEntity("Other");
	Session.Select(Session.GetScene().FindEntityByName("Mover"));
	Session.RenameEntity(Session.GetSelection(), "Moved Again");
	Session.Select(Other);
	REQUIRE(Session.Undo());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Mover");
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().FindEntityByName("Other").IsNull());

	// An in-place edit (the inspector's) is named by its MarkModified; a value changed and changed back records
	// nothing.
	FTransformComponent& Transform =
		Session.GetScene().GetRegistry().GetComponent<FTransformComponent>(Session.GetSelection());
	Transform.Scale = glm::vec3(2.0f);
	Session.MarkModified("Edit Transform");
	Session.MarkModified("Ignored, not the first");
	CHECK(Session.GetUndoDescription() == "Edit Transform");
	Transform.Scale = glm::vec3(1.0f);
	Session.Commit();
	CHECK(Session.GetUndoDescription() == "Transform");

	// Undo with uncommitted changes commits them first and undoes them.
	Session.RenameEntity(Session.GetSelection(), "Renamed");
	REQUIRE(Session.Undo());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Mover");
	CHECK(Session.GetRedoDescription() == "Rename");

	// A one-call edit commits what is pending as its own step first.
	Session.RenameEntity(Session.GetSelection(), "Pending");
	Session.CreateEntity("Next");
	REQUIRE(Session.Undo());
	CHECK(Session.GetUndoDescription() == "Rename");
	REQUIRE(Session.Undo());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Mover");
}

TEST_CASE("Undo restores deleted entities with the references to them, and every kind of edit")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	FRegistry* Registry = &Session.GetScene().GetRegistry();
	const FEntity Target = Session.CreateEntity("Target");
	const FEntity Watcher = Session.CreateEntity("Watcher");
	FScriptEntry Entry;
	Entry.ClassName = "Game.Watch";
	Entry.Fields.push_back({"Target", FDynamicValue(Target)});
	Registry->AddComponent<FScriptComponent>(Watcher).Scripts.push_back(Entry);
	// Asset ids survive as they are, even ones no asset manager knows.
	Registry->AddComponent<FMeshRendererComponent>(Target).MeshId = 77;
	Session.MarkModified("Setup");
	Session.Commit();

	Session.DestroyEntity(Target);
	CHECK(Session.GetUndoDescription() == "Delete");
	REQUIRE(Session.Undo());
	Registry = &Session.GetScene().GetRegistry();
	const FEntity RestoredTarget = Session.GetScene().FindEntityByName("Target");
	const FEntity RestoredWatcher = Session.GetScene().FindEntityByName("Watcher");
	REQUIRE_FALSE(RestoredTarget.IsNull());
	CHECK(Registry->GetComponent<FMeshRendererComponent>(RestoredTarget).MeshId == 77);
	const FScriptComponent& Scripts = Registry->GetComponent<FScriptComponent>(RestoredWatcher);
	REQUIRE(Scripts.Scripts.size() == 1);
	CHECK(std::get<FEntity>(Scripts.Scripts[0].Fields[0].Value) == RestoredTarget);

	const FComponentTypeInfo& Light = *Types.FindComponentType("DirectionalLight");
	REQUIRE(Session.AddComponent(RestoredWatcher, Light));
	CHECK(Session.GetUndoDescription() == "Add DirectionalLight");
	REQUIRE(Session.Undo());
	CHECK_FALSE(Session.GetScene().GetRegistry().HasComponent<FDirectionalLightComponent>(
		Session.GetScene().FindEntityByName("Watcher")));

	const FEntity Copy = Session.DuplicateEntity(Session.GetScene().FindEntityByName("Target"));
	REQUIRE_FALSE(Copy.IsNull());
	CHECK(Session.GetUndoDescription() == "Duplicate");
	REQUIRE(Session.SetParent(Copy, Session.GetScene().FindEntityByName("Watcher")));
	CHECK(Session.GetUndoDescription() == "Reparent");
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetParent(Session.GetSelection()).IsNull());
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 2);

	std::string Error;
	std::vector<std::string> Warnings;
	const std::optional<FJson> Crate =
		LoadJsonFile(std::filesystem::path(PP_TEST_DATA_DIR) / "Prefabs" / "Crate.prefab.json");
	REQUIRE(Crate.has_value());
	REQUIRE_FALSE(Session.InstantiatePrefab(*Crate, NullEntity, Error, Warnings).IsNull());
	CHECK(Session.GetUndoDescription() == "Instantiate Prefab");
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
}

TEST_CASE("The modified flag follows the history: undoing back to the saved state is unmodified")
{
	const FTypeRegistry Types = MakeTypes();
	const FScopedTempDir Dir("pp_editor_undo_saved");
	FEditorSession Session(Types);
	CHECK_FALSE(Session.IsModified());
	Session.CreateEntity("A");
	CHECK(Session.IsModified());
	REQUIRE(Session.Undo());
	CHECK_FALSE(Session.IsModified());
	REQUIRE(Session.Redo());
	CHECK(Session.IsModified());

	REQUIRE(Session.SaveSceneAs(Dir.Path / "Saved.scene.json"));
	CHECK_FALSE(Session.IsModified());
	Session.CreateEntity("B");
	REQUIRE(Session.Undo());
	CHECK_FALSE(Session.IsModified());
	REQUIRE(Session.Undo());
	CHECK(Session.IsModified());

	// Saving commits what is uncommitted.
	REQUIRE(Session.Redo());
	Session.RenameEntity(Session.GetScene().FindEntityByName("A"), "Saved");
	REQUIRE(Session.SaveScene());
	CHECK_FALSE(Session.HasUncommittedChanges());
	CHECK_FALSE(Session.IsModified());
	CHECK(Session.GetUndoDescription() == "Rename");

	// New and opened scenes start without history.
	std::string Error;
	std::vector<std::string> Warnings;
	REQUIRE(Session.OpenScene(Dir.Path / "Saved.scene.json", Error, Warnings));
	CHECK_FALSE(Session.CanUndo());
	CHECK_FALSE(Session.CanRedo());
	Session.CreateEntity("C");
	Session.NewScene();
	CHECK_FALSE(Session.CanUndo());
	CHECK_FALSE(Session.IsModified());
}

TEST_CASE("Edits inside an edit group are one undo step named after the group")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	Session.CreateEntity("Before");

	Session.BeginEditGroup("Build Board");
	const FEntity Board = Session.CreateEntity("Board");
	Session.BeginEditGroup("Inner, not used");
	Session.CreateEntity("Cell", Board);
	Session.RenameEntity(Board, "Grid");
	Session.EndEditGroup();
	Session.MarkModified("Edit Transform");
	Session.Commit();
	// Nothing is recorded, and nothing can be undone, until the group ends.
	CHECK(Session.HasUncommittedChanges());
	CHECK_FALSE(Session.Undo());
	CHECK_FALSE(Session.Redo());
	Session.EndEditGroup();
	CHECK_FALSE(Session.HasUncommittedChanges());
	CHECK(Session.GetUndoDescription() == "Build Board");

	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 1);
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Before");
	REQUIRE(Session.Redo());
	CHECK(Session.GetScene().GetRegistry().Num() == 3);
	CHECK_FALSE(Session.GetScene().FindEntityByName("Grid").IsNull());
	REQUIRE(Session.Undo());
	CHECK(Session.GetUndoDescription() == "Create Entity");

	// A group without edits records nothing; one entered with pending changes commits them first.
	Session.BeginEditGroup("Empty");
	Session.EndEditGroup();
	CHECK(Session.GetUndoDescription() == "Create Entity");
	Session.RenameEntity(Session.GetScene().FindEntityByName("Before"), "Pending");
	Session.BeginEditGroup("Group");
	Session.CreateEntity("In Group");
	Session.EndEditGroup();
	CHECK(Session.GetUndoDescription() == "Group");
	REQUIRE(Session.Undo());
	CHECK(Session.GetUndoDescription() == "Rename");
}

TEST_CASE("The undo history keeps the most recent steps")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const size_t Steps = FEditorSession::MaxUndoSteps + 20;
	for (size_t Step = 0; Step < Steps; ++Step)
	{
		Session.CreateEntity("E" + std::to_string(Step));
	}
	size_t Undone = 0;
	while (Session.Undo())
	{
		++Undone;
	}
	CHECK(Undone == FEditorSession::MaxUndoSteps);
	CHECK(Session.GetScene().GetRegistry().Num() == Steps - FEditorSession::MaxUndoSteps);
}

// ---- Clipboard ----

TEST_CASE("Copied entities paste as a copy with their children, references and asset paths, as one undo step")
{
	const FTypeRegistry Types = MakeTypes();
	FAssetManager Assets(std::filesystem::temp_directory_path());
	REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Cube", 5));
	FEditorSession Session(Types, &Assets);
	FRegistry& Registry = Session.GetScene().GetRegistry();
	const FEntity Crate = Session.CreateEntity("Crate");
	const FEntity Lid = Session.CreateEntity("Lid", Crate);
	Registry.AddComponent<FMeshRendererComponent>(Crate).MeshId = 5;
	FScriptEntry Entry;
	Entry.ClassName = "Game.Crate";
	Entry.Fields.push_back({"Lid", FDynamicValue(Lid)});
	Registry.AddComponent<FScriptComponent>(Crate).Scripts.push_back(Entry);
	Session.MarkModified("Setup");
	Session.Commit();

	const std::string Text = Session.CopyEntity(Crate);
	// Asset ids travel as paths, so the text pastes into other scenes and other runs.
	CHECK(Text.find("builtin:Cube") != std::string::npos);
	CHECK(Session.CopyEntity(FEntity{404, 0}).empty());

	std::string Error;
	std::vector<std::string> Warnings;
	const FEntity Shelf = Session.CreateEntity("Shelf");
	const FEntity Pasted = Session.Paste(Text, Shelf, Error, Warnings);
	REQUIRE_FALSE(Pasted.IsNull());
	CHECK(Warnings.empty());
	FRegistry& After = Session.GetScene().GetRegistry();
	CHECK(Pasted != Crate);
	CHECK(Session.GetSelection() == Pasted);
	CHECK(Session.GetScene().GetParent(Pasted) == Shelf);
	CHECK(GetName(Session.GetScene(), Pasted) == "Crate");
	CHECK(After.GetComponent<FMeshRendererComponent>(Pasted).MeshId == 5);
	REQUIRE(Session.GetScene().GetChildren(Pasted).size() == 1);
	const FEntity PastedLid = Session.GetScene().GetChildren(Pasted).front();
	CHECK(std::get<FEntity>(After.GetComponent<FScriptComponent>(Pasted).Scripts[0].Fields[0].Value) == PastedLid);
	CHECK(Session.GetUndoDescription() == "Paste");

	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 3);

	// At the root without a parent.
	const FEntity AtRoot = Session.Paste(Text, NullEntity, Error, Warnings);
	REQUIRE_FALSE(AtRoot.IsNull());
	CHECK(Session.GetScene().GetParent(AtRoot).IsNull());
}

TEST_CASE("An entity is saved as a prefab that stands at the origin, and the scene stays as it is")
{
	const FTypeRegistry Types = MakeTypes();
	const FScopedTempDir Project("pp_session_prefabs");
	FAssetManager Assets(Project.Path);
	REQUIRE(Assets.Register(EAssetType::Mesh, "builtin:Cube", 5));
	FEditorSession Session(Types, &Assets);
	const FEntity Shelf = Session.CreateEntity("Shelf");
	const FEntity Crate = Session.CreateEntity("Crate", Shelf);
	const FEntity Lid = Session.CreateEntity("Lid", Crate);
	FRegistry& Registry = Session.GetScene().GetRegistry();
	FTransformComponent& ShelfTransform = Registry.GetComponent<FTransformComponent>(Shelf);
	ShelfTransform.Position = glm::vec3(4.0f, 1.5f, -3.0f);
	ShelfTransform.Scale = glm::vec3(2.0f);
	Registry.GetComponent<FTransformComponent>(Crate).Position = glm::vec3(1.0f, 2.0f, 3.0f);
	Registry.GetComponent<FTransformComponent>(Lid).Position = glm::vec3(0.0f, 0.5f, 0.25f);
	Registry.AddComponent<FMeshRendererComponent>(Crate).MeshId = 5;
	Session.MarkModified("Setup");
	const std::filesystem::path SceneFile = Project.Path / "Level.scene.json";
	REQUIRE(Session.SaveSceneAs(SceneFile));
	const std::string Description = Session.GetUndoDescription();

	// Its folder is made.
	const std::filesystem::path ShelfFile = Project.Path / "Prefabs" / "Kitchen" / "Shelf.prefab.json";
	const std::filesystem::path CrateFile = Project.Path / "Prefabs" / "Crate.prefab.json";
	std::string Error;
	REQUIRE_MESSAGE(Session.SavePrefab(Shelf, ShelfFile, Error), Error);
	REQUIRE_MESSAGE(Session.SavePrefab(Crate, CrateFile, Error), Error);
	CHECK(Error.empty());
	CHECK_FALSE(Session.IsModified());
	CHECK(Session.GetScenePath() == SceneFile);
	CHECK(Session.GetUndoDescription() == Description);
	CHECK(ShelfTransform.Position == glm::vec3(4.0f, 1.5f, -3.0f));

	// It keeps the height it has over the ground, and the way it is turned and scaled.
	std::vector<std::string> Warnings;
	const FEntity NewShelf = Session.InstantiateFile(Project.Path, ShelfFile, NullEntity, Error, Warnings);
	REQUIRE_MESSAGE(!NewShelf.IsNull(), Error);
	CHECK(Warnings.empty());
	const FRegistry& After = Session.GetScene().GetRegistry();
	CHECK(After.GetComponent<FTransformComponent>(NewShelf).Position == glm::vec3(0.0f, 1.5f, 0.0f));
	CHECK(After.GetComponent<FTransformComponent>(NewShelf).Scale == glm::vec3(2.0f));
	REQUIRE(Session.GetScene().GetChildren(NewShelf).size() == 1);
	const FEntity ShelfCrate = Session.GetScene().GetChildren(NewShelf).front();
	CHECK(After.GetComponent<FTransformComponent>(ShelfCrate).Position == glm::vec3(1.0f, 2.0f, 3.0f));

	// Where an entity is below another says nothing about where its copies go.
	const FEntity NewCrate = Session.InstantiateFile(Project.Path, CrateFile, NullEntity, Error, Warnings);
	REQUIRE_MESSAGE(!NewCrate.IsNull(), Error);
	CHECK(GetName(Session.GetScene(), NewCrate) == "Crate");
	CHECK(After.GetComponent<FTransformComponent>(NewCrate).Position == glm::vec3(0.0f));
	CHECK(After.GetComponent<FMeshRendererComponent>(NewCrate).MeshId == 5);
	REQUIRE(Session.GetScene().GetChildren(NewCrate).size() == 1);
	const FEntity NewLid = Session.GetScene().GetChildren(NewCrate).front();
	CHECK(After.GetComponent<FTransformComponent>(NewLid).Position == glm::vec3(0.0f, 0.5f, 0.25f));
}

TEST_CASE("Prefabs that cannot be saved say why, and no file is lost")
{
	const FTypeRegistry Types = MakeTypes();
	const FScopedTempDir Project("pp_session_no_prefabs");
	FEditorSession Session(Types);
	const FEntity Crate = Session.CreateEntity("Crate");
	const FEntity Other = Session.CreateEntity("Other");
	const std::filesystem::path SceneFile = Project.Path / "Level.scene.json";
	REQUIRE(Session.SaveSceneAs(SceneFile));
	const uintmax_t SceneSize = std::filesystem::file_size(SceneFile);
	const std::filesystem::path PrefabFile = Project.Path / "Crate.prefab.json";

	std::string Error;
	CHECK_FALSE(Session.SavePrefab(NullEntity, PrefabFile, Error));
	CHECK(Error.find("no such entity") != std::string::npos);
	Session.DestroyEntity(Other);
	CHECK_FALSE(Session.SavePrefab(Other, PrefabFile, Error));
	CHECK(Error.find("no such entity") != std::string::npos);

	// The rest of the scene would be gone, by whatever way its file is named.
	CHECK_FALSE(Session.SavePrefab(Crate, Project.Path / "." / "Level.scene.json", Error));
	CHECK(Error.find("the scene itself") != std::string::npos);
	CHECK(std::filesystem::file_size(SceneFile) == SceneSize);

	// A file is where its folder would have to be.
	CHECK_FALSE(Session.SavePrefab(Crate, SceneFile / "Crate.prefab.json", Error));
	CHECK(Error.find("cannot be written") != std::string::npos);

	REQUIRE(Session.BeginPlay());
	CHECK_FALSE(Session.SavePrefab(Crate, PrefabFile, Error));
	CHECK(Error.find("Stop playing") != std::string::npos);
	Session.EndPlay();
	CHECK_FALSE(std::filesystem::exists(PrefabFile));
}

TEST_CASE("Pasting text that holds no entities changes nothing")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	Session.CreateEntity("Keep");
	const std::string UndoBefore = Session.GetUndoDescription();
	std::string Error;
	std::vector<std::string> Warnings;
	for (const char* Text : {"", "not json at all", "{ \"Format\": \"Something else\" }", "[1, 2, 3]"})
	{
		Error.clear();
		CHECK(Session.Paste(Text, NullEntity, Error, Warnings).IsNull());
		CHECK_FALSE(Error.empty());
	}
	CHECK(Session.GetScene().GetRegistry().Num() == 1);
	CHECK(Session.GetUndoDescription() == UndoBefore);

	// A hand written document with a mistake pastes what it can and says what it skipped.
	const FEntity Pasted = Session.Paste(
		R"({ "Format": "PolygonPounderScene", "Version": 2, "Entities": [
			{ "Name": "Typed", "Components": { "Transform": { "Position": [1, 2] } } } ] })",
		NullEntity,
		Error,
		Warnings);
	REQUIRE_FALSE(Pasted.IsNull());
	CHECK(GetName(Session.GetScene(), Pasted) == "Typed");
	CHECK(Warnings.size() == 1);
}

// ---- Play mode ----

TEST_CASE("Ending play returns the scene to how it was, whatever happened while playing")
{
	const FTypeRegistry Types = MakeTypes();
	const FScopedTempDir Dir("pp_editor_play");
	FEditorSession Session(Types);
	const FEntity Player = Session.CreateEntity("Player");
	Session.CreateEntity("Enemy");
	Session.Select(Player);
	REQUIRE(Session.SaveSceneAs(Dir.Path / "Level.scene.json"));
	Session.RenameEntity(Player, "Hero");
	CHECK(Session.HasUncommittedChanges());

	REQUIRE(Session.BeginPlay());
	CHECK(Session.IsPlaying());
	CHECK_FALSE(Session.BeginPlay());
	// The pending rename was committed before playing.
	CHECK_FALSE(Session.HasUncommittedChanges());
	CHECK(Session.GetUndoDescription() == "Rename");

	// Anything goes while playing: systems move things, entities come and go, the editor's own edits work too.
	FScene& Scene = Session.GetScene();
	Scene.GetRegistry().GetComponent<FTransformComponent>(Player).Position = glm::vec3(5.0f, 0.0f, 0.0f);
	Scene.DestroyEntity(Scene.FindEntityByName("Enemy"));
	Scene.CreateEntity("Bullet");
	Session.CreateEntity("Spawned");
	Session.RenameEntity(Player, "Moved");
	Session.MarkModified("Edit Transform");
	Session.Commit();
	CHECK_FALSE(Session.HasUncommittedChanges());
	CHECK_FALSE(Session.CanUndo());
	CHECK_FALSE(Session.CanRedo());
	CHECK_FALSE(Session.Undo());
	CHECK_FALSE(Session.SaveSceneAs(Dir.Path / "Played.scene.json"));
	CHECK_FALSE(std::filesystem::exists(Dir.Path / "Played.scene.json"));
	CHECK(Session.IsModified());

	Session.Select(Player);
	REQUIRE(Session.EndPlay());
	CHECK_FALSE(Session.IsPlaying());
	CHECK_FALSE(Session.EndPlay());
	const FScene& Restored = Session.GetScene();
	CHECK(Restored.GetRegistry().Num() == 2);
	const FEntity Hero = Restored.FindEntityByName("Hero");
	REQUIRE_FALSE(Hero.IsNull());
	CHECK(Restored.GetRegistry().GetComponent<FTransformComponent>(Hero).Position == glm::vec3(0.0f));
	CHECK_FALSE(Restored.FindEntityByName("Enemy").IsNull());
	CHECK(Restored.FindEntityByName("Bullet").IsNull());
	CHECK(Session.GetSelection() == Hero);

	// The history from before playing is still there, and only the rename is unsaved.
	CHECK(Session.IsModified());
	REQUIRE(Session.Undo());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Player");
	CHECK_FALSE(Session.IsModified());
}

TEST_CASE("After play the selection follows the entity, or goes back to the one from before")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity First = Session.CreateEntity("First");
	const FEntity Second = Session.CreateEntity("Second");

	// Selected before, changed while playing: the new choice stays.
	Session.Select(First);
	REQUIRE(Session.BeginPlay());
	Session.Select(Second);
	REQUIRE(Session.EndPlay());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Second");

	// An entity that only existed while playing: back to the selection from before.
	REQUIRE(Session.BeginPlay());
	Session.Select(Session.GetScene().CreateEntity("Temporary"));
	REQUIRE(Session.EndPlay());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Second");

	// Cleared while playing: stays cleared.
	REQUIRE(Session.BeginPlay());
	Session.Select(NullEntity);
	REQUIRE(Session.EndPlay());
	CHECK(Session.GetSelection().IsNull());

	// New and Open end play mode.
	REQUIRE(Session.BeginPlay());
	Session.NewScene();
	CHECK_FALSE(Session.IsPlaying());
}

TEST_CASE("Another scene can play in place of the edited one, which comes back at the end")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	Session.CreateEntity("First");
	const FEntity Second = Session.CreateEntity("Second");
	REQUIRE(Session.BeginPlay());
	CHECK_FALSE(Session.IsPlayingOtherScene());
	Session.GetScene().CreateEntity("Spawned");
	Session.Select(Second);

	auto Next = std::make_unique<FScene>();
	Next->GetRegistry().InvalidateHandlesOf(Session.GetScene().GetRegistry());
	const FEntity Stranger = Next->CreateEntity("Stranger");
	Session.ReplacePlayScene(std::move(Next));
	CHECK(Session.IsPlayingOtherScene());
	CHECK(Session.GetScene().GetRegistry().Num() == 1);
	CHECK(Session.GetSelection().IsNull());
	// What happens in it is no edit, and what is selected there says nothing about the edited scene.
	Session.Select(Stranger);
	Session.CreateEntity("Made there");
	CHECK_FALSE(Session.CanUndo());

	SUBCASE("When play stops")
	{
		REQUIRE(Session.EndPlay());
		CHECK_FALSE(Session.IsPlaying());
		CHECK(Session.GetUndoDescription() == "Create Entity");
	}
	SUBCASE("When the game comes back to it, as it was at the start")
	{
		Session.RestartPlayScene();
		CHECK(Session.IsPlaying());
		// Handles kept from any scene that played are not valid in it.
		CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(Second));
		CHECK_FALSE(Session.GetScene().GetRegistry().IsValid(Stranger));
	}
	CHECK_FALSE(Session.IsPlayingOtherScene());
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "Second");
	CHECK_FALSE(Session.GetScene().FindEntityByName("First").IsNull());
}

TEST_CASE("Starting the edited scene anew while it plays keeps the selection on the same entity")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity First = Session.CreateEntity("First");
	Session.CreateEntity("Second");
	REQUIRE(Session.BeginPlay());
	Session.Select(First);
	Session.GetScene().DestroyEntity(Session.GetScene().FindEntityByName("Second"));
	Session.RestartPlayScene();
	CHECK(Session.GetScene().GetRegistry().Num() == 2);
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "First");
	REQUIRE(Session.EndPlay());
	CHECK(GetName(Session.GetScene(), Session.GetSelection()) == "First");

	// Only while playing.
	CHECK_THROWS(Session.RestartPlayScene());
	CHECK_THROWS(Session.ReplacePlayScene(std::make_unique<FScene>()));
}

// ---- Camera ----

TEST_CASE("The editor camera looks at its target from its distance")
{
	FEditorCamera Camera;
	Camera.Frame(glm::vec3(1.0f, 2.0f, 3.0f), 1.0f);
	CHECK(Camera.GetTarget() == glm::vec3(1.0f, 2.0f, 3.0f));
	CHECK(glm::length(Camera.GetPosition() - Camera.GetTarget()) == doctest::Approx(Camera.GetDistance()));

	// Its -Z axis points at the target.
	const glm::mat4 CameraToWorld = Camera.GetCameraToWorld();
	const glm::vec3 Forward = -glm::vec3(CameraToWorld[2]);
	CHECK(Near(Forward, glm::normalize(Camera.GetTarget() - Camera.GetPosition())));

	// A sphere of the framed radius fits the vertical field of view.
	const float HalfFov = glm::radians(Camera.Lens.FovYDegrees) * 0.5f;
	CHECK(std::asin(1.0f / Camera.GetDistance()) < HalfFov);

	const FRenderView View = Camera.GetView();
	CHECK(View.CameraToWorld == CameraToWorld);
	CHECK(View.Camera.FovYDegrees == Camera.Lens.FovYDegrees);
}

TEST_CASE("At zero yaw and pitch the editor camera looks down -Z like an unrotated camera")
{
	FEditorCamera Camera;
	Camera.Orbit(-Camera.GetYaw(), -Camera.GetPitch());
	CHECK(Camera.GetYaw() == doctest::Approx(0.0f));
	CHECK(Camera.GetPitch() == doctest::Approx(0.0f));
	CHECK(Near(Camera.GetPosition(), glm::vec3(0.0f, 0.0f, Camera.GetDistance())));
	CHECK(Near(glm::vec3(Camera.GetCameraToWorld()[1]), glm::vec3(0.0f, 1.0f, 0.0f)));
}

TEST_CASE("Orbiting clamps the pitch and wraps the yaw")
{
	FEditorCamera Camera;
	Camera.Orbit(0.0f, 10.0f);
	CHECK(Camera.GetPitch() == doctest::Approx(FEditorCamera::PitchLimit));
	Camera.Orbit(0.0f, -20.0f);
	CHECK(Camera.GetPitch() == doctest::Approx(-FEditorCamera::PitchLimit));

	for (int32 Turn = 0; Turn < 100; ++Turn)
	{
		Camera.Orbit(1.0f, 0.0f);
	}
	CHECK(std::abs(Camera.GetYaw()) <= glm::pi<float>() + 1e-4f);
}

TEST_CASE("Zooming scales the distance within limits")
{
	FEditorCamera Camera;
	const float Start = Camera.GetDistance();
	Camera.Zoom(1.0f);
	CHECK(Camera.GetDistance() == doctest::Approx(Start * 0.85f));
	Camera.Zoom(-1.0f);
	CHECK(Camera.GetDistance() == doctest::Approx(Start));
	Camera.Zoom(1000.0f);
	CHECK(Camera.GetDistance() == doctest::Approx(FEditorCamera::MinDistance));
	Camera.Zoom(-1000.0f);
	CHECK(Camera.GetDistance() == doctest::Approx(FEditorCamera::MaxDistance));
}

TEST_CASE("Panning moves camera and target together so the scene follows the cursor")
{
	FEditorCamera Camera;
	Camera.Orbit(-Camera.GetYaw(), -Camera.GetPitch());
	const glm::vec3 Offset = Camera.GetPosition() - Camera.GetTarget();

	// Dragging right by half the viewport moves the target left by half the visible height... times the aspect 1.
	const float Height = 600.0f;
	const float VisibleHeight = 2.0f * Camera.GetDistance() * std::tan(glm::radians(Camera.Lens.FovYDegrees) * 0.5f);
	Camera.Pan(glm::vec2(300.0f, 0.0f), Height);
	CHECK(Near(Camera.GetTarget(), glm::vec3(-VisibleHeight * 0.5f, 0.0f, 0.0f)));
	CHECK(Near(Camera.GetPosition() - Camera.GetTarget(), Offset));

	// Dragging down moves the camera up.
	Camera.Pan(glm::vec2(0.0f, 300.0f), Height);
	CHECK(Camera.GetTarget().y == doctest::Approx(VisibleHeight * 0.5f));

	const glm::vec3 Before = Camera.GetTarget();
	Camera.Pan(glm::vec2(10.0f, 10.0f), 0.0f);
	CHECK(Camera.GetTarget() == Before);
}

TEST_CASE("Looking turns the editor camera where it stands, taking its target along")
{
	FEditorCamera Camera;
	Camera.Frame(glm::vec3(1.0f, 2.0f, 3.0f), 1.0f);
	const glm::vec3 Position = Camera.GetPosition();
	const float Distance = Camera.GetDistance();
	const float Yaw = Camera.GetYaw();

	Camera.Look(0.5f, 0.2f);
	CHECK(Near(Camera.GetPosition(), Position));
	CHECK(Camera.GetDistance() == doctest::Approx(Distance));
	CHECK(Camera.GetYaw() == doctest::Approx(Yaw + 0.5f));
	// The target is still straight ahead.
	const glm::vec3 Forward = -glm::vec3(Camera.GetCameraToWorld()[2]);
	CHECK(Near(glm::normalize(Camera.GetTarget() - Camera.GetPosition()), Forward));

	// Looking up past the limit stops there, still without moving.
	Camera.Look(0.0f, 10.0f);
	CHECK(Camera.GetPitch() == doctest::Approx(FEditorCamera::PitchLimit));
	CHECK(Near(Camera.GetPosition(), Position));
}

TEST_CASE("Flying moves the editor camera along its own axes at its speed, up and down along the world's")
{
	FEditorCamera Camera;
	Camera.Orbit(-Camera.GetYaw(), -Camera.GetPitch());
	// Turned to the right (negative yaw) and looking down a little, so the camera's axes are not the world's.
	Camera.Look(-glm::half_pi<float>(), -0.3f);
	const glm::mat4 CameraToWorld = Camera.GetCameraToWorld();
	const glm::vec3 Right = glm::vec3(CameraToWorld[0]);
	const glm::vec3 Forward = -glm::vec3(CameraToWorld[2]);
	const float Speed = Camera.GetFlySpeed();
	CHECK(Speed == doctest::Approx(FEditorCamera::DefaultFlySpeed));

	// W: forwards, where the camera looks, downwards too.
	glm::vec3 Before = Camera.GetPosition();
	const glm::vec3 Offset = Camera.GetPosition() - Camera.GetTarget();
	Camera.Fly(glm::vec3(0.0f, 0.0f, -1.0f), 0.5f);
	CHECK(Near(Camera.GetPosition() - Before, Forward * Speed * 0.5f));
	CHECK(Camera.GetPosition().y < Before.y);
	CHECK(Near(Camera.GetPosition() - Camera.GetTarget(), Offset));

	// D: to the right. E: straight up, whatever the pitch.
	Before = Camera.GetPosition();
	Camera.Fly(glm::vec3(1.0f, 0.0f, 0.0f), 1.0f);
	CHECK(Near(Camera.GetPosition() - Before, Right * Speed));
	Before = Camera.GetPosition();
	Camera.Fly(glm::vec3(0.0f, 1.0f, 0.0f), 1.0f);
	CHECK(Near(Camera.GetPosition() - Before, glm::vec3(0.0f, Speed, 0.0f)));

	// Two keys at once go no faster than one.
	Before = Camera.GetPosition();
	Camera.Fly(glm::vec3(1.0f, 0.0f, -1.0f), 1.0f);
	CHECK(glm::length(Camera.GetPosition() - Before) == doctest::Approx(Speed));

	// Nothing held, or no time, moves nothing.
	Before = Camera.GetPosition();
	Camera.Fly(glm::vec3(0.0f), 1.0f);
	Camera.Fly(glm::vec3(1.0f, 0.0f, 0.0f), 0.0f);
	CHECK(Camera.GetPosition() == Before);
}

TEST_CASE("The editor camera puts things where it sees the ground, or in front of it where it sees none near")
{
	FEditorCamera Camera;
	Camera.Frame(glm::vec3(0.0f), 1.0f);
	REQUIRE(Camera.GetPitch() < 0.0f);
	const float Aspect = 16.0f / 9.0f;

	// The middle of the view looks at the target, on the ground.
	CHECK(Near(Camera.GetGroundPoint(glm::vec2(0.0f), Aspect), glm::vec3(0.0f)));

	// Lower and to the right is nearer and to the right, on the ground too.
	const glm::vec3 Point = Camera.GetGroundPoint(glm::vec2(0.5f, -0.5f), Aspect);
	CHECK(Point.y == 0.0f);
	const glm::mat4 CameraToWorld = Camera.GetCameraToWorld();
	CHECK(glm::dot(Point, glm::vec3(CameraToWorld[0])) > 0.1f);
	CHECK(glm::length(Point - Camera.GetPosition()) < Camera.GetDistance());
	// The point is on the ray through that point of the view: it projects back to it.
	const glm::vec3 Local = glm::vec3(glm::inverse(CameraToWorld) * glm::vec4(Point, 1.0f));
	const float TanHalfFov = std::tan(glm::radians(Camera.Lens.FovYDegrees) * 0.5f);
	CHECK(Local.x / -Local.z / (TanHalfFov * Aspect) == doctest::Approx(0.5f));
	CHECK(Local.y / -Local.z / TanHalfFov == doctest::Approx(-0.5f));

	// Looking up, there is no ground: the target's distance along the ray.
	Camera.Orbit(0.0f, 1.0f - Camera.GetPitch());
	CHECK(Near(Camera.GetGroundPoint(glm::vec2(0.0f), Aspect), Camera.GetTarget()));

	// Ground farther than MaxGroundDistance is no ground either: high up, looking almost level.
	Camera.Orbit(0.0f, -0.01f - Camera.GetPitch());
	Camera.Fly(glm::vec3(0.0f, 1.0f, 0.0f), 60.0f / Camera.GetFlySpeed());
	REQUIRE(Camera.GetPosition().y > 50.0f);
	CHECK(Near(Camera.GetGroundPoint(glm::vec2(0.0f), Aspect), Camera.GetTarget()));

	// Below the ground, it is not seen from behind.
	Camera.Orbit(0.0f, -0.5f - Camera.GetPitch());
	Camera.Fly(glm::vec3(0.0f, -1.0f, 0.0f), 100.0f / Camera.GetFlySpeed());
	REQUIRE(Camera.GetPosition().y < 0.0f);
	CHECK(Near(Camera.GetGroundPoint(glm::vec2(0.0f), Aspect), Camera.GetTarget()));
}

TEST_CASE("The editor camera's flying speed changes in steps, within limits")
{
	FEditorCamera Camera;
	Camera.ChangeFlySpeed(1.0f);
	CHECK(Camera.GetFlySpeed() == doctest::Approx(FEditorCamera::DefaultFlySpeed * 1.25f));
	Camera.ChangeFlySpeed(-2.0f);
	CHECK(Camera.GetFlySpeed() == doctest::Approx(FEditorCamera::DefaultFlySpeed / 1.25f));
	Camera.ChangeFlySpeed(0.0f);
	CHECK(Camera.GetFlySpeed() == doctest::Approx(FEditorCamera::DefaultFlySpeed / 1.25f));
	Camera.ChangeFlySpeed(1000.0f);
	CHECK(Camera.GetFlySpeed() == doctest::Approx(FEditorCamera::MaxFlySpeed));
	Camera.ChangeFlySpeed(-1000.0f);
	CHECK(Camera.GetFlySpeed() == doctest::Approx(FEditorCamera::MinFlySpeed));
}

// ---- Log ----

TEST_CASE("The editor log keeps the most recent lines")
{
	FEditorLog Log(3);
	for (int32 Index = 0; Index < 5; ++Index)
	{
		Log.Add(ELogVerbosity::Warning, "Test", std::to_string(Index));
	}
	CHECK(Log.GetNumLines() == 3);
	CHECK(Log.GetNumDropped() == 2);
	std::vector<std::string> Messages;
	Log.ForEach(
		[&Messages](const FEditorLogLine& Line)
		{
			CHECK(Line.Verbosity == ELogVerbosity::Warning);
			CHECK(Line.Category == "Test");
			Messages.push_back(Line.Message);
		});
	CHECK(Messages == std::vector<std::string>{"2", "3", "4"});

	Log.Clear();
	CHECK(Log.GetNumLines() == 0);
	CHECK(Log.GetNumDropped() == 0);

	FEditorLog Empty(0);
	Empty.Add(ELogVerbosity::Log, "Test", "Dropped");
	CHECK(Empty.GetNumLines() == 0);
	CHECK(Empty.GetNumDropped() == 1);
}

// ---- Content browser ----

TEST_CASE("The content browser lists folders first, browses folders and stays inside the project")
{
	const FScopedTempDir Dir("pp_editor_content");
	std::filesystem::create_directories(Dir.Path / "Scenes" / "Nested");
	std::filesystem::create_directories(Dir.Path / "Audio");
	WriteFile(Dir.Path / "b.txt", "b");
	WriteFile(Dir.Path / "a.txt", "a");
	WriteFile(Dir.Path / "Scenes" / "Level.scene.json", "{}");

	FContentBrowser Browser(Dir.Path);
	CHECK(Browser.GetFolder().empty());
	const std::vector<FContentBrowser::FEntry>& Root = Browser.GetEntries();
	REQUIRE(Root.size() == 4);
	CHECK((Root[0].Name == "Audio" && Root[0].bFolder));
	CHECK((Root[1].Name == "Scenes" && Root[1].bFolder));
	CHECK((Root[2].Name == "a.txt" && !Root[2].bFolder));
	CHECK(Root[3].Name == "b.txt");

	CHECK(Browser.OpenFolder("Scenes"));
	CHECK(Browser.GetFolder() == "Scenes");
	REQUIRE(Browser.GetEntries().size() == 2);
	CHECK(Browser.GetEntries()[0].Name == "Nested");
	CHECK(Browser.GetEntries()[1].Name == "Level.scene.json");

	CHECK(Browser.OpenFolder("Scenes\\Nested"));
	CHECK(Browser.GetFolder() == "Scenes/Nested");
	CHECK(Browser.GetEntries().empty());

	CHECK_FALSE(Browser.OpenFolder(".."));
	CHECK_FALSE(Browser.OpenFolder("Scenes/../.."));
	CHECK_FALSE(Browser.OpenFolder("a.txt"));
	CHECK_FALSE(Browser.OpenFolder("Missing"));
	CHECK(Browser.GetFolder() == "Scenes/Nested");

	CHECK(Browser.OpenFolder(""));
	CHECK(Browser.GetEntries().size() == 4);
	WriteFile(Dir.Path / "c.txt", "c");
	CHECK(Browser.GetEntries().size() == 4);
	Browser.Refresh();
	CHECK(Browser.GetEntries().size() == 5);
}

TEST_CASE("A content browser on a missing folder is empty")
{
	FContentBrowser Browser(std::filesystem::temp_directory_path() / "pp_editor_no_such_project");
	CHECK(Browser.GetEntries().empty());
	CHECK_FALSE(Browser.OpenFolder("Anything"));
}

namespace
{
using FEntities = std::vector<FEntity>;

std::vector<std::string> GetNames(const FScene& Scene, const FEntities& Entities)
{
	std::vector<std::string> Names;
	for (FEntity Entity : Entities)
	{
		Names.push_back(GetName(Scene, Entity));
	}
	return Names;
}

glm::vec3 GetPlace(const FScene& Scene, FEntity Entity)
{
	return glm::vec3(Scene.GetWorldMatrix(Entity)[3]);
}
} // namespace

TEST_CASE("Several entities are selected in an order, the last of which is the selection")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity House = Session.CreateEntity("House");
	const FEntity Door = Session.CreateEntity("Door", House);
	const FEntity Tree = Session.CreateEntity("Tree");
	const FEntity Rock = Session.CreateEntity("Rock");
	CHECK(Session.GetSelectedEntities() == FEntities{Rock});

	Session.SetSelection(FEntities{Tree, Door, NullEntity, Tree, House});
	CHECK(Session.GetSelectedEntities() == FEntities{Door, Tree, House});
	CHECK(Session.GetSelection() == House);
	CHECK(Session.IsSelected(Door));
	CHECK_FALSE(Session.IsSelected(Rock));
	CHECK_FALSE(Session.IsSelected(NullEntity));
	// What moves: the house takes its door along.
	CHECK(Session.GetSelectedRoots() == FEntities{House, Tree});
	CHECK(Session.GetSelectedRoot() == House);
	Session.SetSelection(FEntities{House, Tree, Door});
	CHECK(Session.GetSelectedRoot() == House);

	Session.ToggleSelected(Door);
	CHECK(Session.GetSelectedEntities() == FEntities{House, Tree});
	Session.ToggleSelected(Rock);
	CHECK(Session.GetSelection() == Rock);
	Session.ToggleSelected(NullEntity);
	CHECK(Session.GetSelectedEntities() == FEntities{House, Tree, Rock});

	Session.SelectAll();
	CHECK(Session.GetSelectedEntities() == FEntities{House, Door, Tree, Rock});
	Session.Select(Tree);
	CHECK(Session.GetSelectedEntities() == FEntities{Tree});
	Session.SetSelection({});
	CHECK(Session.GetSelectedEntities().empty());
	CHECK(Session.GetSelectedRoots().empty());
	CHECK(Session.GetSelectedRoot().IsNull());

	// Those that are gone are not selected any more.
	Session.SetSelection(FEntities{Tree, House, Rock});
	Session.DestroyEntity(Rock);
	CHECK(Session.GetSelectedEntities() == FEntities{Tree, House});
}

TEST_CASE("Several entities are deleted, duplicated and moved under another in one step each")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity House = Session.CreateEntity("House");
	const FEntity Door = Session.CreateEntity("Door", House);
	Session.CreateEntity("Handle", Door);
	const FEntity Tree = Session.CreateEntity("Tree");
	const FEntity Rock = Session.CreateEntity("Rock");
	const FScene& Scene = Session.GetScene();
	Session.SetWorldMatrix(House, glm::translate(glm::mat4(1.0f), glm::vec3(5.0f, 0.0f, 0.0f)));
	Session.GetScene().GetRegistry().AddComponent<FJointComponent>(Rock).Connected = Tree;
	Session.MarkModified("Join");
	Session.Commit();

	// Each copy next to the one it is of, and the copy of the active one active.
	Session.SetSelection(FEntities{Rock, Door, Tree});
	const FEntities Copies = Session.DuplicateEntities(Session.GetSelectedEntities());
	REQUIRE(Copies.size() == 3);
	CHECK(GetNames(Scene, Copies) == std::vector<std::string>{"Door", "Tree", "Rock"});
	CHECK(Scene.GetParent(Copies[0]) == House);
	CHECK(GetNames(Scene, Scene.GetChildren(Copies[0])) == std::vector<std::string>{"Handle"});
	CHECK(Scene.GetParent(Copies[1]).IsNull());
	CHECK(Session.GetSelection() == Copies[1]);
	CHECK(Session.GetSelectedEntities().size() == 3);
	// What refers to one that was copied too refers to the copy.
	CHECK(Scene.GetRegistry().GetComponent<FJointComponent>(Copies[2]).Connected == Copies[1]);
	CHECK(Session.GetUndoDescription() == "Duplicate");
	REQUIRE(Session.Undo());
	// Handles are new after undo; the selection is the same one, in its order.
	CHECK(GetNames(Session.GetScene(), Session.GetSelectedEntities()) ==
		  std::vector<std::string>{"Rock", "Door", "Tree"});
	CHECK(Session.GetScene().GetRegistry().Num() == 5);
	REQUIRE(Session.Redo());
	CHECK(GetNames(Session.GetScene(), Session.GetSelectedEntities()) ==
		  std::vector<std::string>{"Door", "Rock", "Tree"});
	REQUIRE(Session.Undo());

	// Under another entity, where they stay in their places; what cannot go there stays.
	const FScene& Again = Session.GetScene();
	const FEntity Garden = Again.FindEntityByName("Rock");
	const FEntities All = {Again.FindEntityByName("Door"), Again.FindEntityByName("House"), Garden};
	const glm::vec3 Before = GetPlace(Again, All[0]);
	CHECK(Session.SetParents(All, Garden, true));
	CHECK(Again.GetParent(All[1]) == Garden);
	CHECK(Again.GetParent(All[0]) == All[1]);
	CHECK(Again.GetParent(Garden).IsNull());
	CHECK(GetPlace(Again, All[0]) == Before);
	CHECK(Session.GetUndoDescription() == "Reparent");
	CHECK_FALSE(Session.SetParents(FEntities{Garden}, All[1]));
	CHECK_FALSE(Session.SetParents({}, Garden));

	// Deleting an entity and one below it is no problem.
	Session.DestroyEntities(FEntities{All[0], All[1], NullEntity});
	CHECK(Again.GetRegistry().Num() == 2);
	CHECK(Session.GetUndoDescription() == "Delete");
	REQUIRE(Session.Undo());
	CHECK(Session.GetScene().GetRegistry().Num() == 5);
	CHECK(Session.GetUndoDescription() == "Reparent");
	Session.DestroyEntities({});
	CHECK(Session.GetUndoDescription() == "Reparent");
	CHECK(Session.DuplicateEntities(FEntities{NullEntity}).empty());
}

TEST_CASE("Entities are grouped without moving, and a group is taken apart again")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FScene& Scene = Session.GetScene();
	const FEntity Room = Session.CreateEntity("Room");
	Session.SetWorldMatrix(Room,
						   glm::translate(glm::mat4(1.0f), glm::vec3(10.0f, 0.0f, 0.0f)) *
							   glm::rotate(glm::mat4(1.0f), glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f)));
	const FEntity Table = Session.CreateEntity("Table", Room);
	const FEntity Chair = Session.CreateEntity("Chair", Room);
	const FEntity Lamp = Session.CreateEntity("Lamp");
	Session.SetWorldMatrix(Table, glm::translate(glm::mat4(1.0f), glm::vec3(11.0f, 0.0f, 2.0f)));
	Session.SetWorldMatrix(Chair, glm::translate(glm::mat4(1.0f), glm::vec3(13.0f, 0.0f, 2.0f)));
	Session.Commit();

	// Below the parent that they have in common.
	const FEntity Group = Session.GroupEntities(FEntities{Table, Chair}, glm::vec3(12.0f, 0.0f, 2.0f));
	REQUIRE_FALSE(Group.IsNull());
	CHECK(GetName(Scene, Group) == "Group");
	CHECK(Session.GetSelectedEntities() == FEntities{Group});
	CHECK(Session.GetUndoDescription() == "Group");
	CHECK(Scene.GetParent(Group) == Room);
	CHECK(Scene.GetChildren(Group) == FEntities{Table, Chair});
	CHECK(glm::distance(GetPlace(Scene, Group), glm::vec3(12.0f, 0.0f, 2.0f)) < 1e-5f);
	CHECK(glm::distance(GetPlace(Scene, Table), glm::vec3(11.0f, 0.0f, 2.0f)) < 1e-5f);
	CHECK(Session.IsGroup(Group));
	CHECK_FALSE(Session.IsGroup(Table));

	// Taken apart, they are back where they were. An entity that does something itself is no group.
	CHECK_FALSE(Session.UngroupEntities(FEntities{Table, Lamp}));
	CHECK(Session.UngroupEntities(FEntities{Group, Lamp}));
	CHECK_FALSE(Scene.GetRegistry().IsValid(Group));
	CHECK(Scene.GetParent(Chair) == Room);
	CHECK(glm::distance(GetPlace(Scene, Chair), glm::vec3(13.0f, 0.0f, 2.0f)) < 1e-5f);
	CHECK(Session.GetSelectedEntities() == FEntities{Table, Chair});
	CHECK(Session.GetUndoDescription() == "Ungroup");
	Session.GetScene().GetRegistry().AddComponent<FPointLightComponent>(Room);
	CHECK_FALSE(Session.IsGroup(Room));

	// Without a parent in common it is at the root.
	const FEntity Mixed = Session.GroupEntities(FEntities{Lamp, Table}, glm::vec3(0.0f));
	CHECK(Scene.GetParent(Mixed).IsNull());
	CHECK(Scene.GetParent(Table) == Mixed);
	CHECK(glm::distance(GetPlace(Scene, Table), glm::vec3(11.0f, 0.0f, 2.0f)) < 1e-5f);
	CHECK(Session.GroupEntities({}, glm::vec3(0.0f)).IsNull());
}

TEST_CASE("Several entities are copied and pasted with their places next to each other")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity Shelf = Session.CreateEntity("Shelf");
	Session.SetWorldMatrix(Shelf, glm::translate(glm::mat4(1.0f), glm::vec3(0.0f, 5.0f, 0.0f)));
	const FEntity Book = Session.CreateEntity("Book", Shelf);
	const FEntity Cat = Session.CreateEntity("Cat");
	Session.SetWorldMatrix(Cat, glm::translate(glm::mat4(1.0f), glm::vec3(2.0f, 5.0f, 0.0f)));
	Session.Commit();
	std::string Error;
	std::vector<std::string> Warnings;

	// Next to the last one: the cat as the shelf sees it.
	const std::string OnShelf = Session.CopyEntities(FEntities{Cat, Book});
	REQUIRE_FALSE(Session.Paste(OnShelf, Shelf, Error, Warnings).IsNull());
	const FScene& Scene = Session.GetScene();
	CHECK(GetNames(Scene, Scene.GetChildren(Shelf)) == std::vector<std::string>{"Book", "Book", "Cat"});
	CHECK(glm::distance(GetPlace(Scene, Scene.GetChildren(Shelf)[2]), glm::vec3(2.0f, 5.0f, 0.0f)) < 1e-5f);
	CHECK(Session.GetSelectedEntities().size() == 2);
	CHECK(Session.GetSelection() == Scene.GetChildren(Shelf)[1]);

	// Next to the cat, at the root: the book where it is in the world.
	const std::string AtRoot = Session.CopyEntities(FEntities{Book, Cat});
	const FEntity Pasted = Session.Paste(AtRoot, NullEntity, Error, Warnings);
	CHECK(GetName(Scene, Pasted) == "Book");
	CHECK(glm::distance(GetPlace(Scene, Pasted), glm::vec3(0.0f, 5.0f, 0.0f)) < 1e-5f);
	CHECK(Warnings.empty());
	CHECK(Session.CopyEntities({}).empty());
}

TEST_CASE("After play all that were selected are selected again")
{
	const FTypeRegistry Types = MakeTypes();
	FEditorSession Session(Types);
	const FEntity First = Session.CreateEntity("First");
	const FEntity Second = Session.CreateEntity("Second");
	Session.CreateEntity("Third");
	Session.SetSelection(FEntities{Second, First});
	REQUIRE(Session.BeginPlay());
	const FEntity Spawned = Session.GetScene().CreateEntity("Spawned");
	Session.ToggleSelected(Spawned);
	CHECK(Session.GetSelectedEntities().size() == 3);
	REQUIRE(Session.EndPlay());
	CHECK(GetNames(Session.GetScene(), Session.GetSelectedEntities()) == std::vector<std::string>{"Second", "First"});
}
