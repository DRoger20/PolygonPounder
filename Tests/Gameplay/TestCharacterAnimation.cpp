#include "Core/Animation.h"
#include "Gameplay/CharacterAnimationComponent.h"
#include "Gameplay/CharacterMovementComponent.h"
#include "WorldFixture.h"

#include <doctest/doctest.h>

#include <map>
#include <string>

// The animations a character's model plays, and finding components below an actor.

namespace
{
/** A character whose model, below it, has an animation of a second for everything that characters do. */
struct FAnimatedFixture : FWorldFixture
{
	FAnimatedFixture()
	{
		for (const char* Name : {"Idle", "Walk", "Run", "Jump", "Fall", "Attack"})
		{
			FAnimationClip Clip;
			Clip.Name = Name;
			Clip.Duration = 1.0f;
			Ids[Name] = Library.AddAnimation(std::move(Clip));
		}
	}

	void Begin()
	{
		Hero = AddEntity("Hero", {{"TestCharacter", {}}, {"CharacterAnimationComponent", {}}});
		const FEntity Model = Scene.CreateEntity("Model");
		REQUIRE(Scene.SetParent(Model, Hero));
		Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Model);
		Start();
		Tick();
		Component = World->GetActor(Hero)->FindComponentByClass<UCharacterAnimationComponent>();
		REQUIRE(Component != nullptr);
		World->GetActor(Hero)->FindComponentByClass<UCharacterMovementComponent>()->MaxWalkSpeed = FastestWalk;
	}

	void SetAll()
	{
		Component->Idle.Id = Ids["Idle"];
		Component->Walk.Id = Ids["Walk"];
		Component->Run.Id = Ids["Run"];
		Component->Jump.Id = Ids["Jump"];
		Component->Fall.Id = Ids["Fall"];
	}

	/** A tick in which the character moves as told, as after a physics step, and the name of what its model plays. */
	std::string Move(const FVector& Velocity, bool bOnGround = true, double Seconds = 0.1)
	{
		FCharacterComponent& Character = Scene.GetRegistry().GetComponent<FCharacterComponent>(Hero);
		Character.Velocity = Velocity;
		Character.bOnGround = bOnGround;
		if (!bRides)
		{
			Cast<APawn>(World->GetActor(Hero))->AddMovementInput(Velocity / FastestWalk);
		}
		Tick(Seconds);
		Library.Update(Scene, static_cast<float>(Seconds));
		for (const auto& [Name, Id] : Ids)
		{
			if (GetPlayer().AnimationId == Id)
			{
				return Name;
			}
		}
		return "None";
	}

	FAnimationPlayerComponent& GetPlayer()
	{
		return Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Scene.GetChildren(Hero).front());
	}

	static constexpr float FastestWalk = 10.0f;
	FAnimationLibrary Library;
	std::map<std::string, FAnimationId> Ids;
	FEntity Hero;
	UCharacterAnimationComponent* Component = nullptr;
	/** Something else moves the character. */
	bool bRides = false;
};
} // namespace

TEST_CASE("Actors find components on their entity or below it, the closest to the top of the Outliner first")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Actor", {{"TestActor", {}}});
	const auto AddChild = [&](const char* Name, FEntity Parent)
	{
		const FEntity Child = Fixture.Scene.CreateEntity(Name);
		REQUIRE(Fixture.Scene.SetParent(Child, Parent));
		return Child;
	};
	const FEntity First = AddChild("First", Entity);
	const FEntity Below = AddChild("Below", First);
	const FEntity Second = AddChild("Second", Entity);
	const FEntity Other = Fixture.Scene.CreateEntity("Other");
	FRegistry& Registry = Fixture.Scene.GetRegistry();
	Registry.AddComponent<FAnimationPlayerComponent>(Other);
	Fixture.Start();
	Fixture.Tick();
	const AActor* Actor = Fixture.World->GetActor(Entity);
	REQUIRE(Actor != nullptr);
	CHECK_FALSE(Actor->FindComponentInChildren<FAnimationPlayerComponent>());

	Registry.AddComponent<FAnimationPlayerComponent>(Second).PlayRate = 2.0f;
	CHECK(Actor->FindComponentInChildren<FAnimationPlayerComponent>()->PlayRate == 2.0f);
	Registry.AddComponent<FAnimationPlayerComponent>(Below).PlayRate = 3.0f;
	CHECK(Actor->FindComponentInChildren<FAnimationPlayerComponent>()->PlayRate == 3.0f);
	Registry.AddComponent<FAnimationPlayerComponent>(Entity).PlayRate = 4.0f;
	CHECK(Actor->FindComponentInChildren<FAnimationPlayerComponent>()->PlayRate == 4.0f);
}

