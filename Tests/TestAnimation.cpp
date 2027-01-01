#include <doctest/doctest.h>

#include "AnimatedFbx.h"
#include "LogCapture.h"

#include "Core/Animation.h"
#include "Core/AnimationAssets.h"
#include "Core/AnimationEvents.h"
#include "Core/AnimationImport.h"
#include "Core/MeshImport.h"
#include "Core/Scene.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <string>
#include <utility>
#include <vector>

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
		Library.Update(Scene, 1001.5f);
		CHECK(Player.Position == doctest::Approx(0.5f).epsilon(0.001));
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

	TEST_CASE_FIXTURE(FAnimationFixture, "A player says which events its animation came to")
	{
		FAnimationClip Clip = MakeClip("Steps", 2.0f, glm::vec3(0.0f), glm::vec3(2.0f, 0.0f, 0.0f));
		Clip.Events = {{1.5f, "Right"}, {0.5f, "Left"}, {0.0f, "Start"}, {9.0f, "End"}, {-1.0f, "Early"}};
		const FAnimationId Steps = Library.AddAnimation(Clip);
		// Put in order, and into the animation.
		const std::vector<FAnimationEvent>& Kept = Library.FindAnimation(Steps)->Events;
		REQUIRE(Kept.size() == 5);
		CHECK(Kept[0].Name == "Start");
		CHECK(Kept[1].Name == "Early");
		CHECK(Kept[1].Time == 0.0f);
		CHECK(Kept[4].Time == 2.0f);

		using FNames = std::vector<std::string>;
		FAnimationPlayerComponent& Player = Add(Steps);
		const auto PlayOn = [&](float Seconds)
		{
			Library.Update(Scene, Seconds);
			return Player.Events;
		};
		// Nothing comes while time stands still, and nothing is lost by that.
		CHECK(PlayOn(0.0f).empty());
		CHECK(PlayOn(0.25f) == FNames{"Start", "Early"});
		CHECK(PlayOn(0.25f) == FNames{"Left"});
		CHECK(PlayOn(0.25f).empty());
		CHECK(PlayOn(1.25f) == FNames{"Right", "End"});
		// It stands at the very end, and then begins again.
		CHECK(Player.Position == 2.0f);
		CHECK(PlayOn(0.5f) == FNames{"Start", "Early", "Left"});
		CHECK(Player.Position == 0.5f);
		CHECK(PlayOn(2.0f) == FNames{"Right", "End", "Start", "Early", "Left"});
		// A long wait says them a few times, not a thousand.
		const size_t NumAfterLong = PlayOn(2000.0f).size();
		CHECK(NumAfterLong == 15);
		CHECK(Player.Position == doctest::Approx(0.5f));

		// A jump passes over what is between, but not over what is there.
		Player.Position = 1.5f;
		CHECK(PlayOn(0.25f) == FNames{"Right"});
		// Backwards.
		Player.PlayRate = -2.0f;
		CHECK(PlayOn(0.25f) == FNames{"Right"});
		CHECK(PlayOn(1.0f) == FNames{"Left", "Early", "Start", "End", "Right"});
		CHECK(Player.Position == doctest::Approx(1.25f));

		// What fades out is silent, and so is what does not play.
		Player.PlayRate = 1.0f;
		Player.Play(Walk);
		CHECK(PlayOn(0.1f).empty());
		Player.Play(Steps, false);
		Player.bPlaying = false;
		CHECK(PlayOn(1.0f).empty());
		Player.bPlaying = true;
		CHECK(PlayOn(5.0f) == FNames{"Start", "Early", "Left", "Right", "End"});
		CHECK(Player.bFinished);
		CHECK(PlayOn(1.0f).empty());

		// Of a pose they come once, when it is taken.
		FAnimationClip Pose = MakeClip("Pose", 0.0f, glm::vec3(0.0f), glm::vec3(0.0f));
		Pose.Events = {{0.0f, "Posed"}};
		Player.Play(Library.AddAnimation(Pose));
		CHECK(PlayOn(0.1f) == FNames{"Posed"});
		CHECK(PlayOn(0.1f).empty());
		Library.SetEvents(Steps, {{0.1f, "Other"}});
		Player.Play(Steps);
		CHECK(PlayOn(0.2f) == FNames{"Other"});
		Library.SetEvents(InvalidAnimationId, {});
	}

	TEST_CASE("A layer moves its bone and those that hang from it, and fades in and out")
	{
		// Hips with a leg and a spine, which has an arm.
		FAnimationLibrary Library;
		std::vector<FSkeletonBone> Bones(4);
		const char* const Names[] = {"Hips", "Leg", "Spine", "Arm"};
		const int32 Parents[] = {-1, 0, 0, 2};
		for (size_t Index = 0; Index < Bones.size(); ++Index)
		{
			Bones[Index].Name = Names[Index];
			Bones[Index].Parent = Parents[Index];
		}
		const FSkeletonId Skeleton = Library.AddSkeleton(FSkeleton(Bones));
		const auto MakePose = [&](const char* Name, float X)
		{
			FAnimationClip Clip;
			Clip.Name = Name;
			Clip.Duration = 1.0f;
			for (const char* Bone : Names)
			{
				FAnimationTrack Track;
				Track.Bone = Bone;
				Track.Positions = {{0.0f, glm::vec3(X, 0.0f, 0.0f)}, {1.0f, glm::vec3(X, 1.0f, 0.0f)}};
				Clip.Tracks.push_back(Track);
			}
			return Library.AddAnimation(Clip);
		};
		const FAnimationId Run = MakePose("Run", 1.0f);
		const FAnimationId Reload = MakePose("Reload", 10.0f);
		const FAnimationId Wave = MakePose("Wave", 20.0f);

		FScene Scene;
		FRegistry& Registry = Scene.GetRegistry();
		const FEntity Model = Scene.CreateEntity("Model");
		FAnimationPlayerComponent& Player = Registry.AddComponent<FAnimationPlayerComponent>(Model);
		Player.SkeletonId = Skeleton;
		Player.AnimationId = Run;
		Player.bPlaying = false;
		FAnimationLayerComponent& Layer = Registry.AddComponent<FAnimationLayerComponent>(Model);
		Layer.Bone = "Spine";
		Layer.BlendTime = 0.5f;
		const auto GetBone = [&](const char* Name) { return glm::vec3((*Player.Pose.FindBone(Name))[3]); };

		// Without an animation it does nothing.
		Library.Update(Scene, 0.1f);
		CHECK(GetBone("Arm").x == doctest::Approx(3.0f));
		Layer.Play(Reload);
		Library.Update(Scene, 0.25f);
		CHECK(Layer.Fade == doctest::Approx(0.5f));
		CHECK(Layer.Duration == 1.0f);
		// Halfway from 1 to 10, for the spine and for the arm, and the legs run on.
		CHECK(GetBone("Hips").x == doctest::Approx(1.0f));
		CHECK(GetBone("Leg").x == doctest::Approx(2.0f));
		CHECK(GetBone("Spine").x == doctest::Approx(1.0f + 5.5f));
		CHECK(GetBone("Arm").x == doctest::Approx(1.0f + 11.0f));
		Library.Update(Scene, 0.25f);
		CHECK(GetBone("Arm").x == doctest::Approx(21.0f));
		CHECK(GetBone("Spine").y == doctest::Approx(0.5f));
		Layer.Weight = 0.5f;
		Library.Update(Scene, 0.0f);
		CHECK(GetBone("Spine").x == doctest::Approx(6.5f));
		Layer.Weight = 1.0f;

		// Another one blends over from it.
		Layer.Play(Wave);
		Library.Update(Scene, 0.25f);
		CHECK(Layer.Fade == 1.0f);
		CHECK(GetBone("Spine").x == doctest::Approx(1.0f + 15.0f));
		Library.Update(Scene, 0.75f);
		CHECK(Layer.bFinished);
		CHECK(Layer.Fade == 0.0f);
		// Once it has come to its end, it fades out.
		CHECK(GetBone("Arm").x == doctest::Approx(3.0f));
		// The same one again, and after that the other, from its beginning and at once.
		Layer.Play(Wave);
		Layer.BlendTime = 0.0f;
		Library.Update(Scene, 0.25f);
		CHECK(Layer.Position == doctest::Approx(0.25f));
		CHECK(GetBone("Spine").x == doctest::Approx(21.0f));
		Layer.AnimationId = Reload;
		Library.Update(Scene, 0.5f);
		CHECK(Layer.Position == doctest::Approx(0.5f));
		CHECK(GetBone("Spine").x == doctest::Approx(11.0f));
		Layer.BlendTime = 0.5f;
		Layer.Stop();
		Library.Update(Scene, 0.25f);
		CHECK(GetBone("Spine").x == doctest::Approx(6.5f));
		CHECK(Layer.Duration == 0.0f);
		Library.Update(Scene, 0.5f);
		CHECK(GetBone("Spine").x == doctest::Approx(2.0f));
		CHECK_FALSE(Layer.Current.has_value());
		CHECK(Layer.Position == 0.0f);

		// Later ones in the Outliner lie over those before, whenever they were made.
		const FEntity Second = Scene.CreateEntity("Second");
		const FEntity First = Scene.CreateEntity("First");
		const FEntity Folder = Scene.CreateEntity("Folder");
		REQUIRE(Scene.SetParent(Folder, Model));
		REQUIRE(Scene.SetParent(First, Folder));
		REQUIRE(Scene.SetParent(Second, Model));
		for (const auto& [Entity, Animation] : {std::pair(Second, Wave), std::pair(First, Reload)})
		{
			FAnimationLayerComponent& Each = Registry.AddComponent<FAnimationLayerComponent>(Entity);
			Each.BlendTime = 0.0f;
			Each.Play(Animation, true);
		}
		Library.Update(Scene, 0.1f);
		CHECK(GetBone("Hips").x == doctest::Approx(20.0f));
		REQUIRE(Scene.SetParent(First, Model));
		Library.Update(Scene, 0.1f);
		CHECK(GetBone("Hips").x == doctest::Approx(10.0f));
		// The editor shows them too, where their Position is.
		Registry.GetComponent<FAnimationLayerComponent>(First).Position = 0.75f;
		Library.UpdatePoses(Scene);
		CHECK(GetBone("Hips").x == doctest::Approx(10.0f));
		CHECK(GetBone("Hips").y == doctest::Approx(0.75f));
		CHECK(Registry.GetComponent<FAnimationLayerComponent>(First).Duration == 1.0f);
	}

	TEST_CASE("An additive layer adds what its animation does since its first frame")
	{
		FAnimationLibrary Library;
		FSkeletonBone Bone;
		Bone.Name = "Head";
		const FSkeletonId Skeleton = Library.AddSkeleton(FSkeleton({Bone}));
		const auto MakeTurn = [&](const char* Name, float FromDegrees, float ToDegrees, float Height, float Scale)
		{
			const glm::vec3 Up(0.0f, 1.0f, 0.0f);
			FAnimationClip Clip;
			Clip.Name = Name;
			Clip.Duration = 1.0f;
			FAnimationTrack Track;
			Track.Bone = "Head";
			Track.Positions = {{0.0f, glm::vec3(0.0f, 5.0f, 0.0f)}, {1.0f, glm::vec3(0.0f, 5.0f + Height, 0.0f)}};
			Track.Rotations = {{0.0f, glm::angleAxis(glm::radians(FromDegrees), Up)},
							   {1.0f, glm::angleAxis(glm::radians(ToDegrees), Up)}};
			Track.Scales = {{0.0f, glm::vec3(2.0f, 0.0f, 2.0f)}, {1.0f, glm::vec3(2.0f * Scale, 3.0f, 2.0f * Scale)}};
			Clip.Tracks.push_back(Track);
			return Library.AddAnimation(Clip);
		};
		FScene Scene;
		const FEntity Model = Scene.CreateEntity("Model");
		FAnimationPlayerComponent& Player = Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Model);
		Player.SkeletonId = Skeleton;
		Player.AnimationId = MakeTurn("Look", 30.0f, 30.0f, 0.0f, 1.0f);
		Player.bPlaying = false;
		FAnimationLayerComponent& Layer = Scene.GetRegistry().AddComponent<FAnimationLayerComponent>(Model);
		Layer.bAdditive = true;
		Layer.AnimationId = MakeTurn("Nod", 50.0f, 90.0f, 2.0f, 3.0f);
		Layer.bPlaying = false;
		Layer.BlendTime = 0.0f;
		const auto CheckPose = [&](float Degrees, float Height, float Width)
		{
			Library.Update(Scene, 0.1f);
			const glm::mat4 Pose = *Player.Pose.FindBone("Head");
			CHECK(Pose[3].y == doctest::Approx(Height));
			const glm::vec3 Side(Pose[0]);
			CHECK(glm::length(Side) == doctest::Approx(Width));
			CHECK(glm::degrees(std::atan2(-Side.z, Side.x)) == doctest::Approx(Degrees));
		};
		// At its beginning it adds nothing, wherever it looks itself.
		CheckPose(30.0f, 5.0f, 2.0f);
		Layer.Position = 1.0f;
		CheckPose(30.0f + 40.0f, 7.0f, 6.0f);
		Layer.Weight = 0.5f;
		CheckPose(30.0f + 20.0f, 6.0f, 4.0f);
		Layer.Weight = std::numeric_limits<float>::quiet_NaN();
		CheckPose(30.0f, 5.0f, 2.0f);
	}

	TEST_CASE_FIXTURE(FAnimationFixture, "Layers without a bone or a player do nothing, and say why once")
	{
		const FScopedLogCapture Log(ELogVerbosity::Warning);
		Add(Wait);
		const FEntity Alone = Scene.CreateEntity("Alone");
		Scene.GetRegistry().AddComponent<FAnimationLayerComponent>(Alone).Bone = "Spine";
		FAnimationLayerComponent& Layer = Scene.GetRegistry().AddComponent<FAnimationLayerComponent>(Entity);
		Layer.Bone = "Wing";
		Layer.Play(Walk, true);
		Library.Update(Scene, 1.0f);
		Library.Update(Scene, 0.1f);
		CHECK(IsNear(GetBone(), glm::vec3(0.0f, 10.0f, 0.0f)));
		CHECK(Log.Count("'Player' has an animation layer from the bone 'Wing', which its model does not have") == 1);
		CHECK(Log.Count("'Alone' has an animation layer from the bone 'Spine', but no entity above it") == 1);
		// Its time passes all the same, so events come.
		CHECK(Layer.Position > 1.0f);
	}

	TEST_CASE("The events of a model's animations are in a file beside it")
	{
		const std::filesystem::path Root = std::filesystem::temp_directory_path() / "PolygonPounderAnimationEvents";
		std::filesystem::remove_all(Root);
		std::filesystem::create_directories(Root);
		const std::filesystem::path Model = Root / "Pole.fbx";
		std::ofstream(Model, std::ios::binary) << MakePoleFbx();
		const std::filesystem::path File = Root / "Pole.fbx.events.json";
		CHECK(GetAnimationEventsFile(Model) == File);
		CHECK(LoadAnimationEvents(Model).value().empty());

		FAnimationEvents Events;
		Events["Bend"] = {{0.25f, "Creak"}, {0.5f, "Snap"}};
		Events["Slide"] = {};
		std::string Error;
		REQUIRE(SaveAnimationEvents(Model, Events, Error));
		FAnimationEvents Loaded = LoadAnimationEvents(Model).value();
		REQUIRE(Loaded.size() == 1);
		REQUIRE(Loaded["Bend"].size() == 2);
		CHECK(Loaded["Bend"][0].Time == 0.25f);
		CHECK(Loaded["Bend"][1].Name == "Snap");

		FAnimationLibrary Library;
		FAssetManager Assets(Root);
		RegisterAnimationAssets(Assets, Library);
		for (const char* Reference : {"Pole.fbx", "Pole.fbx#Bend"})
		{
			const FAnimationClip* Clip = Library.FindAnimation(Assets.Load(EAssetType::Animation, Reference));
			REQUIRE(Clip != nullptr);
			REQUIRE(Clip->Events.size() == 2);
			CHECK(Clip->Events[0].Name == "Creak");
		}
		CHECK(Library.FindAnimation(Assets.Load(EAssetType::Animation, "Pole.fbx#Slide"))->Events.empty());

		// Without events there is no file.
		REQUIRE(SaveAnimationEvents(Model, {}, Error));
		CHECK_FALSE(std::filesystem::exists(File));
		REQUIRE(SaveAnimationEvents(Model, {}, Error));
		CHECK_FALSE(SaveAnimationEvents(Root / "Nowhere" / "Pole.fbx", Events, Error));
		CHECK(Error.find("Cannot write") != std::string::npos);

		// People and agents write it too: what is wrong is said, and the rest counts.
		const auto Load = [&](const std::string& Text)
		{
			std::ofstream(File, std::ios::binary) << Text;
			return LoadAnimationEvents(Model);
		};
		const std::string Head = R"({ "Format": "PolygonPounder.AnimationEvents", "Version": 1)";
		const FScopedLogCapture Log(ELogVerbosity::Warning);
		Loaded = Load(Head + R"(, "Animations": { "Bend": [{ "Time": 1, "Name": "Good" }, { "Time": -1, "Name": "Bad" },
			{ "Time": 1 }, { "Name": "Never" }, 7], "Slide": 3 } })")
					 .value();
		REQUIRE(Loaded.size() == 1);
		REQUIRE(Loaded["Bend"].size() == 1);
		CHECK(Loaded["Bend"][0].Name == "Good");
		CHECK(Log.Count("Pole.fbx.events.json: 'Bend': the event 'Bad' needs a Time") == 1);
		CHECK(Log.Count("'Bend': an event needs a Name") == 1);
		CHECK(Log.Count("the event 'Never' needs a Time") == 1);
		CHECK(Log.Count("an event is an object") == 1);
		CHECK(Log.Count("the events of 'Slide' are not a list") == 1);
		CHECK_FALSE(Load(Head + "}").has_value());
		CHECK(Log.Count("\"Animations\" is not an object") == 1);
		CHECK_FALSE(Load("[1, 2]").has_value());
		CHECK_FALSE(
			Load(R"({ "Format": "PolygonPounder.AnimationEvents", "Version": 2, "Animations": {} })").has_value());
		CHECK(Log.Count("not \"Format\"") == 2);
		CHECK_FALSE(Load("{ Nonsense").has_value());

		// What the editor saves for one animation leaves the others alone, and a file with a mistake in it too.
		const FAnimationId Bend = Assets.Find(EAssetType::Animation, "Pole.fbx#Bend");
		CHECK_FALSE(SaveAnimationEventsOf(Assets, Library, Bend, {{0.1f, "New"}}, Error));
		CHECK(Error.find("Pole.fbx.events.json cannot be read") != std::string::npos);
		CHECK(Library.FindAnimation(Bend)->Events.size() == 2);
		REQUIRE(SaveAnimationEvents(Model, {{"Slide", {{0.0f, "Scrape"}}}}, Error));
		REQUIRE(SaveAnimationEventsOf(Assets, Library, Bend, {{0.1f, "New"}}, Error));
		Loaded = LoadAnimationEvents(Model).value();
		CHECK(Loaded["Slide"].size() == 1);
		REQUIRE(Loaded["Bend"].size() == 1);
		CHECK(Loaded["Bend"][0].Name == "New");
		for (const char* Reference : {"Pole.fbx", "Pole.fbx#Bend"})
		{
			CHECK(Library.FindAnimation(Assets.Find(EAssetType::Animation, Reference))->Events.size() == 1);
		}
		CHECK_FALSE(SaveAnimationEventsOf(Assets, Library, Library.AddAnimation({}), {}, Error));
		std::filesystem::remove_all(Root);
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
