#include <doctest/doctest.h>

#include "AnimatedFbx.h"
#include "LogCapture.h"

#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AnimationImport.h"
#include "Core/MeshImport.h"
#include "Core/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <filesystem>
#include <fstream>
#include <limits>
#include <string>

namespace
{
const uint8* GetBytes(const std::string& Text)
{
	return reinterpret_cast<const uint8*>(Text.data());
}

bool IsNear(const glm::vec3& A, const glm::vec3& B)
{
	return glm::length(A - B) < 1e-3f;
}

/** A skeleton of one bone, "Bone", 1 m up at rest. */
FSkeleton MakeSkeleton()
{
	FSkeletonBone Bone;
	Bone.Name = "Bone";
	Bone.Rest.Position = glm::vec3(0.0f, 1.0f, 0.0f);
	return FSkeleton({Bone});
}

/** Moves "Bone" from From to To in a straight line. */
FAnimationClip MakeClip(const std::string& Name, float Duration, const glm::vec3& From, const glm::vec3& To)
{
	FAnimationClip Clip;
	Clip.Name = Name;
	Clip.Duration = Duration;
	FAnimationTrack Track;
	Track.Bone = "Bone";
	Track.Positions = {{0.0f, From}, {Duration, To}};
	Clip.Tracks.push_back(Track);
	return Clip;
}

struct FAnimationFixture
{
	FAnimationLibrary Library;
	FScene Scene;
	FEntity Entity = Scene.CreateEntity("Player");
	FSkeletonId Skeleton = Library.AddSkeleton(MakeSkeleton());
	/** Goes from x = 0 to x = 2 in two seconds. */
	FAnimationId Walk = Library.AddAnimation(MakeClip("Walk", 2.0f, glm::vec3(0.0f), glm::vec3(2.0f, 0.0f, 0.0f)));
	/** Stays at y = 10. */
	FAnimationId Wait =
		Library.AddAnimation(MakeClip("Wait", 1.0f, glm::vec3(0.0f, 10.0f, 0.0f), glm::vec3(0.0f, 10.0f, 0.0f)));

	FAnimationPlayerComponent& Add(FAnimationId Animation)
	{
		FAnimationPlayerComponent Player;
		Player.SkeletonId = Skeleton;
		Player.AnimationId = Animation;
		return Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Entity, Player);
	}

	FEntity AddChild(const char* Name, FEntity Parent)
	{
		const FEntity Child = Scene.CreateEntity(Name);
		REQUIRE(Scene.SetParent(Child, Parent));
		return Child;
	}

	glm::vec3 GetBone()
	{
		const glm::mat4* Bone =
			Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Entity).Pose.FindBone("Bone");
		REQUIRE(Bone != nullptr);
		return glm::vec3((*Bone)[3]);
	}
};
} // namespace

