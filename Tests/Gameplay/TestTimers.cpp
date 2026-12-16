#include "Gameplay/TimerManager.h"
#include "WorldFixture.h"

#include <doctest/doctest.h>

#include <string>
#include <vector>

TEST_CASE("Timers call their function once it is due, once or again and again")
{
	FTimerManager Timers;
	int Once = 0;
	int Loop = 0;
	FTimerHandle OnceHandle;
	FTimerHandle LoopHandle;
	Timers.SetTimer(OnceHandle, [&Once]() { ++Once; }, 1.0f);
	Timers.SetTimer(LoopHandle, [&Loop]() { ++Loop; }, 0.5f, true);
	CHECK(OnceHandle.IsValid());
	CHECK(OnceHandle != LoopHandle);
	CHECK(Timers.GetTimerRate(OnceHandle) == 1.0f);
	CHECK(Timers.GetTimerRemaining(OnceHandle) == doctest::Approx(1.0f));
	CHECK(Timers.GetTimerElapsed(OnceHandle) == doctest::Approx(0.0f));

	Timers.Tick(0.4f);
	CHECK(Once == 0);
	CHECK(Loop == 0);
	CHECK(Timers.GetTimerRemaining(OnceHandle) == doctest::Approx(0.6f));
	CHECK(Timers.GetTimerElapsed(OnceHandle) == doctest::Approx(0.4f));
	Timers.Tick(0.6f);
	CHECK(Once == 1);
	CHECK(Loop == 2);
	// A timer that ran out is gone; its handle still says that one was set.
	CHECK_FALSE(Timers.TimerExists(OnceHandle));
	CHECK(OnceHandle.IsValid());
	CHECK(Timers.GetTimerRemaining(OnceHandle) == -1.0f);
	CHECK(Timers.GetTimerRate(OnceHandle) == -1.0f);
	CHECK(Timers.TimerExists(LoopHandle));

	// A long frame calls a looping timer as often as it came due.
	Timers.Tick(1.6f);
	CHECK(Loop == 5);
	CHECK(Timers.GetTimerRemaining(LoopHandle) == doctest::Approx(0.4f));
	CHECK(Once == 1);
}

TEST_CASE("A first delay comes before the rate, and setting a handle again replaces its timer")
{
	FTimerManager Timers;
	std::vector<std::string> Calls;
	FTimerHandle Handle;
	Timers.SetTimer(Handle, [&Calls]() { Calls.push_back("A"); }, 1.0f, true, 0.0f);
	Timers.Tick(0.0f);
	CHECK(Calls == std::vector<std::string>{"A"});
	Timers.Tick(1.0f);
	CHECK(Calls.size() == 2);

	const FTimerHandle Before = Handle;
	Timers.SetTimer(Handle, [&Calls]() { Calls.push_back("B"); }, 2.0f, false, 0.5f);
	CHECK(Handle != Before);
	CHECK_FALSE(Timers.TimerExists(Before));
	Timers.Tick(0.5f);
	CHECK(Calls.back() == "B");
	CHECK(Calls.size() == 3);

	// A rate of 0 only clears.
	Timers.SetTimer(Handle, [&Calls]() { Calls.push_back("C"); }, 1.0f);
	Timers.SetTimer(Handle, [&Calls]() { Calls.push_back("D"); }, 0.0f);
	CHECK_FALSE(Handle.IsValid());
	Timers.Tick(5.0f);
	CHECK(Calls.size() == 3);
}

TEST_CASE("Timers due together are called in the order they were set, the earliest first")
{
	FTimerManager Timers;
	std::vector<int> Order;
	FTimerHandle Handles[3];
	Timers.SetTimer(Handles[0], [&Order]() { Order.push_back(0); }, 0.3f);
	Timers.SetTimer(Handles[1], [&Order]() { Order.push_back(1); }, 0.1f);
	Timers.SetTimer(Handles[2], [&Order]() { Order.push_back(2); }, 0.1f);
	Timers.Tick(1.0f);
	CHECK(Order == std::vector<int>{1, 2, 0});
}

