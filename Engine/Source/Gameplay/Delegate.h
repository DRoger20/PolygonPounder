#pragma once

#include "Core/Assert.h"
#include "Gameplay/Object.h"

#include <algorithm>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>
#include <vector>

/**
 * An event that calls the functions added to it, in that order, after Unreal's multicast delegates:
 *
 *     PlayButton->OnClicked.AddDynamic(this, &AMenu::StartGame);
 *
 * A function ends with the object it was added for, so nothing has to be removed when an actor goes. Games can have
 * events of their own: a TMulticastDelegate<int32> OnScoreChanged, and OnScoreChanged.Broadcast(Score).
 */
template <typename... TArgs>
class TMulticastDelegate
{
public:
	/** Calls an object's member function from now on. */
	template <typename T>
	void AddDynamic(T* Object, std::type_identity_t<void (T::*)(TArgs...)> Function)
	{
		AddWeakLambda(Object, [Object, Function](TArgs... Args) { (Object->*Function)(Args...); });
	}

	/** The same with any function, which is called as long as Object exists. */
	void AddWeakLambda(const UObject* Object, std::function<void(TArgs...)> Function)
	{
		PP_CHECKF(Object != nullptr && Function != nullptr, "A delegate needs an object and a function to call");
		std::erase_if(Bindings, [](const FBinding& Binding) { return Binding.Lifetime.expired(); });
		Bindings.push_back({Object, Object->GetLifetime(), std::move(Function)});
	}

	/** Removes the functions added for an object. */
	void RemoveAll(const UObject* Object)
	{
		std::erase_if(Bindings, [Object](const FBinding& Binding) { return Binding.Object == Object; });
	}
	void Clear() { Bindings.clear(); }

	/** Whether there is anything to call. */
	bool IsBound() const
	{
		return std::any_of(Bindings.begin(), Bindings.end(), [](const FBinding& Binding) { return Binding.IsAlive(); });
	}

	/** Calls the functions. What one of them adds is called from the next time on. */
	void Broadcast(TArgs... Args) const
	{
		const std::vector<FBinding> Calls = Bindings;
		for (const FBinding& Call : Calls)
		{
			// An earlier one may have destroyed the object.
			if (Call.IsAlive())
			{
				Call.Function(Args...);
			}
		}
	}

private:
	struct FBinding
	{
		const UObject* Object = nullptr;
		std::weak_ptr<const void> Lifetime;
		std::function<void(TArgs...)> Function;

		bool IsAlive() const { return !Lifetime.expired() && !Object->IsPendingKill(); }
	};

	std::vector<FBinding> Bindings;
};