TEST_CASE("A character's model stands, walks and runs as fast as the character does")
{
	FAnimatedFixture Fixture;
	Fixture.Begin();
	// Without animations it does nothing.
	CHECK(Fixture.Move(FVector(1.0f, 0.0f, 0.0f)) == "None");
	Fixture.SetAll();
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");
	CHECK(Fixture.GetPlayer().PlayRate == 1.0f);
	CHECK(Fixture.Move(FVector(0.0f, 0.0f, -1.5f)) == "Walk");
	CHECK(Fixture.GetPlayer().PlayRate == doctest::Approx(1.0f));
	CHECK(Fixture.Move(FVector(0.75f, 0.0f, 0.0f)) == "Walk");
	CHECK(Fixture.GetPlayer().PlayRate == doctest::Approx(0.5f));
	CHECK(Fixture.GetPlayer().bLoop);
	// In the middle between the two speeds, 2.75, it changes over, and back only a little below.
	CHECK(Fixture.Move(FVector(2.7f, 0.0f, 0.0f)) == "Walk");
	CHECK(Fixture.Move(FVector(2.8f, 0.0f, 0.0f)) == "Run");
	CHECK(Fixture.Move(FVector(2.7f, 0.0f, 0.0f)) == "Run");
	CHECK(Fixture.GetPlayer().PlayRate == doctest::Approx(2.7f / 4.0f));
	CHECK(Fixture.Move(FVector(2.4f, 0.0f, 0.0f)) == "Walk");
	// On a platform that moves it stands.
	Fixture.bRides = true;
	CHECK(Fixture.Move(FVector(5.0f, 0.0f, 0.0f)) == "Idle");
	Fixture.bRides = false;

	// What is not set is left out.
	Fixture.Component->Run = FAnimationAsset();
	CHECK(Fixture.Move(FVector(6.0f, 0.0f, 0.0f)) == "Walk");
	CHECK(Fixture.GetPlayer().PlayRate == doctest::Approx(4.0f));
	Fixture.Component->Walk = FAnimationAsset();
	CHECK(Fixture.Move(FVector(6.0f, 0.0f, 0.0f)) == "Idle");
	CHECK(Fixture.GetPlayer().PlayRate == 1.0f);
	Fixture.Component->Run.Id = Fixture.Ids["Run"];
	CHECK(Fixture.Move(FVector(1.0f, 0.0f, 0.0f)) == "Run");
	Fixture.Component->RunSpeed = 0.0f;
	CHECK(Fixture.Move(FVector(1.0f, 0.0f, 0.0f)) == "Run");
	CHECK(Fixture.GetPlayer().PlayRate == 1.0f);
}

TEST_CASE("A character's model jumps, falls and lands")
{
	FAnimatedFixture Fixture;
	Fixture.Begin();
	Fixture.SetAll();
	const FVector Up(0.0f, 4.0f, 0.0f);
	const FVector Down(0.0f, -3.0f, 0.0f);
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");
	CHECK(Fixture.Move(Up, false) == "Jump");
	CHECK_FALSE(Fixture.GetPlayer().bLoop);
	CHECK(Fixture.Move(Down, false, 0.5) == "Jump");
	CHECK(Fixture.Move(Down, false, 0.5) == "Jump");
	CHECK(Fixture.GetPlayer().bFinished);
	CHECK(Fixture.Move(Down, false) == "Fall");
	CHECK(Fixture.GetPlayer().bLoop);
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");
	// The next one starts from the beginning.
	CHECK(Fixture.Move(Up, false) == "Jump");
	CHECK(Fixture.GetPlayer().Position == doctest::Approx(0.1f));
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f)) == "Walk");

	// Walking off an edge is no jump, and a step down is no fall.
	CHECK(Fixture.Move(FVector(1.5f, -0.5f, 0.0f), false) == "Walk");
	CHECK(Fixture.Move(FVector(1.5f, -1.5f, 0.0f), false) == "Fall");
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f)) == "Walk");

	// Without a Fall it stays in the jump's last pose.
	Fixture.Component->Fall = FAnimationAsset();
	CHECK(Fixture.Move(Up, false) == "Jump");
	CHECK(Fixture.Move(Down, false, 1.0) == "Jump");
	CHECK(Fixture.Move(Down, false, 1.0) == "Jump");
	CHECK(Fixture.GetPlayer().bFinished);
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");
	CHECK(Fixture.Move(Down, false) == "Idle");
	CHECK(Fixture.Move(Down, false) == "Jump");
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");

	// What flies does not fall.
	Fixture.Scene.GetRegistry().GetComponent<FCharacterComponent>(Fixture.Hero).GravityScale = 0.0f;
	CHECK(Fixture.Move(FVector(1.5f, 3.0f, 0.0f), false, 1.0) == "Walk");
	CHECK(Fixture.Move(FVector(1.5f, 3.0f, 0.0f), false, 1.0) == "Walk");
}