TEST_CASE("Timers are paused, cleared and set again from within timers")
{
	FTimerManager Timers;
	int Calls = 0;
	FTimerHandle Handle;
	Timers.SetTimer(Handle, [&Calls]() { ++Calls; }, 1.0f, true);
	Timers.Tick(0.25f);
	Timers.PauseTimer(Handle);
	CHECK(Timers.TimerExists(Handle));
	CHECK(Timers.IsTimerPaused(Handle));
	CHECK_FALSE(Timers.IsTimerActive(Handle));
	Timers.Tick(10.0f);
	CHECK(Calls == 0);
	CHECK(Timers.GetTimerRemaining(Handle) == doctest::Approx(0.75f));
	Timers.UnPauseTimer(Handle);
	CHECK(Timers.IsTimerActive(Handle));
	Timers.Tick(0.75f);
	CHECK(Calls == 1);
	Timers.ClearTimer(Handle);
	CHECK_FALSE(Handle.IsValid());
	Timers.Tick(5.0f);
	CHECK(Calls == 1);
	// Clearing what is not there does nothing.
	Timers.ClearTimer(Handle);
	Timers.PauseTimer(Handle);
	CHECK_FALSE(Timers.IsTimerPaused(Handle));

	// A timer that clears itself is not called again, and timers set while timers run wait for the next frame.
	FTimerHandle Self;
	int SelfCalls = 0;
	int Later = 0;
	Timers.SetTimer(
		Self,
		[&]()
		{
			++SelfCalls;
			Timers.ClearTimer(Self);
			Timers.SetTimerForNextTick([&Later]() { ++Later; });
		},
		0.1f,
		true);
	Timers.Tick(1.0f);
	CHECK(SelfCalls == 1);
	CHECK(Later == 0);
	Timers.Tick(0.0f);
	CHECK(Later == 1);
	Timers.Tick(1.0f);
	CHECK(Later == 1);
}

TEST_CASE("Timers of an object end with it")
{
	FWorldFixture Fixture;
	const FEntity Entity = Fixture.AddEntity("Door", {{"TestActor", {}}});
	Fixture.Start();
	Fixture.Tick();
	ATestActor* Actor = Fixture.Get(Entity);
	REQUIRE(Actor != nullptr);
	FTimerManager& Timers = Fixture.World->GetTimerManager();
	int Owned = 0;
	FTimerHandle Member;
	FTimerHandle OwnedHandle;
	FTimerHandle Free;
	int FreeCalls = 0;
	Timers.SetTimer(Member, Actor, &ATestActor::Destroy, 1.0f);
	Timers.SetTimer(OwnedHandle, Actor, [&Owned]() { ++Owned; }, 0.5f, true, 0.5f);
	Timers.SetTimer(Free, [&FreeCalls]() { ++FreeCalls; }, 0.5f, true);
	Fixture.Tick(0.5);
	CHECK(Owned == 1);
	// The member timer destroys the actor, which takes its other timer with it.
	Fixture.Tick(0.5);
	CHECK(Fixture.World->GetActor(Entity) == nullptr);
	CHECK_FALSE(Timers.TimerExists(OwnedHandle));
	CHECK(Timers.TimerExists(Free));
	Fixture.Tick(0.5);
	CHECK(Owned == 1);
	CHECK(FreeCalls == 3);

	Timers.ClearAllTimers();
	CHECK_FALSE(Timers.TimerExists(Free));
}

TEST_CASE("Actors live as long as their life span says")
{
	FWorldFixture Fixture;
	const FEntity Short = Fixture.AddEntity("Short", {{"TestActor", {}}});
	const FEntity Long = Fixture.AddEntity("Long", {{"TestActor", {}}});
	ATestActor::OnBeginPlay = [](ATestActor& Actor)
	{
		if (Actor.GetName() == "Short")
		{
			Actor.SetLifeSpan(1.0f);
		}
	};
	Fixture.Start();
	// It begins to play in the frame, and the frame's time counts.
	Fixture.Tick(0.5);
	ATestActor* LongActor = Fixture.Get(Long);
	REQUIRE(LongActor != nullptr);
	CHECK(LongActor->GetLifeSpan() == 0.0f);
	CHECK(Fixture.Get(Short)->GetLifeSpan() == doctest::Approx(0.5f));
	Fixture.Tick(0.5);
	CHECK_FALSE(Fixture.Scene.GetRegistry().IsValid(Short));

	// A later call replaces the life span, and 0 means for ever.
	LongActor->SetLifeSpan(1.0f);
	Fixture.Tick(0.5);
	LongActor->SetLifeSpan(2.0f);
	Fixture.Tick(1.0);
	CHECK(Fixture.Scene.GetRegistry().IsValid(Long));
	LongActor->SetLifeSpan(0.0f);
	CHECK(LongActor->GetLifeSpan() == 0.0f);
	Fixture.Tick(5.0);
	CHECK(Fixture.Scene.GetRegistry().IsValid(Long));

	// An initial life span, set in the constructor, counts from BeginPlay.
	AActor* Projectile = Fixture.World->SpawnActor<ATestProjectile>();
	REQUIRE(Projectile != nullptr);
	CHECK(Projectile->GetLifeSpan() == doctest::Approx(2.0f));
	const FEntity ProjectileEntity = Projectile->GetEntity();
	Fixture.Tick(1.5);
	CHECK(Fixture.Scene.GetRegistry().IsValid(ProjectileEntity));
	Fixture.Tick(0.5);
	CHECK_FALSE(Fixture.Scene.GetRegistry().IsValid(ProjectileEntity));
}
