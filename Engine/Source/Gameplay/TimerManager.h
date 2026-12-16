#pragma once

#include "Core/CoreTypes.h"
#include "Gameplay/Object.h"

#include <functional>
#include <type_traits>
#include <vector>

/** Names a timer of a world's FTimerManager. A default one names none. */
struct FTimerHandle
{
	/** True once a timer was set with it, even if that timer has run out since: see FTimerManager::TimerExists. */
	bool IsValid() const { return Id != 0; }
	void Invalidate() { Id = 0; }

	bool operator==(const FTimerHandle&) const = default;

private:
	friend class FTimerManager;

	uint64 Id = 0;
};

/**
 * Calls functions later, once or again and again, after Unreal's: GetWorld()->GetTimerManager().SetTimer(...). Time is
 * the game's: timers run after the actors and components have ticked in a frame, and stop with the game.
 *
 * A timer calls a member function of an object, and ends with the object; or any function, which then has to keep the
 * objects it uses alive, or name an owner to end with.
 */
class FTimerManager
{
public:
	FTimerManager() = default;
	FTimerManager(const FTimerManager&) = delete;
	FTimerManager& operator=(const FTimerManager&) = delete;

	/**
	 * Calls Object's Function Rate seconds from now, or FirstDelay seconds from now when that is 0 or more, and every
	 * Rate seconds after that if bLoop. A frame longer than Rate calls a looping timer as often as it has come due. The
	 * handle names the new timer; the timer it named before is cleared. A Rate of 0 or less only clears it.
	 */
	template <typename T>
	void SetTimer(FTimerHandle& InOutHandle,
				  T* Object,
				  std::type_identity_t<void (T::*)()> Function,
				  float Rate,
				  bool bLoop = false,
				  float FirstDelay = -1.0f)
	{
		static_assert(std::is_base_of_v<UObject, T>, "Timers call member functions of UObjects");
		SetTimer(InOutHandle, Object, [Object, Function]() { (Object->*Function)(); }, Rate, bLoop, FirstDelay);
	}

	/** The same with any function, which ends with nothing. */
	void SetTimer(FTimerHandle& InOutHandle,
				  std::function<void()> Function,
				  float Rate,
				  bool bLoop = false,
				  float FirstDelay = -1.0f)
	{
		SetTimer(InOutHandle, nullptr, std::move(Function), Rate, bLoop, FirstDelay);
	}

	/** The same with any function, which ends with Owner (if not null). */
	void SetTimer(FTimerHandle& InOutHandle,
				  const UObject* Owner,
				  std::function<void()> Function,
				  float Rate,
				  bool bLoop,
				  float FirstDelay);

	/** Calls a function at the end of the next frame. */
	void SetTimerForNextTick(std::function<void()> Function);

	/** Stops the timer, which is never called again, and invalidates the handle. A timer may clear itself. */
	void ClearTimer(FTimerHandle& InOutHandle);
	/** Clears every timer of an object: those calling its functions, and those it owns. */
	void ClearAllTimersForObject(const UObject* Object);
	void ClearAllTimers();

	/** Holds a timer where it is until UnPauseTimer. */
	void PauseTimer(FTimerHandle Handle);
	void UnPauseTimer(FTimerHandle Handle);

	/** A timer is set with the handle, and has not run out or been cleared. A looping one exists until cleared. */
	bool TimerExists(FTimerHandle Handle) const;
	/** It exists, and is not paused. */
	bool IsTimerActive(FTimerHandle Handle) const;
	bool IsTimerPaused(FTimerHandle Handle) const;
	/** Seconds until it is called next, or -1 if there is no such timer. */
	float GetTimerRemaining(FTimerHandle Handle) const;
	/** Seconds since it was set or last called, or -1 if there is no such timer. */
	float GetTimerElapsed(FTimerHandle Handle) const;
	/** Seconds between calls, or -1 if there is no such timer. */
	float GetTimerRate(FTimerHandle Handle) const;

	/** Lets time pass: calls what has come due, the earliest first (and in the order set when due together). */
	void Tick(float DeltaSeconds);

private:
	struct FTimer
	{
		uint64 Id = 0;
		const UObject* Owner = nullptr;
		std::function<void()> Function;
		float Rate = 0.0f;
		bool bLoop = false;
		bool bPaused = false;
		/** When it is called next, in the manager's time; while paused, the seconds that were left. */
		double Due = 0.0;
	};

	FTimer* Find(FTimerHandle Handle);
	const FTimer* Find(FTimerHandle Handle) const;
	double GetRemaining(const FTimer& Timer) const;

	std::vector<FTimer> Timers;
	uint64 NextId = 1;
	double Time = 0.0;
};
