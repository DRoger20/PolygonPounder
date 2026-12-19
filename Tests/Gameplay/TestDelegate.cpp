#include "Gameplay/Delegate.h"

#include <doctest/doctest.h>

#include <memory>
#include <string>

namespace
{
class FListener : public UObject
{
public:
	void Hear(int32 Value) { Sum += Value; }

	int32 Sum = 0;
};
} // namespace

TEST_CASE("A delegate calls what was added to it, in order, with its arguments")
{
	TMulticastDelegate<int32> Delegate;
	CHECK_FALSE(Delegate.IsBound());
	Delegate.Broadcast(1);

	FListener First;
	FListener Second;
	std::string Order;
	Delegate.AddDynamic(&First, &FListener::Hear);
	Delegate.AddWeakLambda(&First, [&Order](int32 Value) { Order += "A" + std::to_string(Value); });
	Delegate.AddWeakLambda(&Second, [&Order](int32 Value) { Order += "B" + std::to_string(Value); });
	CHECK(Delegate.IsBound());
	Delegate.Broadcast(5);
	Delegate.Broadcast(7);
	CHECK(First.Sum == 12);
	CHECK(Order == "A5B5A7B7");

	Delegate.RemoveAll(&First);
	Delegate.Broadcast(1);
	CHECK(First.Sum == 12);
	CHECK(Order == "A5B5A7B7B1");
	Delegate.Clear();
	CHECK_FALSE(Delegate.IsBound());
}

TEST_CASE("A delegate forgets objects that are gone")
{
	TMulticastDelegate<> Delegate;
	int32 NumCalls = 0;
	auto Listener = std::make_unique<FListener>();
	Delegate.AddWeakLambda(Listener.get(), [&NumCalls]() { ++NumCalls; });
	Delegate.Broadcast();
	CHECK(NumCalls == 1);
	Listener.reset();
	CHECK_FALSE(Delegate.IsBound());
	Delegate.Broadcast();
	CHECK(NumCalls == 1);
}

TEST_CASE("What a delegate calls can change it, and destroy others it would call")
{
	TMulticastDelegate<> Delegate;
	FListener First;
	auto Second = std::make_unique<FListener>();
	std::string Order;
	Delegate.AddWeakLambda(&First,
						   [&]()
						   {
							   Order += "A";
							   Second.reset();
							   Delegate.AddWeakLambda(&First, [&Order]() { Order += "C"; });
						   });
	Delegate.AddWeakLambda(Second.get(), [&Order]() { Order += "B"; });
	Delegate.Broadcast();
	CHECK(Order == "A");
	Delegate.Broadcast();
	CHECK(Order == "AAC");
}

TEST_CASE("A delegate needs an object and a function")
{
	TMulticastDelegate<> Delegate;
	FListener Listener;
	CHECK_THROWS([&] { Delegate.AddWeakLambda(nullptr, []() {}); }());
	CHECK_THROWS([&] { Delegate.AddWeakLambda(&Listener, nullptr); }());
}
