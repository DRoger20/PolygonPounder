#include "Gameplay/BlueprintInstance.h"

#include "Core/Assert.h"
#include "Core/Log.h"
#include "Gameplay/Actor.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/PlayerController.h"
#include "Gameplay/World.h"

#include <algorithm>

// ---- What a node's code works with ----

FBlueprintCall::FBlueprintCall(FBlueprintInstance& InInstance,
							   size_t InLayer,
							   const FCompiledNode& InNode,
							   size_t InEntry,
							   std::span<const FDynamicValue> InArguments)
	: Instance(InInstance), Layer(InLayer), Node(InNode), Entry(InEntry), Arguments(InArguments),
	  Next(InNode.Type->Use == EBlueprintNodeUse::Action || InNode.Type->Use == EBlueprintNodeUse::Event ? 0 : -1)
{
}

FDynamicValue FBlueprintCall::GetValue(size_t Input)
{
	return Instance.Evaluate(Layer, Node.Inputs[Input]);
}

AActor* FBlueprintCall::GetActor(size_t Input)
{
	if (const FCompiledInput& Pin = Node.Inputs[Input]; Pin.bSelf && !Pin.IsConnected())
	{
		return GetSelf();
	}
	return GetWorld().GetActor(Get<FEntity>(Input));
}

AActor* FBlueprintCall::NeedActor(size_t Input)
{
	AActor* const Actor = GetActor(Input);
	if (Actor == nullptr)
	{
		Warn("it is given no actor, or one that is gone");
	}
	return Actor;
}

void FBlueprintCall::Set(size_t Output, FDynamicValue Value)
{
	PP_CHECKF(Output < Node.NumOutputs, "The node has no such output");
	Instance.Layers[Layer].Outputs[Node.FirstOutput + Output].Value = std::move(Value);
}

void FBlueprintCall::SetActor(size_t Output, const AActor* Actor)
{
	Set(Output, Actor != nullptr ? Actor->GetEntity() : NullEntity);
}

bool FBlueprintCall::Run(size_t Exit)
{
	// Also when nothing follows, or a loop around nothing would not count.
	if (!Instance.CanRun())
	{
		return false;
	}
	Instance.RunFrom(Layer, Node.Exits[Exit]);
	// What is asked for from now on may have changed.
	++Instance.Step;
	return !Instance.bStuck;
}

void FBlueprintCall::Continue()
{
	const auto Index = static_cast<size_t>(&Node - Instance.Layers[Layer].Class->GetNodes().data());
	if (Instance.FindActive(Layer, Index) == nullptr)
	{
		Instance.Active.push_back({Layer, Index, false});
	}
}

bool FBlueprintCall::IsContinuing() const
{
	const auto Index = static_cast<size_t>(&Node - Instance.Layers[Layer].Class->GetNodes().data());
	return Instance.FindActive(Layer, Index) != nullptr;
}

FBlueprintNodeState& FBlueprintCall::GetState()
{
	FBlueprintInstance::FLayer& Own = Instance.Layers[Layer];
	return Own.States[static_cast<size_t>(&Node - Own.Class->GetNodes().data())];
}

std::vector<FDynamicValue>& FBlueprintCall::GetList()
{
	if (const auto [Value, Variable] = Instance.FindVariable(Node.Settings.front()); Variable != nullptr)
	{
		return Value->List;
	}
	ListCopy = Node.Property->GetList(Instance.Object);
	for (FDynamicValue& Value : ListCopy)
	{
		Value = ToTypedValue(std::move(Value));
	}
	return ListCopy;
}

void FBlueprintCall::StoreList()
{
	if (Instance.FindVariable(Node.Settings.front()).second != nullptr)
	{
		return;
	}
	for (FDynamicValue& Value : ListCopy)
	{
		Value = ToMemberValue(std::move(Value), Node.Property->Example);
	}
	UWorld& World = GetWorld();
	if (!Node.Property->SetList(Instance.Object, ListCopy, {&World, &World.GetClasses()}))
	{
		Warn(Node.Property->Name + " cannot have such an entry: it is an actor or class of another kind");
	}
}

UWorld& FBlueprintCall::GetWorld()
{
	return *Instance.FindWorld();
}

UObject& FBlueprintCall::GetObject()
{
	return Instance.Object;
}

AActor* FBlueprintCall::GetSelf()
{
	if (const UActorComponent* const Component = Cast<UActorComponent>(&Instance.Object))
	{
		return Component->GetOwner();
	}
	return Cast<AActor>(&Instance.Object);
}

