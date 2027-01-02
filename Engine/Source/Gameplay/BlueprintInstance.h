#pragma once

#include "Gameplay/BlueprintClass.h"
#include "Gameplay/TimerManager.h"

#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class AActor;
class FBlueprintInstance;
class UWorld;

/** What a node remembers between its runs, each in its own way. */
struct FBlueprintNodeState
{
	float Time = 0.0f;
	float Direction = 0.0f;
	bool bFlag = false;
	/** Whether Flag has been set from the node's settings. */
	bool bStarted = false;
};

/** What a node's code works with while it runs. Inputs and outputs are counted without those that only say when. */
class FBlueprintCall
{
public:
	FBlueprintCall(FBlueprintInstance& InInstance,
				   size_t InLayer,
				   const FCompiledNode& InNode,
				   size_t InEntry,
				   std::span<const FDynamicValue> InArguments);

	/** What flows into an input, as its pin's type has it. T must be that (checked). */
	template <typename T>
	T Get(size_t Input)
	{
		return std::get<T>(GetValue(Input));
	}
	FDynamicValue GetValue(size_t Input);
	/** The actor that flows into an input, or null. */
	AActor* GetActor(size_t Input);
	/** The same, and says once that there is none. */
	AActor* NeedActor(size_t Input);
	bool IsConnected(size_t Input) const { return Node.Inputs[Input].IsConnected(); }

	void Set(size_t Output, FDynamicValue Value);
	void SetActor(size_t Output, const AActor* Actor);

	/** Where the graph goes on after the node; an action goes on by itself. */
	void Then(size_t Exit) { Next = static_cast<int32>(Exit); }
	void Stop() { Next = -1; }
	int32 GetNext() const { return Next; }
	/** Runs what follows an exit now, before the node goes on, as loops do. False once nothing may run any more. */
	bool Run(size_t Exit);
	/** The node's Update is called each frame from now on, until it returns false. */
	void Continue();
	bool IsContinuing() const;

	/** Which of its ways in the node was entered by. */
	size_t GetEntry() const { return Entry; }
	/** What the event was given. */
	std::span<const FDynamicValue> GetArguments() const { return Arguments; }
	const std::string& GetSetting(size_t Index) const { return Node.Settings[Index]; }
	const FCompiledNode& GetNode() const { return Node; }
	FBlueprintNodeState& GetState();
	/**
	 * The list that the node's first setting names: a variable, or a copy of a property of the C++ class. Whoever
	 * changes it calls StoreList afterwards.
	 */
	std::vector<FDynamicValue>& GetList();
	void StoreList();

	FBlueprintInstance& GetInstance() { return Instance; }
	size_t GetLayer() const { return Layer; }
	UWorld& GetWorld();
	/** The object whose Blueprint runs, and its actor: itself, or the one it is a component of. Null for the game
	 * instance. */
	UObject& GetObject();
	AActor* GetSelf();
	/** The object of a class that a Target stands for: the actor, its component, or the game instance. */
	UObject* FindTarget(size_t Input, const UClass& Class);

	/** Logs what went wrong, once for the node. */
	void Warn(const std::string& Message);

private:
	FBlueprintInstance& Instance;
	size_t Layer;
	const FCompiledNode& Node;
	size_t Entry;
	std::span<const FDynamicValue> Arguments;
	int32 Next = -1;
	/** Of a list that the C++ class has. */
	std::vector<FDynamicValue> ListCopy;
};

/** What an object has of its Blueprint: its variables, and its graph as it runs. */
class FBlueprintInstance final : public IBlueprintInstance
{
public:
	FBlueprintInstance(const FBlueprintClass& Class, UObject& InObject);

	bool HasEvent(std::string_view Name) const override;
	bool CallEvent(std::string_view Name, std::span<const FDynamicValue> Arguments) override;
	void Update(float DeltaSeconds, bool bGamePaused) override;
	void OnWorldEnds() override;

	/** The instance behind an object, or null if its class is no Blueprint. */
	static FBlueprintInstance* Find(UObject& Object);
	static const FBlueprintInstance* Find(const UObject& Object);

	/** The values of the variable with that index among those of a class, which the object is one of (checked). */
	FBlueprintValue& GetVariable(const FBlueprintClass& Class, size_t Index);
	const FBlueprintValue& GetVariable(const FBlueprintClass& Class, size_t Index) const;
	/** A variable of the object by its name, also those it has from its parents; null if there is none. */
	std::pair<FBlueprintValue*, const FBlueprintVariable*> FindVariable(std::string_view Name);

	/** Runs an event of the class above the one of a layer. */
	void CallParentEvent(size_t Layer, std::string_view Name, std::span<const FDynamicValue> Arguments);

	/** Calls an event of its own later, and again and again if bLoop; 0 seconds end that. */
	void SetTimer(const std::string& Event, float Seconds, bool bLoop);

	/** How many nodes may run because of one event before something must be wrong, and the object's graph ends. */
	static constexpr uint32 MaxSteps = 1000000;
	/** How deep events may call each other. */
	static constexpr uint32 MaxDepth = 100;

private:
	friend class FBlueprintCall;

	/** What the object has of one class: its own first, then those that it derives from. */
	struct FLayer
	{
		const FBlueprintClass* Class = nullptr;
		std::vector<FBlueprintValue> Variables;
		std::vector<FBlueprintValue> Outputs;
		/** When each node gave its outputs: pure ones do once per step. */
		std::vector<uint64> Steps;
		std::vector<FBlueprintNodeState> States;
	};

	/** A node whose Update is called. */
	struct FActive
	{
		size_t Layer = 0;
		size_t Node = 0;
		bool bEnded = false;
	};

	UWorld* FindWorld() const;
	void RunEvent(size_t Layer, std::string_view Name, std::span<const FDynamicValue> Arguments);
	/** Runs a node and all that follow it. */
	void RunFrom(size_t Layer, FCompiledExit Place, std::span<const FDynamicValue> Arguments = {});
	FDynamicValue Evaluate(size_t Layer, const FCompiledInput& Input);
	FActive* FindActive(size_t Layer, size_t Node);
	/** Counts a step; false if there were too many, and then it has ended for good. */
	bool CanRun();
	/** An event, or a part of it, is over. */
	void EndRun();

	UObject& Object;
	std::vector<FLayer> Layers;
	std::vector<FActive> Active;
	std::map<std::string, FTimerHandle, std::less<>> Timers;
	uint64 Step = 0;
	/** Of the event that runs now, with all that it called. */
	uint32 NumSteps = 0;
	uint32 Depth = 0;
	bool bStuck = false;
};