TEST_SUITE("Animation")
{
	TEST_CASE("A skeleton finds its bones by name")
	{
		std::vector<FSkeletonBone> Bones(3);
		Bones[0].Name = "Hips";
		Bones[1].Name = "Spine";
		Bones[1].Parent = 0;
		Bones[2].Name = "Spine";
		Bones[2].Parent = 1;
		const FSkeleton Skeleton(std::move(Bones));
		CHECK(Skeleton.FindBone("Hips") == 0);
		CHECK(Skeleton.FindBone("Spine") == 1);
		CHECK(Skeleton.FindBone("spine") == -1);
		CHECK(Skeleton.FindBone("") == -1);
		CHECK(FSkeleton().FindBone("Hips") == -1);
	}

	TEST_CASE("Tracks go straight from key to key")
	{
		FAnimationTrack Track;
		Track.Positions = {{1.0f, glm::vec3(1.0f, 0.0f, 0.0f)}, {3.0f, glm::vec3(5.0f, 0.0f, 0.0f)}};
		const glm::quat Quarter = glm::angleAxis(glm::radians(90.0f), glm::vec3(0.0f, 1.0f, 0.0f));
		// The negative is the same rotation: it must not go the long way round.
		Track.Rotations = {{0.0f, glm::quat(1.0f, 0.0f, 0.0f, 0.0f)}, {2.0f, -Quarter}};
		FTransformComponent Transform;
		Transform.Scale = glm::vec3(3.0f);

		Track.Sample(2.0f, Transform);
		CHECK(Transform.Position.x == doctest::Approx(3.0f));
		CHECK(Transform.Scale.x == 3.0f);
		Track.Sample(1.0f, Transform);
		CHECK(Transform.Position.x == doctest::Approx(1.0f));
		CHECK(IsNear(Transform.Rotation * glm::vec3(0.0f, 0.0f, 1.0f), glm::normalize(glm::vec3(1.0f, 0.0f, 1.0f))));
		// Outside its keys it stays at the closest.
		Track.Sample(-1.0f, Transform);
		CHECK(Transform.Position.x == 1.0f);
		Track.Sample(9.0f, Transform);
		CHECK(Transform.Position.x == 5.0f);

		// Two keys at one time are a jump.
		Track.Positions = {
			{0.0f, glm::vec3(0.0f)}, {1.0f, glm::vec3(1.0f)}, {1.0f, glm::vec3(7.0f)}, {2.0f, glm::vec3(8.0f)}};
		Track.Sample(0.999f, Transform);
		CHECK(Transform.Position.x < 1.0f);
		Track.Sample(1.0f, Transform);
		CHECK(Transform.Position.x == 7.0f);
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "A player plays its animation in a loop")
	{
		FAnimationPlayerComponent& Player = Add(Walk);
		Library.Update(Scene, 0.5f);
		CHECK(Player.Duration == 2.0f);
		CHECK(Player.Position == doctest::Approx(0.5f));
		// At once in full, without a blend from the skeleton's rest.
		CHECK(IsNear(GetBone(), glm::vec3(0.5f, 0.0f, 0.0f)));
		Library.Update(Scene, 1.0f);
		CHECK(IsNear(GetBone(), glm::vec3(1.5f, 0.0f, 0.0f)));
		Library.Update(Scene, 1.0f);
		CHECK(Player.Position == doctest::Approx(0.5f));
		CHECK_FALSE(Player.bFinished);

		Player.PlayRate = 2.0f;
		Library.Update(Scene, 0.5f);
		CHECK(Player.Position == doctest::Approx(1.5f));
		Player.PlayRate = -1.0f;
		Library.Update(Scene, 1.75f);
		CHECK(Player.Position == doctest::Approx(1.75f));
		Player.bPlaying = false;
		Library.Update(Scene, 1.0f);
		CHECK(Player.Position == doctest::Approx(1.75f));
		// The game can put it anywhere.
		Player.Position = 1.0f;
		Library.Update(Scene, 1.0f);
		CHECK(IsNear(GetBone(), glm::vec3(1.0f, 0.0f, 0.0f)));
		// A step longer than many loops still ends inside.
		Player.bPlaying = true;
		Player.PlayRate = 1.0f;
		Library.Update(Scene, 1001.0f);
		CHECK(Player.Position == doctest::Approx(0.0f).epsilon(0.001));
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "An animation that does not loop finishes in its last pose")
	{
		FAnimationPlayerComponent& Player = Add(Walk);
		Player.bLoop = false;
		Library.Update(Scene, 1.5f);
		CHECK_FALSE(Player.bFinished);
		Library.Update(Scene, 1.5f);
		CHECK(Player.bFinished);
		CHECK(Player.Position == 2.0f);
		CHECK(IsNear(GetBone(), glm::vec3(2.0f, 0.0f, 0.0f)));

		// The same one again, from its beginning.
		Player.Play(Walk, false);
		CHECK_FALSE(Player.bFinished);
		Player.BlendTime = 0.0f;
		Library.Update(Scene, 0.25f);
		CHECK(Player.Position == doctest::Approx(0.25f));
		CHECK_FALSE(Player.bFinished);

		// Backwards it ends at its beginning.
		Player.PlayRate = -1.0f;
		Library.Update(Scene, 1.0f);
		CHECK(Player.Position == 0.0f);
		CHECK(Player.bFinished);
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "Another animation blends in")
	{
		FAnimationPlayerComponent& Player = Add(Wait);
		Player.BlendTime = 1.0f;
		Library.Update(Scene, 0.1f);
		CHECK(IsNear(GetBone(), glm::vec3(0.0f, 10.0f, 0.0f)));
		Player.AnimationId = Walk;
		Library.Update(Scene, 0.25f);
		CHECK(Player.Position == doctest::Approx(0.25f));
		CHECK(IsNear(GetBone(), glm::vec3(0.0625f, 7.5f, 0.0f)));
		Library.Update(Scene, 0.5f);
		CHECK(IsNear(GetBone(), glm::vec3(0.5625f, 2.5f, 0.0f)));
		Library.Update(Scene, 0.25f);
		CHECK(IsNear(GetBone(), glm::vec3(1.0f, 0.0f, 0.0f)));
		CHECK(Player.Previous.empty());

		SUBCASE("A position set with it is where it starts")
		{
			Player.BlendTime = 0.0f;
			Player.AnimationId = Wait;
			Library.Update(Scene, 0.5f);
			Player.AnimationId = Walk;
			Player.Position = 1.25f;
			Library.Update(Scene, 0.25f);
			CHECK(IsNear(GetBone(), glm::vec3(1.5f, 0.0f, 0.0f)));
		}
		SUBCASE("Without a blend time it shows at once")
		{
			Player.BlendTime = 0.0f;
			Player.AnimationId = Wait;
			Library.Update(Scene, 0.5f);
			CHECK(IsNear(GetBone(), glm::vec3(0.0f, 10.0f, 0.0f)));
		}
		SUBCASE("Its blend goes on smoothly when a third one comes")
		{
			Player.AnimationId = Wait;
			Library.Update(Scene, 0.5f);
			const glm::vec3 Before = GetBone();
			Player.AnimationId = Walk;
			Library.Update(Scene, 0.001f);
			CHECK(glm::length(GetBone() - Before) < 0.05f);
			Library.Update(Scene, 1.0f);
			CHECK(GetBone().y == doctest::Approx(0.0f));
		}
		SUBCASE("Changing it every frame keeps only so many")
		{
			for (int32 Change = 0; Change < 40; ++Change)
			{
				Player.AnimationId = Change % 2 == 0 ? Wait : Walk;
				Library.Update(Scene, 0.001f);
				CHECK(Player.Previous.size() <= 8);
			}
			Library.Update(Scene, 1.0f);
			CHECK(Player.Previous.empty());
		}
		SUBCASE("None blends to the skeleton's rest")
		{
			Player.AnimationId = InvalidAnimationId;
			Library.Update(Scene, 1.0f);
			CHECK(IsNear(GetBone(), glm::vec3(0.0f, 1.0f, 0.0f)));
			CHECK(Player.Duration == 0.0f);
			CHECK_FALSE(Player.bFinished);
		}
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "Numbers that are none do not last")
	{
		FAnimationPlayerComponent& Player = Add(Walk);
		Player.Position = std::numeric_limits<float>::quiet_NaN();
		Player.PlayRate = std::numeric_limits<float>::infinity();
		Player.BlendTime = std::numeric_limits<float>::quiet_NaN();
		Library.Update(Scene, 0.5f);
		CHECK(Player.Position == 0.0f);
		CHECK(IsNear(GetBone(), glm::vec3(0.0f)));
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "A player without a skeleton has no pose")
	{
		FAnimationPlayerComponent& Player = Add(Walk);
		Player.SkeletonId = InvalidSkeletonId;
		Library.Update(Scene, 0.5f);
		CHECK(Player.Pose.Skeleton == nullptr);
		CHECK(Player.Pose.FindBone("Bone") == nullptr);
		// The time still goes on.
		CHECK(Player.Position == doctest::Approx(0.5f));
		Player.SkeletonId = Skeleton;
		Library.Update(Scene, 0.5f);
		CHECK(IsNear(GetBone(), glm::vec3(1.0f, 0.0f, 0.0f)));
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "The editor's poses show a position without playing")
	{
		FAnimationPlayerComponent& Player = Add(Walk);
		Player.Position = 1.5f;
		Library.UpdatePoses(Scene);
		CHECK(IsNear(GetBone(), glm::vec3(1.5f, 0.0f, 0.0f)));
		CHECK(Player.Position == 1.5f);
		CHECK(Player.Duration == 2.0f);
		Player.AnimationId = Wait;
		Library.UpdatePoses(Scene);
		CHECK(IsNear(GetBone(), glm::vec3(0.0f, 10.0f, 0.0f)));
		CHECK_FALSE(Player.Current.has_value());
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "A paused game's animations stand still")
	{
		FAnimationPlayerComponent& Player = Add(Walk);
		FAnimationSystem System(Library);
		System.OnUpdate(Scene, 0.5);
		System.OnPausedUpdate(Scene, 0.5);
		CHECK(Player.Position == doctest::Approx(0.5f));
		Player.BlendTime = 0.0f;
		Player.AnimationId = Wait;
		System.OnPausedUpdate(Scene, 0.5);
		CHECK(IsNear(GetBone(), glm::vec3(0.0f, 10.0f, 0.0f)));
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "Entities attached to a bone follow it")
	{
		FRegistry& Registry = Scene.GetRegistry();
		Registry.GetComponent<FTransformComponent>(Entity).Position = glm::vec3(0.0f, 0.0f, 5.0f);
		Add(Walk).Position = 1.0f;
		const FEntity Holder = AddChild("Holder", Entity);
		const FEntity Sword = AddChild("Sword", Holder);
		Registry.GetComponent<FTransformComponent>(Holder).Position = glm::vec3(0.0f, 100.0f, 0.0f);
		Registry.GetComponent<FTransformComponent>(Sword).Position = glm::vec3(0.0f, 0.5f, 0.0f);
		Registry.AddComponent<FBoneAttachmentComponent>(Sword).Bone = "Bone";

		// Before there is a pose it hangs from its parent, like everything else.
		CHECK(IsNear(Scene.GetWorldMatrix(Sword)[3], glm::vec3(0.0f, 100.5f, 5.0f)));
		Library.UpdatePoses(Scene);
		// The bone takes the parent's place.
		CHECK(IsNear(Scene.GetWorldMatrix(Sword)[3], glm::vec3(1.0f, 0.5f, 5.0f)));
		CHECK(Scene.FindAnimationPlayer(Sword) == Entity);
		CHECK(Scene.FindAnimationPlayer(Entity) == Entity);

		const FEntity Gem = AddChild("Gem", Sword);
		Registry.GetComponent<FTransformComponent>(Gem).Position = glm::vec3(0.0f, 0.0f, 1.0f);
		CHECK(IsNear(Scene.GetWorldMatrix(Gem)[3], glm::vec3(1.0f, 0.5f, 6.0f)));

		Registry.GetComponent<FBoneAttachmentComponent>(Sword).Bone = "Nothing";
		CHECK(IsNear(Scene.GetWorldMatrix(Sword)[3], glm::vec3(0.0f, 100.5f, 5.0f)));
		CHECK(Scene.FindAnimationPlayer(Scene.CreateEntity("Alone")).IsNull());
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "A bone that is not there is said once")
	{
		FRegistry& Registry = Scene.GetRegistry();
		Add(Walk);
		const FEntity Sword = AddChild("Sword", Entity);
		Registry.AddComponent<FBoneAttachmentComponent>(Sword).Bone = "Hand_R";
		const FScopedLogCapture Log(ELogVerbosity::Log);
		Library.UpdatePoses(Scene); // the editor, where the name may be half typed
		CHECK(Log.Count("Hand_R") == 0);
		Library.Update(Scene, 0.1f);
		Library.Update(Scene, 0.1f);
		CHECK(Log.Count("'Sword' is attached to the bone 'Hand_R', which") == 1);
		Registry.GetComponent<FBoneAttachmentComponent>(Sword).Bone = "Bone";
		Library.Update(Scene, 0.1f);
		CHECK(Log.Count("is attached to the bone") == 1);
	}

	TEST_CASE("A model's bones, skin and animations are read")
	{
		const std::string Fbx = MakePoleFbx();
		const FModelImportResult Import = ImportModelFromMemory(GetBytes(Fbx), Fbx.size(), "Pole.fbx");
		REQUIRE_MESSAGE(Import.Model.has_value(), Import.Error);
		CHECK(Import.Warnings.empty());
		const FModelData& Model = *Import.Model;
		CHECK(Model.IsAnimated());
		CHECK(Model.Animations == std::vector<std::string>{"Bend", "Slide"});
		REQUIRE(Model.Skeleton.GetBones().size() == 4);
		const int32 Tip = Model.Skeleton.FindBone("Tip");
		REQUIRE(Tip >= 0);
		CHECK(Model.Skeleton.GetBones()[static_cast<size_t>(Tip)].Parent == Model.Skeleton.FindBone("Base"));

		const FModelPart* Pole = Model.FindPart("Pole");
		REQUIRE(Pole != nullptr);
		CHECK(Pole->Mesh.IsSkinned());
		REQUIRE(Pole->Mesh.SkinBones.size() == 2);
		for (size_t Vertex = 0; Vertex < Pole->Mesh.Vertices.size(); ++Vertex)
		{
			const FSkinWeights& Skin = Pole->Mesh.SkinWeights[Vertex];
			const float Height = Pole->Mesh.Vertices[Vertex].Position.y;
			float ForTip = 0.0f;
			for (size_t Influence = 0; Influence < 4; ++Influence)
			{
				ForTip += Pole->Mesh.SkinBones[Skin.Bones[Influence]].Name == "Tip" ? Skin.Weights[Influence] : 0.0f;
			}
			CHECK(ForTip == doctest::Approx(Height * 0.5f));
		}
		const FModelPart* Flag = Model.FindPart("Flag");
		REQUIRE(Flag != nullptr);
		CHECK_FALSE(Flag->Mesh.IsSkinned());

		const FAnimationImportResult Animations = ImportAnimationsFromMemory(GetBytes(Fbx), Fbx.size(), "Pole.fbx");
		REQUIRE_MESSAGE(Animations.Data.has_value(), Animations.Error);
		const FAnimationClip* Bend = Animations.Data->FindAnimation("Bend");
		REQUIRE(Bend != nullptr);
		CHECK(Animations.Data->FindAnimation("Nod") == nullptr);
		CHECK(Bend->Duration == doctest::Approx(1.0f));
		FAnimationLibrary Library;
		FScene Scene;
		FAnimationPlayerComponent Player;
		Player.SkeletonId = Library.AddSkeleton(Animations.Data->Skeleton);
		Player.AnimationId = Library.AddAnimation(*Bend);
		Player.Position = 1.0f;
		const FEntity Entity = Scene.CreateEntity("Pole");
		Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Entity, Player);
		Library.UpdatePoses(Scene);
		const glm::mat4* Posed =
			Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Entity).Pose.FindBone("Tip");
		REQUIRE(Posed != nullptr);
		CHECK(IsNear(*Posed * glm::vec4(0.0f, 1.0f, 0.0f, 1.0f), glm::vec3(1.0f, 1.0f, 0.0f)));
	}

	TEST_CASE("Files without animations say so")
	{
		const std::string Garbage = "not a model";
		CHECK_FALSE(ImportAnimationsFromMemory(GetBytes(Garbage), Garbage.size(), "Bad.fbx").Data.has_value());
		CHECK_FALSE(ImportAnimationsFromMemory(nullptr, 0, "Empty.fbx").Data.has_value());
		const std::string Obj = "v 0 0 0\nv 1 0 0\nv 0 1 0\nf 1 2 3\n";
		const FAnimationImportResult FromObj = ImportAnimationsFromMemory(GetBytes(Obj), Obj.size(), "Tri.obj");
		CHECK_FALSE(FromObj.Data.has_value());
		CHECK(FromObj.Error.find("OBJ") != std::string::npos);

		const std::string Still = FTestFbxWriter::Write({{"Base", -1, glm::vec3(0.0f)}}, {}, {});
		const FAnimationImportResult Bones = ImportAnimationsFromMemory(GetBytes(Still), Still.size(), "Still.fbx");
		REQUIRE_MESSAGE(Bones.Data.has_value(), Bones.Error);
		CHECK(Bones.Data->Animations.empty());
		CHECK(Bones.Data->Skeleton.FindBone("Base") == 0);
	}

	TEST_CASE("Animations with the same name are told apart")
	{
		const FTestFbxCurve Curve{"Base", "Lcl Translation", {{0.0, glm::vec3(0.0f)}, {0.5, glm::vec3(1.0f)}}};
		const std::string Fbx =
			FTestFbxWriter::Write({{"Base", -1, glm::vec3(0.0f)}},
								  {},
								  {{"Take 001", 0.5, {Curve}}, {"Take 001", 0.5, {Curve}}, {"", 0.5, {Curve}}});
		const FAnimationImportResult Import = ImportAnimationsFromMemory(GetBytes(Fbx), Fbx.size(), "Takes.fbx");
		REQUIRE_MESSAGE(Import.Data.has_value(), Import.Error);
		REQUIRE(Import.Data->Animations.size() == 3);
		CHECK(Import.Data->Animations[0].Name == "Take 001");
		CHECK(Import.Data->Animations[1].Name == "Take 001 (2)");
		CHECK(Import.Data->Animations[2].Name == "Animation");
	}

	TEST_CASE("Skeletons and animations are assets")
	{
		const std::filesystem::path Root = std::filesystem::temp_directory_path() / "PolygonPounderAnimationAssets";
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
		{
			std::ofstream(Root / "Pole.fbx", std::ios::binary) << MakePoleFbx();
			std::ofstream(Root / "Still.fbx", std::ios::binary)
				<< FTestFbxWriter::Write({{"Base", -1, glm::vec3(0.0f)}}, {}, {});
			std::ofstream(Root / "Bad.fbx", std::ios::binary) << "not a model";
		}
		FAnimationLibrary Library;
		FAssetManager Assets(Root);
		RegisterAnimationAssets(Assets, Library);
		const FScopedLogCapture Log(ELogVerbosity::Log);

		const uint32 Skeleton = Assets.Load(EAssetType::Skeleton, "Pole.fbx");
		REQUIRE(Library.FindSkeleton(Skeleton) != nullptr);
		CHECK(Library.FindSkeleton(Skeleton)->FindBone("Tip") >= 0);
		CHECK(Assets.Load(EAssetType::Skeleton, "Pole.fbx") == Skeleton);

		const uint32 Slide = Assets.Load(EAssetType::Animation, "Pole.fbx#Slide");
		REQUIRE(Library.FindAnimation(Slide) != nullptr);
		CHECK(Library.FindAnimation(Slide)->Name == "Slide");
		CHECK(Assets.GetAssetPath(EAssetType::Animation, Slide) == "Pole.fbx#Slide");
		// The file alone is its first one, and the log tells of the others.
		const uint32 First = Assets.Load(EAssetType::Animation, "Pole.fbx");
		REQUIRE(Library.FindAnimation(First) != nullptr);
		CHECK(Library.FindAnimation(First)->Name == "Bend");
		CHECK(Log.Count("'Bend', 'Slide'") == 1);

		CHECK(Assets.Load(EAssetType::Animation, "Pole.fbx#Nod") == InvalidAssetId);
		CHECK(Log.Count("'Pole.fbx' has no animation 'Nod'; its animations are 'Bend', 'Slide'") == 1);
		CHECK(Assets.Load(EAssetType::Animation, "Still.fbx") == InvalidAssetId);
		CHECK(Log.Count("'Still.fbx' has no animations") == 1);
		CHECK(Assets.Load(EAssetType::Skeleton, "Bad.fbx") == InvalidAssetId);
		CHECK(Assets.Load(EAssetType::Animation, "Missing.fbx") == InvalidAssetId);
		CHECK(Assets.CanListParts(EAssetType::Animation));
		CHECK_FALSE(Assets.CanListParts(EAssetType::Skeleton));
		const std::vector<std::string> Parts = {"Pole.fbx#Bend", "Pole.fbx#Slide"};
		CHECK(Assets.ListParts(EAssetType::Animation, "Pole.fbx") == Parts);
		CHECK(Assets.ListParts(EAssetType::Animation, "./Pole.fbx#Bend") == Parts);
		CHECK(Assets.ListParts(EAssetType::Animation, "Still.fbx").empty());
		CHECK(Assets.ListParts(EAssetType::Animation, "../Pole.fbx").empty());
		CHECK(Assets.ListParts(EAssetType::Animation, "").empty());
		CHECK(Assets.ListParts(EAssetType::Skeleton, "Pole.fbx").empty());
		CHECK(Library.FindSkeleton(InvalidSkeletonId) == nullptr);
		CHECK(Library.FindAnimation(InvalidAnimationId) == nullptr);
		std::filesystem::remove_all(Root);
	}
}