UObject* FBlueprintCall::FindTarget(size_t Input, const UClass& Class)
{
	if (IsOnlyOneInGame(Class))
	{
		UObject* const GameInstance = GetWorld().GetGameInstance();
		const bool bFits = GameInstance != nullptr && GameInstance->IsA(&Class);
		if (!bFits)
		{
			Warn("the project's game instance is no " + Class.GetName());
		}
		return bFits ? GameInstance : nullptr;
	}
	if (!IsConnected(Input) && Instance.Object.IsA(&Class))
	{
		return &Instance.Object;
	}
	AActor* const Actor = NeedActor(Input);
	if (Actor == nullptr)
	{
		return nullptr;
	}
	UObject* Target = Actor->IsA(&Class) ? Actor : nullptr;
	if (Target == nullptr && Class.IsChildOf(UActorComponent::StaticClass()))
	{
		Target = Actor->FindComponentByClass(&Class);
	}
	if (Target == nullptr)
	{
		Warn(Actor->GetName() + " is no " + Class.GetName() + " and has none");
	}
	return Target;
}

void FBlueprintCall::Warn(const std::string& Message)
{
	GetWorld().WarnOnce("Blueprint " + Instance.Layers[Layer].Class->GetClass().GetName() + ", " + Node.Title +
						" (node " + std::to_string(Node.Id) + "): " + Message);
}

// ---- The graph of an object ----

FBlueprintInstance::FBlueprintInstance(const FBlueprintClass& Class, UObject& InObject) : Object(InObject)
{
	for (const FBlueprintClass* Each = &Class; Each != nullptr; Each = Each->GetParent())
	{
		FLayer& Layer = Layers.emplace_back();
		Layer.Class = Each;
		Layer.Variables = Each->GetVariableDefaults();
		Layer.Outputs = Each->GetOutputDefaults();
		Layer.Steps.resize(Each->GetNodes().size());
		Layer.States.resize(Each->GetNodes().size());
	}
}

FBlueprintInstance* FBlueprintInstance::Find(UObject& Object)
{
	// Only a Blueprint's class makes instances, and only of this type.
	return static_cast<FBlueprintInstance*>(Object.GetBlueprint());
}

const FBlueprintInstance* FBlueprintInstance::Find(const UObject& Object)
{
	return static_cast<const FBlueprintInstance*>(Object.GetBlueprint());
}

UWorld* FBlueprintInstance::FindWorld() const
{
	if (const AActor* const Actor = Cast<AActor>(&Object))
	{
		return Actor->GetWorld();
	}
	if (const UActorComponent* const Component = Cast<UActorComponent>(&Object))
	{
		return Component->GetWorld();
	}
	const UGameInstance* const GameInstance = Cast<UGameInstance>(&Object);
	return GameInstance != nullptr ? GameInstance->GetWorld() : nullptr;
}

const FBlueprintValue& FBlueprintInstance::GetVariable(const FBlueprintClass& Class, size_t Index) const
{
	const auto Found =
		std::find_if(Layers.begin(), Layers.end(), [&Class](const FLayer& Layer) { return Layer.Class == &Class; });
	PP_CHECKF(Found != Layers.end(), "The object is not of the class that has the variable");
	return Found->Variables[Index];
}

FBlueprintValue& FBlueprintInstance::GetVariable(const FBlueprintClass& Class, size_t Index)
{
	return const_cast<FBlueprintValue&>(std::as_const(*this).GetVariable(Class, Index));
}

std::pair<FBlueprintValue*, const FBlueprintVariable*> FBlueprintInstance::FindVariable(std::string_view Name)
{
	for (FLayer& Layer : Layers)
	{
		if (const int32 Index = Layer.Class->FindVariable(Name); Index >= 0)
		{
			const auto Place = static_cast<size_t>(Index);
			return {&Layer.Variables[Place], &Layer.Class->GetBlueprint().Variables[Place]};
		}
	}
	return {nullptr, nullptr};
}

bool FBlueprintInstance::HasEvent(std::string_view Name) const
{
	return std::any_of(
		Layers.begin(), Layers.end(), [Name](const FLayer& Layer) { return !Layer.Class->FindEvent(Name).empty(); });
}

bool FBlueprintInstance::CallEvent(std::string_view Name, std::span<const FDynamicValue> Arguments)
{
	// A class that has the event does so in place of those it derives from.
	for (size_t Index = 0; Index < Layers.size(); ++Index)
	{
		if (!Layers[Index].Class->FindEvent(Name).empty())
		{
			RunEvent(Index, Name, Arguments);
			return true;
		}
	}
	return false;
}

void FBlueprintInstance::CallParentEvent(size_t Layer, std::string_view Name, std::span<const FDynamicValue> Arguments)
{
	for (size_t Index = Layer + 1; Index < Layers.size(); ++Index)
	{
		if (!Layers[Index].Class->FindEvent(Name).empty())
		{
			RunEvent(Index, Name, Arguments);
			return;
		}
	}
}

void FBlueprintInstance::RunEvent(size_t Layer, std::string_view Name, std::span<const FDynamicValue> Arguments)
{
	if (FindWorld() == nullptr)
	{
		return;
	}
	for (const size_t Node : Layers[Layer].Class->FindEvent(Name))
	{
		RunFrom(Layer, {static_cast<int32>(Node), 0}, Arguments);
	}
}