TEST_CASE("An attack plays once over what a character's model does, unless something ends it")
{
	FAnimatedFixture Fixture;
	Fixture.Begin();
	Fixture.SetAll();
	FAnimationAsset Attack;
	CHECK_FALSE(Fixture.Component->PlayAnimation(Attack));
	Attack.Id = Fixture.Ids["Attack"];
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f)) == "Walk");
	CHECK(Fixture.Component->PlayAnimation(Attack, 2.0f));
	CHECK(Fixture.Component->IsPlayingAnimation());
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f), true, 0.25) == "Attack");
	CHECK(Fixture.GetPlayer().Position == doctest::Approx(0.5f));
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f), true, 0.3) == "Attack");
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f)) == "Walk");
	CHECK_FALSE(Fixture.Component->IsPlayingAnimation());

	CHECK(Fixture.Component->PlayAnimation(Attack));
	CHECK(Fixture.Move(FVector(0.0f)) == "Attack");
	Fixture.Component->StopAnimation();
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");

	// Another animation put on the player itself ends it as well.
	CHECK(Fixture.Component->PlayAnimation(Attack));
	Fixture.GetPlayer().AnimationId = Fixture.Ids["Run"];
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");
	CHECK_FALSE(Fixture.Component->IsPlayingAnimation());

	// With a bone it plays on a layer, over the walk.
	CHECK(Fixture.Component->PlayAnimation(Attack, 2.0f, "Spine"));
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f), true, 0.25) == "Walk");
	CHECK(Fixture.Component->IsPlayingAnimation());
	const FEntity Model = Fixture.Scene.GetChildren(Fixture.Hero).front();
	FAnimationLayerComponent& Layer = Fixture.Scene.GetRegistry().GetComponent<FAnimationLayerComponent>(Model);
	CHECK(Layer.AnimationId == Attack.Id);
	CHECK(Layer.Bone == "Spine");
	CHECK_FALSE(Layer.bLoop);
	CHECK(Layer.Position == doctest::Approx(0.5f));
	CHECK(Layer.Fade == 1.0f);
	CHECK(Fixture.Move(FVector(1.5f, 0.0f, 0.0f), true, 0.3) == "Walk");
	CHECK(Fixture.Move(FVector(0.0f)) == "Idle");
	CHECK_FALSE(Fixture.Component->IsPlayingAnimation());
	CHECK(Fixture.Component->PlayAnimation(Attack, 1.0f, "Arm"));
	CHECK(Layer.Bone == "Arm");
	Fixture.Component->StopAnimation();
	CHECK_FALSE(Fixture.Component->IsPlayingAnimation());
	CHECK(Layer.AnimationId == InvalidAnimationId);
	// One that plays on all of it ends the one on the layer.
	CHECK(Fixture.Component->PlayAnimation(Attack, 1.0f, "Arm"));
	CHECK(Fixture.Component->PlayAnimation(Attack));
	CHECK(Layer.AnimationId == InvalidAnimationId);
	CHECK(Fixture.Move(FVector(0.0f)) == "Attack");

	// Without a model there is nothing to play it on.
	Fixture.Scene.DestroyEntity(Fixture.Scene.GetChildren(Fixture.Hero).front());
	CHECK_FALSE(Fixture.Component->PlayAnimation(Attack));
	Fixture.Tick();
}
