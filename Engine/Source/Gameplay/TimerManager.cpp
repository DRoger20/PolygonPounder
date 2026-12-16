#include "Gameplay/TimerManager.h"

#include <algorithm>

void FTimerManager::SetTimer(FTimerHandle& InOutHandle,
							 const UObject* Owner,
							 std::function<void()> Function,
							 float Rate,
							 bool bLoop,
							 float FirstDelay)
{
	ClearTimer(InOutHandle);
	if (Rate <= 0.0f || !Function)
	{
		return;
	}
	FTimer& Timer = Timers.emplace_back();
	Timer.Id = NextId++;
	Timer.Owner = Owner;
	Timer.Function = std::move(Function);
	Timer.Rate = Rate;
	Timer.bLoop = bLoop;
	Timer.Due = Time + (FirstDelay >= 0.0f ? FirstDelay : Rate);
	InOutHandle.Id = Timer.Id;
}

void FTimerManager::SetTimerForNextTick(std::function<void()> Function)
{
	// Due now, it is called in the next Tick, as timers set while one runs wait for the next.
	FTimerHandle Handle;
	SetTimer(Handle, nullptr, std::move(Function), 1.0f, false, 0.0f);
}

void FTimerManager::ClearTimer(FTimerHandle& InOutHandle)
{
	const uint64 Id = InOutHandle.Id;
	std::erase_if(Timers, [Id](const FTimer& Timer) { return Timer.Id == Id; });
	InOutHandle.Invalidate();
}

void FTimerManager::ClearAllTimersForObject(const UObject* Object)
{
	if (Object != nullptr)
	{
		std::erase_if(Timers, [Object](const FTimer& Timer) { return Timer.Owner == Object; });
	}
}

void FTimerManager::ClearAllTimers()
{
	Timers.clear();
}

void FTimerManager::PauseTimer(FTimerHandle Handle)
{
	if (FTimer* Timer = Find(Handle); Timer != nullptr && !Timer->bPaused)
	{
		Timer->Due = GetRemaining(*Timer);
		Timer->bPaused = true;
	}
}

void FTimerManager::UnPauseTimer(FTimerHandle Handle)
{
	if (FTimer* Timer = Find(Handle); Timer != nullptr && Timer->bPaused)
	{
		Timer->Due = Time + Timer->Due;
		Timer->bPaused = false;
	}
}

bool FTimerManager::TimerExists(FTimerHandle Handle) const
{
	return Find(Handle) != nullptr;
}

bool FTimerManager::IsTimerActive(FTimerHandle Handle) const
{
	const FTimer* Timer = Find(Handle);
	return Timer != nullptr && !Timer->bPaused;
}

bool FTimerManager::IsTimerPaused(FTimerHandle Handle) const
{
	const FTimer* Timer = Find(Handle);
	return Timer != nullptr && Timer->bPaused;
}

float FTimerManager::GetTimerRemaining(FTimerHandle Handle) const
{
	const FTimer* Timer = Find(Handle);
	return Timer != nullptr ? static_cast<float>(GetRemaining(*Timer)) : -1.0f;
}

float FTimerManager::GetTimerElapsed(FTimerHandle Handle) const
{
	const FTimer* Timer = Find(Handle);
	return Timer != nullptr ? Timer->Rate - static_cast<float>(GetRemaining(*Timer)) : -1.0f;
}

float FTimerManager::GetTimerRate(FTimerHandle Handle) const
{
	const FTimer* Timer = Find(Handle);
	return Timer != nullptr ? Timer->Rate : -1.0f;
}

void FTimerManager::Tick(float DeltaSeconds)
{
	Time += DeltaSeconds;
	// Timers set from here on wait for the next frame.
	const uint64 FirstNewId = NextId;
	while (true)
	{
		// The functions may set and clear timers, so the list is searched again after each.
		const FTimer* Next = nullptr;
		for (const FTimer& Timer : Timers)
		{
			if (Timer.bPaused || Timer.Id >= FirstNewId || Timer.Due > Time)
			{
				continue;
			}
			if (Next == nullptr || Timer.Due < Next->Due || (Timer.Due == Next->Due && Timer.Id < Next->Id))
			{
				Next = &Timer;
			}
		}
		if (Next == nullptr)
		{
			return;
		}
		// The timer may be cleared by the function it calls, which therefore has to be kept here.
		const std::function<void()> Function = Next->Function;
		const auto Found = Timers.begin() + (Next - Timers.data());
		if (Found->bLoop)
		{
			Found->Due += Found->Rate;
		}
		else
		{
			Timers.erase(Found);
		}
		Function();
	}
}

FTimerManager::FTimer* FTimerManager::Find(FTimerHandle Handle)
{
	const auto Found =
		std::find_if(Timers.begin(), Timers.end(), [&Handle](const FTimer& Timer) { return Timer.Id == Handle.Id; });
	return Handle.IsValid() && Found != Timers.end() ? &*Found : nullptr;
}

const FTimerManager::FTimer* FTimerManager::Find(FTimerHandle Handle) const
{
	return const_cast<FTimerManager*>(this)->Find(Handle);
}

double FTimerManager::GetRemaining(const FTimer& Timer) const
{
	return Timer.bPaused ? Timer.Due : std::max(0.0, Timer.Due - Time);
}