bool FBlueprintInstance::CanRun()
{
	if (bStuck)
	{
		return false;
	}
	const char* Problem = nullptr;
	if (++NumSteps > MaxSteps)
	{
		Problem = "goes round and round in a loop that does not end";
	}
	else if (Depth > MaxDepth)
	{
		Problem = "has events that call each other without end";
	}
	if (Problem != nullptr)
	{
		bStuck = true;
		PP_LOG(Gameplay,
			   Error,
			   "The Blueprint %s %s: this object of it does nothing any more",
			   Object.GetClass()->GetName().c_str(),
			   Problem);
	}
	return !bStuck;
}

void FBlueprintInstance::RunFrom(size_t Layer, FCompiledExit Place, std::span<const FDynamicValue> Arguments)
{
	++Depth;
	while (Place.Node >= 0 && CanRun())
	{
		const FCompiledNode& Node = Layers[Layer].Class->GetNodes()[static_cast<size_t>(Place.Node)];
		if (Node.bBroken)
		{
			break;
		}
		++Step;
		FBlueprintCall Call(*this, Layer, Node, Place.Entry, Arguments);
		if (Node.Type->Use == EBlueprintNodeUse::Event)
		{
			for (size_t Index = 0; Index < std::min(Arguments.size(), Node.NumOutputs); ++Index)
			{
				Call.Set(Index, Arguments[Index]);
			}
		}
		if (Node.Type->Run != nullptr)
		{
			Node.Type->Run(Call);
		}
		Place = Call.GetNext() >= 0 ? Node.Exits[static_cast<size_t>(Call.GetNext())] : FCompiledExit{};
		Arguments = {};
	}
	EndRun();
}

void FBlueprintInstance::EndRun()
{
	if (--Depth == 0)
	{
		NumSteps = 0;
	}
}

FDynamicValue FBlueprintInstance::Evaluate(size_t Layer, const FCompiledInput& Input)
{
	if (!Input.IsConnected())
	{
		return Input.Constant.Value;
	}
	const auto Index = static_cast<size_t>(Input.Node);
	const FCompiledNode& From = Layers[Layer].Class->GetNodes()[Index];
	if (From.bPure && !From.bBroken && Layers[Layer].Steps[Index] != Step)
	{
		Layers[Layer].Steps[Index] = Step;
		FBlueprintCall Call(*this, Layer, From, 0, {});
		From.Type->Run(Call);
	}
	const FDynamicValue& Value = Layers[Layer].Outputs[Input.Output].Value;
	if (Input.From == Input.Type)
	{
		return Value;
	}
	if (Input.From.Kind == EValueKind::Actor)
	{
		const AActor* const Actor = FindWorld()->GetActor(std::get<FEntity>(Value));
		return Actor != nullptr ? Actor->GetName() : std::string("None");
	}
	return ConvertValue(Value, Input.From, Input.Type);
}

FBlueprintInstance::FActive* FBlueprintInstance::FindActive(size_t Layer, size_t Node)
{
	const auto Found = std::find_if(Active.begin(),
									Active.end(),
									[Layer, Node](const FActive& Each)
									{ return Each.Layer == Layer && Each.Node == Node && !Each.bEnded; });
	return Found != Active.end() ? &*Found : nullptr;
}

void FBlueprintInstance::Update(float DeltaSeconds, bool bGamePaused)
{
	if (FindWorld() == nullptr)
	{
		return;
	}
	for (size_t Layer = 0; Layer < Layers.size() && !Object.IsPendingKill(); ++Layer)
	{
		for (const size_t Node : Layers[Layer].Class->GetInputNodes())
		{
			const FDynamicValue bPaused = bGamePaused;
			RunFrom(Layer, {static_cast<int32>(Node), 0}, std::span(&bPaused, 1));
		}
	}
	if (bGamePaused)
	{
		return;
	}
	// Those that begin in this frame go on in the next.
	const size_t NumActive = Active.size();
	for (size_t Index = 0; Index < NumActive && !Object.IsPendingKill(); ++Index)
	{
		const FActive Each = Active[Index];
		if (Each.bEnded)
		{
			continue;
		}
		const FCompiledNode& Node = Layers[Each.Layer].Class->GetNodes()[Each.Node];
		++Step;
		++Depth;
		FBlueprintCall Call(*this, Each.Layer, Node, 0, {});
		const bool bGoesOn = Node.Type->Update(Call, DeltaSeconds);
		EndRun();
		// What the node ran may have entered it again.
		Active[Index].bEnded = !bGoesOn;
		if (!bGoesOn && Call.GetNext() >= 0)
		{
			RunFrom(Each.Layer, Node.Exits[static_cast<size_t>(Call.GetNext())]);
		}
	}
	std::erase_if(Active, [](const FActive& Each) { return Each.bEnded; });
}

void FBlueprintInstance::OnWorldEnds()
{
	Timers.clear();
}

void FBlueprintInstance::SetTimer(const std::string& Event, float Seconds, bool bLoop)
{
	FindWorld()->GetTimerManager().SetTimer(
		Timers[Event], &Object, [this, Event]() { CallEvent(Event, {}); }, Seconds, bLoop, -1.0f);
}
