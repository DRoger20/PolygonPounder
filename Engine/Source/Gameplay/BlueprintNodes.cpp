#include "Gameplay/BlueprintNodes.h"

#include "Core/AudioTypes.h"
#include "Core/Components.h"
#include "Core/Log.h"
#include "Core/Reflection.h"
#include "Core/SaveGameStore.h"
#include "Gameplay/AIController.h"
#include "Gameplay/Actor.h"
#include "Gameplay/BlueprintInstance.h"
#include "Gameplay/Character.h"
#include "Gameplay/ClassRegistry.h"
#include "Gameplay/GameInstance.h"
#include "Gameplay/GameModeBase.h"
#include "Gameplay/MathUtility.h"
#include "Gameplay/Pawn.h"
#include "Gameplay/PlayerController.h"
#include "Gameplay/World.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <iterator>
#include <utility>

namespace
{
using EKind = EValueKind;
using EUse = EBlueprintNodeUse;
using ESetting = EBlueprintSetting;
using FCall = FBlueprintCall;
using FRun = std::function<void(FBlueprintCall&)>;

// ---- Pins ----

FBlueprintPin Pin(const char* Name, FValueType Type, const char* Tooltip = "")
{
	return {Name, Type, MakeDefaultValue(Type), false, Tooltip};
}

/** One with a value of its own, whose type is the value's. */
template <typename T>
FBlueprintPin Pin(const char* Name, FValueType Type, T Default, const char* Tooltip = "")
{
	return {Name, Type, FDynamicValue(Default), false, Tooltip};
}

FBlueprintPin Exit(const char* Name, const char* Tooltip = "")
{
	return Pin(Name, EKind::Exec, Tooltip);
}

FBlueprintPin Enter()
{
	return Exit(BlueprintEntryName);
}

/** An actor that is the Blueprint's own while nothing is connected. */
FBlueprintPin Target(const char* Name = "Target")
{
	return {Name, EKind::Actor, NullEntity, true, "An actor; this one while nothing is connected"};
}

// ---- Settings ----

constexpr FBlueprintSettingType ClassSetting{
	"Class", ESetting::Class, "The class: one of the engine's, of the game's C++ code, or a Blueprint"};
constexpr FBlueprintSettingType ListSetting{"Variable", ESetting::ListVariable, "A variable that is a list"};
constexpr FBlueprintSettingType ComponentSetting{
	"Component", ESetting::Component, "A component as the Details panel shows it"};
constexpr FBlueprintSettingType PausedSetting{
	"WhenPaused", ESetting::Choice, "Whether it also happens while the game is paused", "No", "No,Yes"};
constexpr FBlueprintSettingType GroupSetting{"Group",
											 ESetting::Choice,
											 "The kind of sound, which has a volume of its own",
											 "Effects",
											 "Effects,Music,Voice,Interface"};

// ---- Nodes that are a function of their inputs ----

template <typename TFunction, typename TResult, typename... TArguments>
FRun WrapFunction(TFunction Function, TResult (TFunction::*)(TArguments...) const)
{
	return [Function](FCall& Call)
	{
		const auto Apply = [&]<size_t... Indices>(std::index_sequence<Indices...>)
		{ Call.Set(0, FDynamicValue(Function(Call.Get<TArguments>(Indices)...))); };
		Apply(std::index_sequence_for<TArguments...>{});
	};
}

/** Gives the first output what a lambda makes of the inputs, whose types are those of its parameters. */
template <typename TFunction>
FRun Function(TFunction Lambda)
{
	return WrapFunction(Lambda, &TFunction::operator());
}

FRotator ToRotator(const FVector& Angles)
{
	return {Angles.x, Angles.y, Angles.z};
}

FVector ToAngles(const FRotator& Rotation)
{
	return {Rotation.Pitch, Rotation.Yaw, Rotation.Roll};
}

/** Whole numbers wrap around, as in Blueprints, where C++ leaves it open what happens. */
int32 Wrap(int64 Number)
{
	return static_cast<int32>(static_cast<uint32>(static_cast<uint64>(Number)));
}

ESoundGroup FindSoundGroup(const std::string& Name)
{
	constexpr std::array<std::pair<std::string_view, ESoundGroup>, 3> Names = {
		{{"Music", ESoundGroup::Music}, {"Voice", ESoundGroup::Voice}, {"Interface", ESoundGroup::Interface}}};
	const auto Found =
		std::find_if(Names.begin(), Names.end(), [&Name](const auto& Each) { return Each.first == Name; });
	return Found != Names.end() ? Found->second : ESoundGroup::Effects;
}

std::string FormatDecimals(float Number, int32 Decimals)
{
	std::array<char, 64> Text{};
	std::snprintf(Text.data(), Text.size(), "%.*f", std::clamp(Decimals, 0, 6), static_cast<double>(Number));
	return Text.data();
}

/** "{A} of {B}" with texts in the places of the letters. */
std::string FillIn(std::string_view Text, const std::array<std::string, 3>& Parts)
{
	std::string Filled;
	while (!Text.empty())
	{
		const bool bPlace = Text.size() >= 3 && Text[0] == '{' && Text[1] >= 'A' && Text[1] <= 'C' && Text[2] == '}';
		Filled += bPlace ? Parts[static_cast<size_t>(Text[1] - 'A')] : std::string(1, Text[0]);
		Text.remove_prefix(bPlace ? 3 : 1);
	}
	return Filled;
}

template <int (*Convert)(int)>
std::string ChangeLetters(std::string Text)
{
	for (char& Letter : Text)
	{
		// Only the letters without accents: the others are several bytes each.
		const auto Byte = static_cast<unsigned char>(Letter);
		Letter = Byte < 128 ? static_cast<char>(Convert(Byte)) : Letter;
	}
	return Text;
}

// ---- What nodes do ----

/** The choices of the player count for a pawn only while the player controls it, and its input is on. */
bool HearsInput(FCall& Call)
{
	if (std::get<bool>(Call.GetArguments().front()) && Call.GetSetting(1) != "Yes")
	{
		return false;
	}
	const APawn* const Pawn = Cast<APawn>(Call.GetSelf());
	return Pawn == nullptr || (Pawn->IsPlayerControlled() && Pawn->InputEnabled());
}

void RunPressedAndReleased(FCall& Call, bool bPressed, bool bReleased)
{
	Call.Stop();
	if (!HearsInput(Call))
	{
		return;
	}
	if (bPressed && !Call.Run(0))
	{
		return;
	}
	if (bReleased)
	{
		Call.Then(1);
	}
}

void RunForLoop(FCall& Call)
{
	const int32 First = Call.Get<int32>(0);
	const int32 Last = Call.Get<int32>(1);
	for (int64 Index = First; Index <= Last; ++Index)
	{
		Call.Set(0, static_cast<int32>(Index));
		if (!Call.Run(0))
		{
			return;
		}
	}
	Call.Then(1);
}

void RunWhileLoop(FCall& Call)
{
	while (Call.Get<bool>(0))
	{
		if (!Call.Run(0))
		{
			return;
		}
	}
	Call.Then(1);
}

void RunForEachActor(FCall& Call)
{
	// As they are now: what the loop destroys is left out, and what it makes too.
	std::vector<FEntity> Found;
	for (const AActor* const Actor : Call.GetWorld().GetAllActorsOfClass(Call.GetNode().Class))
	{
		Found.push_back(Actor->GetEntity());
	}
	int32 Index = 0;
	for (const FEntity Entity : Found)
	{
		if (!IsValid(Call.GetWorld().GetActor(Entity)))
		{
			continue;
		}
		Call.Set(0, Entity);
		Call.Set(1, Index++);
		if (!Call.Run(0))
		{
			return;
		}
	}
	Call.Then(1);
}

void RunForEachInList(FCall& Call)
{
	const std::vector<FDynamicValue> Values = Call.GetList();
	for (size_t Index = 0; Index < Values.size(); ++Index)
	{
		Call.Set(0, Values[Index]);
		Call.Set(1, static_cast<int32>(Index));
		if (!Call.Run(0))
		{
			return;
		}
	}
	Call.Then(1);
}

void RunGate(FCall& Call)
{
	FBlueprintNodeState& State = Call.GetState();
	if (!State.bStarted)
	{
		State.bStarted = true;
		State.bFlag = !Call.Get<bool>(0);
	}
	switch (Call.GetEntry())
	{
		case 0:
			if (State.bFlag)
			{
				Call.Then(0);
			}
			break;
		case 1:
			State.bFlag = true;
			break;
		case 2:
			State.bFlag = false;
			break;
		default:
			State.bFlag = !State.bFlag;
			break;
	}
}

/** Plays from 0 to 1 and back: its state's Time is where it is. */
void StartPlayOverTime(FCall& Call)
{
	FBlueprintNodeState& State = Call.GetState();
	enum : size_t
	{
		Play,
		PlayFromStart,
		Reverse,
		Stop,
	};
	if (Call.GetEntry() == Stop)
	{
		State.Direction = 0.0f;
		return;
	}
	State.Direction = Call.GetEntry() == Reverse ? -1.0f : 1.0f;
	State.Time = Call.GetEntry() == PlayFromStart ? 0.0f : State.Time;
	Call.Continue();
}

bool UpdatePlayOverTime(FCall& Call, float DeltaSeconds)
{
	FBlueprintNodeState& State = Call.GetState();
	if (State.Direction == 0.0f)
	{
		return false;
	}
	const float Seconds = Call.Get<float>(0);
	const float End = State.Direction > 0.0f ? 1.0f : 0.0f;
	State.Time = Seconds > 0.0f ? std::clamp(State.Time + State.Direction * DeltaSeconds / Seconds, 0.0f, 1.0f) : End;
	const bool bAtEnd = State.Time == End;
	const float Alpha = State.Time;
	Call.Set(0, Call.Get<bool>(1) ? Alpha * Alpha * (3.0f - 2.0f * Alpha) : Alpha);
	if (bAtEnd && Call.Get<bool>(2))
	{
		State.Time = 1.0f - End;
	}
	Call.Run(0);
	if (!bAtEnd || Call.Get<bool>(2) || State.Direction == 0.0f)
	{
		return State.Direction != 0.0f;
	}
	// What ran may have sent it back again.
	if (State.Time != (State.Direction > 0.0f ? 1.0f : 0.0f))
	{
		return true;
	}
	State.Direction = 0.0f;
	Call.Then(1);
	return false;
}

void StartDelay(FCall& Call)
{
	// Entering it again while it waits changes nothing, as in Unreal.
	if (!Call.IsContinuing())
	{
		Call.GetState().Time = Call.Get<float>(0);
		Call.Continue();
	}
}

bool UpdateDelay(FCall& Call, float DeltaSeconds)
{
	FBlueprintNodeState& State = Call.GetState();
	State.Time -= DeltaSeconds;
	if (State.Time > 0.0f)
	{
		return true;
	}
	Call.Then(0);
	return false;
}

/** Whether the node has a Target, which its own variables and events have none of. */
bool HasTarget(FCall& Call)
{
	return !Call.GetSetting(0).empty() && !IsOnlyOneInGame(*Call.GetNode().Class);
}

UObject* FindObject(FCall& Call)
{
	return Call.GetSetting(0).empty() ? &Call.GetObject() : Call.FindTarget(0, *Call.GetNode().Class);
}

void RunGetVariable(FCall& Call)
{
	if (const UObject* const Object = FindObject(Call))
	{
		Call.Set(0, ToTypedValue(Call.GetNode().Property->Get(*Object)));
	}
}

void RunSetVariable(FCall& Call)
{
	UObject* const Object = FindObject(Call);
	if (Object == nullptr)
	{
		return;
	}
	const FClassProperty& Property = *Call.GetNode().Property;
	FDynamicValue Value = Call.GetValue(HasTarget(Call) ? 1 : 0);
	Call.Set(0, Value);
	UWorld& World = Call.GetWorld();
	if (!Property.Set(*Object, ToMemberValue(std::move(Value), Property.Example), {&World, &World.GetClasses()}))
	{
		Call.Warn(Property.Name + " cannot be this value: it is an actor or class of another kind");
	}
}

void RunCall(FCall& Call)
{
	const FClassFunction& Function = *Call.GetNode().Function;
	if (!Function.HasFlag(EClassFunctionFlags::Pure))
	{
		Call.Then(0);
	}
	UObject* const Object = FindObject(Call);
	if (Object == nullptr)
	{
		return;
	}
	const size_t First = HasTarget(Call) ? 1 : 0;
	std::vector<FDynamicValue> Arguments;
	for (size_t Index = 0; Index < Function.Parameters.size(); ++Index)
	{
		Arguments.push_back(ToMemberValue(Call.GetValue(First + Index), Function.Parameters[Index].Default));
	}
	FDynamicValue Result;
	if (!Function.Call(*Object, Arguments, Call.GetWorld(), &Result))
	{
		Call.Warn("it is given an actor or class of another kind");
	}
	else if (Function.Result)
	{
		Call.Set(0, ToTypedValue(std::move(Result)));
	}
}

void RunCallParent(FCall& Call)
{
	std::vector<FDynamicValue> Arguments;
	for (size_t Index = 0; Index < Call.GetNode().Inputs.size(); ++Index)
	{
		Arguments.push_back(Call.GetValue(Index));
	}
	Call.GetInstance().CallParentEvent(Call.GetLayer(), Call.GetSetting(0), Arguments);
}

/** The component that a node names, of its first input's actor, or null after saying what is missing. */
void* FindComponent(FCall& Call)
{
	const AActor* const Actor = Call.NeedActor(0);
	if (Actor == nullptr)
	{
		return nullptr;
	}
	void* const Component =
		Call.GetNode().Component->Find(Call.GetWorld().GetScene().GetRegistry(), Actor->GetEntity());
	if (Component == nullptr)
	{
		Call.Warn(Actor->GetName() + " has no " + Call.GetNode().Component->Name);
	}
	return Component;
}

void RunLineTrace(FCall& Call)
{
	FHitResult Hit;
	const bool bHit = Call.GetWorld().LineTraceSingle(
		Hit, Call.Get<FVector>(0), Call.Get<FVector>(1), Call.Get<bool>(2) ? Call.GetSelf() : nullptr);
	Call.Set(0, bHit);
	Call.SetActor(1, Hit.Actor);
	Call.Set(2, bHit ? Hit.Location : Call.Get<FVector>(1));
	Call.Set(3, Hit.Normal);
	Call.Set(4, Hit.Distance);
}

/** The entity with a name below another one, or the null entity. */
FEntity FindBelow(const FScene& Scene, FEntity Parent, const std::string& Name)
{
	for (const FEntity Child : Scene.GetChildren(Parent))
	{
		if (Scene.GetRegistry().GetComponent<FNameComponent>(Child).Name == Name)
		{
			return Child;
		}
		if (const FEntity Found = FindBelow(Scene, Child, Name); !Found.IsNull())
		{
			return Found;
		}
	}
	return NullEntity;
}

// ---- Lists ----

/** The place in the list that an input names, or nothing after saying that there is none. */
std::optional<size_t> FindPlace(FCall& Call, size_t Input)
{
	const int32 Index = Call.Get<int32>(Input);
	const size_t Num = Call.GetList().size();
	if (Index < 0 || static_cast<size_t>(Index) >= Num)
	{
		Call.Warn(Call.GetSetting(0) + " has " + std::to_string(Num) +
				  " entries, the first of which is 0, so there is no " + std::to_string(Index));
		return std::nullopt;
	}
	return static_cast<size_t>(Index);
}

int32 FindInList(FCall& Call)
{
	const FDynamicValue Item = Call.GetValue(0);
	const std::vector<FDynamicValue>& List = Call.GetList();
	const auto Found = std::find(List.begin(), List.end(), Item);
	return Found != List.end() ? static_cast<int32>(Found - List.begin()) : -1;
}

// ---- Pins that depend on settings ----

void AddEntryAndExit(FBlueprintPins& Pins)
{
	Pins.Inputs.insert(Pins.Inputs.begin(), Enter());
	Pins.Outputs.insert(Pins.Outputs.begin(), Exit(BlueprintExitName));
}

/** The type of the elements of the list that a node names, or nothing, which is the pins' problem. */
std::optional<FValueType> FindListElement(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Variable");
	const std::optional<FBlueprintVariableInfo> Variable =
		FindBlueprintVariable(Query.Blueprint, {}, Name, Query.Context, Pins.Problem);
	if (!Variable)
	{
		return std::nullopt;
	}
	if (!Variable->Type.bList)
	{
		Pins.Problem = Name + " is no list";
		return std::nullopt;
	}
	if (!Variable->bCanSet && FindBlueprintNodeType(Query.Node.Type)->Use == EUse::Action)
	{
		Pins.Problem = Name + " can only be read";
		return std::nullopt;
	}
	FValueType Element = Variable->Type;
	Element.bList = false;
	return Element;
}

void AddNothingToList(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	FindListElement(Query, Pins);
}

void AddItemInput(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	if (const std::optional<FValueType> Element = FindListElement(Query, Pins))
	{
		Pins.Inputs.push_back(Pin("Item", *Element));
	}
}

/** Before the other outputs, as loops have an index after it. */
void AddItemOutput(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	if (const std::optional<FValueType> Element = FindListElement(Query, Pins))
	{
		const auto Place = std::find_if(Pins.Outputs.begin(),
										Pins.Outputs.end(),
										[](const FBlueprintPin& Each) { return Each.Type.Kind != EKind::Exec; });
		Pins.Outputs.insert(Place, Pin("Item", *Element));
	}
}

const UClass* FindClass(const FBlueprintPinQuery& Query, const std::string& Name, std::string& OutProblem)
{
	const UClass* const Class = Query.Context.Classes != nullptr ? Query.Context.Classes->Find(Name) : nullptr;
	if (Class == nullptr)
	{
		OutProblem = Name.empty() ? "it needs a Class" : "there is no class called " + Name;
	}
	return Class;
}

/** For nodes that name a class of actors or components. */
void CheckClass(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Class");
	if (Name.empty() || Name != Query.Context.ClassName)
	{
		FindClass(Query, Name, Pins.Problem);
	}
}

/** The Target of a node that names a class, unless it is the Blueprint itself or there is only one. */
void AddTarget(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Class");
	if (Name.empty())
	{
		return;
	}
	const UClass* Class = Query.Context.Classes != nullptr ? Query.Context.Classes->Find(Name) : nullptr;
	if (Class == nullptr && Query.Context.Classes != nullptr)
	{
		// One that is not saved yet.
		Class = Query.Context.Classes->Find(Query.Blueprint.Parent);
	}
	if (Class == nullptr || !IsOnlyOneInGame(*Class))
	{
		Pins.Inputs.push_back(Target());
	}
}

void AddVariablePins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins, bool bSet)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Variable");
	const std::optional<FBlueprintVariableInfo> Variable = FindBlueprintVariable(
		Query.Blueprint, GetBlueprintSetting(Query.Node, "Class"), Name, Query.Context, Pins.Problem);
	if (!Variable)
	{
		return;
	}
	if (Variable->Type.bList)
	{
		Pins.Problem = Name + " is a list, which the nodes for lists are for";
		return;
	}
	if (bSet && !Variable->bCanSet)
	{
		Pins.Problem = Name + " can only be read";
		return;
	}
	AddTarget(Query, Pins);
	if (bSet)
	{
		Pins.Inputs.push_back(Pin("Value", Variable->Type));
	}
	Pins.Outputs.push_back(Pin("Value", Variable->Type));
}

void AddGetPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	AddVariablePins(Query, Pins, false);
}

void AddSetPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	AddVariablePins(Query, Pins, true);
}

void AddCallPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::optional<FBlueprintFunctionInfo> Found =
		FindBlueprintFunction(Query.Blueprint,
							  GetBlueprintSetting(Query.Node, "Class"),
							  GetBlueprintSetting(Query.Node, "Function"),
							  Query.Context,
							  Pins.Problem);
	if (!Found)
	{
		return;
	}
	AddTarget(Query, Pins);
	for (const FFunctionParameter& Parameter : Found->Parameters)
	{
		Pins.Inputs.push_back({Parameter.Name, Parameter.Type, ToTypedValue(Parameter.Default), false, {}});
	}
	if (Found->Result)
	{
		Pins.Outputs.push_back(Pin("Result", *Found->Result));
	}
	if (!Found->bPure)
	{
		AddEntryAndExit(Pins);
	}
}

void AddParameters(const std::vector<FBlueprintParameter>& Parameters, std::vector<FBlueprintPin>& Pins)
{
	for (const FBlueprintParameter& Parameter : Parameters)
	{
		Pins.push_back(Pin(Parameter.Name.c_str(), Parameter.Type));
	}
}

void AddCustomEventPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	AddParameters(Query.Node.Parameters, Pins.Outputs);
	Pins.Problem = CheckBlueprintName(GetBlueprintSetting(Query.Node, "Name"));
}

void AddNativeEventPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Name");
	const UClass* const Parent = FindClass(Query, Query.Blueprint.Parent, Pins.Problem);
	const FClassFunction* const Event = Parent != nullptr ? Parent->FindFunction(Name) : nullptr;
	if (Event == nullptr || !Event->HasFlag(EClassFunctionFlags::Event))
	{
		Pins.Problem = Query.Blueprint.Parent + " has no event called \"" + Name + "\"";
		return;
	}
	for (const FFunctionParameter& Parameter : Event->Parameters)
	{
		Pins.Outputs.push_back(Pin(Parameter.Name.c_str(), Parameter.Type));
	}
}

void AddCallParentPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Event");
	if (const std::optional<std::vector<FBlueprintParameter>> Event =
			FindParentEvent(Query.Blueprint, Name, Query.Context))
	{
		AddParameters(*Event, Pins.Inputs);
		return;
	}
	Pins.Problem = Query.Blueprint.Parent + " has no event called \"" + Name + "\"";
}

/** For timers, which call an event of the Blueprint's own without anything. */
void CheckCustomEvent(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Event");
	const std::optional<FBlueprintFunctionInfo> Event =
		FindBlueprintFunction(Query.Blueprint, {}, Name, Query.Context, Pins.Problem);
	if (Event && Event->Function != nullptr && !Event->Function->HasFlag(EClassFunctionFlags::Blueprint))
	{
		Pins.Problem = Name + " is no event of a Blueprint";
	}
	else if (Event && !Event->Parameters.empty())
	{
		Pins.Problem = Name + " is given something, which a timer has nothing for";
	}
}

const FComponentTypeInfo* CheckComponent(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Component");
	const FComponentTypeInfo* const Component =
		Query.Context.Types != nullptr ? Query.Context.Types->FindComponentType(Name) : nullptr;
	if (Component == nullptr)
	{
		Pins.Problem = Name.empty() ? "it needs a Component" : "there is no component called " + Name;
	}
	return Component;
}

void CheckComponentOnly(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	CheckComponent(Query, Pins);
}

void AddComponentValue(const FBlueprintPinQuery& Query, FBlueprintPins& Pins, bool bSet)
{
	const FComponentTypeInfo* const Component = CheckComponent(Query, Pins);
	if (Component == nullptr)
	{
		return;
	}
	const std::string Name = GetBlueprintSetting(Query.Node, "Property");
	const FPropertyInfo* const Property = Component->FindProperty(Name);
	const std::optional<FValueType> Type = Property != nullptr ? GetValueType(*Property) : std::nullopt;
	if (!Type)
	{
		Pins.Problem = Component->Name + " has no property called \"" + Name + "\" that Blueprints can use";
		return;
	}
	if (bSet)
	{
		Pins.Inputs.push_back(Pin("Value", *Type));
		return;
	}
	Pins.Outputs.push_back(Pin("Value", *Type));
}

void AddComponentGetPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	AddComponentValue(Query, Pins, false);
}

void AddComponentSetPins(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	AddComponentValue(Query, Pins, true);
}

void CheckKey(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	const std::string Name = GetBlueprintSetting(Query.Node, "Key");
	if (!FKey::FromName(Name).IsValid())
	{
		Pins.Problem = "there is no key called \"" + Name + "\"";
	}
}

void CheckAction(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	Pins.Problem = GetBlueprintSetting(Query.Node, "Action").empty() ? "it needs an Action" : "";
}

void CheckAxis(const FBlueprintPinQuery& Query, FBlueprintPins& Pins)
{
	Pins.Problem = GetBlueprintSetting(Query.Node, "Axis").empty() ? "it needs an Axis" : "";
}

// ---- All of them ----

using FTypes = std::vector<FBlueprintNodeType>;

void AddEventNodes(FTypes& Types)
{
	constexpr const char* Events = "Events";
	Types.push_back(
		{"BeginPlay", "Event BeginPlay", Events, "When the game starts, or the actor appears in it", EUse::Event});
	Types.push_back({"Tick",
					 "Event Tick",
					 Events,
					 "Every frame",
					 EUse::Event,
					 {},
					 {Pin("DeltaSeconds", EKind::Float, "Seconds since the last frame")}});
	Types.push_back({"EndPlay", "Event EndPlay", Events, "When the actor goes, or the game ends", EUse::Event});
	Types.push_back({"Hit",
					 "Event Hit",
					 Events,
					 "The actor began to touch another, with colliders that are solid for each other",
					 EUse::Event,
					 {},
					 {Pin("Other", EKind::Actor),
					  Pin("Location", EKind::Vector, "Where they met"),
					  Pin("Normal", EKind::Vector, "Points from the other one to this actor"),
					  Pin("Speed", EKind::Float, "How fast they came together, in metres per second"),
					  Pin("Impulse", EKind::Float, "How hard that was, in newton seconds")}});
	Types.push_back({"EndHit",
					 "Event EndHit",
					 Events,
					 "The actor stopped touching another",
					 EUse::Event,
					 {},
					 {Pin("Other", EKind::Actor)}});
	Types.push_back({"BeginOverlap",
					 "Event BeginOverlap",
					 Events,
					 "Another actor came into this one's collider, one of which is a trigger",
					 EUse::Event,
					 {},
					 {Pin("Other", EKind::Actor)}});
	Types.push_back({"EndOverlap",
					 "Event EndOverlap",
					 Events,
					 "Another actor left this one's collider",
					 EUse::Event,
					 {},
					 {Pin("Other", EKind::Actor)}});
	Types.push_back({"JointBroken",
					 "Event JointBroken",
					 Events,
					 "A joint broke that held the actor",
					 EUse::Event,
					 {},
					 {Pin("Joint", EKind::Actor)}});
	Types.push_back({"AnimationEvent",
					 "Animation Event {Name}",
					 Events,
					 "An animation of the actor, or of one below it, came to an event, such as a foot on the ground",
					 EUse::Event,
					 {},
					 {Pin("Name", EKind::String), Pin("Model", EKind::Actor)},
					 [](FCall& Call)
					 {
						 if (!Call.GetSetting(0).empty() &&
							 std::get<std::string>(Call.GetArguments()[0]) != Call.GetSetting(0))
						 {
							 Call.Stop();
						 }
					 },
					 {{"Name", ESetting::Text, "The event's name in the Animation panel; empty for all"}}});
	Types.push_back({"ButtonEvent",
					 "{Event} {Button}",
					 Events,
					 "The player used a button of the user interface: this actor, or one below it",
					 EUse::Event,
					 {},
					 {Pin("Button", EKind::Actor)},
					 [](FCall& Call)
					 {
						 const AActor* const Button =
							 Call.GetWorld().GetActor(std::get<FEntity>(Call.GetArguments()[0]));
						 const bool bFits = Call.GetSetting(0).empty() ||
											(Button != nullptr && Button->GetName() == Call.GetSetting(0));
						 if (!bFits || std::get<std::string>(Call.GetArguments()[1]) != Call.GetSetting(1))
						 {
							 Call.Stop();
						 }
					 },
					 {{"Button", ESetting::Text, "The button's name in the Outliner; empty for all"},
					  {"Event",
					   ESetting::Choice,
					   "What happened to it",
					   "Clicked",
					   "Clicked,Pressed,Released,Hovered,Unhovered"}}});
	Types.push_back({"CustomEvent",
					 "{Name}",
					 Events,
					 "An event of one's own, which nodes of this Blueprint and of others can call, and timers",
					 EUse::Event,
					 {},
					 {},
					 {},
					 {{"Name", ESetting::Text, "What it is called"}},
					 AddCustomEventPins});
	Types.push_back({"NativeEvent",
					 "Event {Name}",
					 Events,
					 "An event that the C++ class it derives from tells Blueprints of",
					 EUse::Event,
					 {},
					 {},
					 {},
					 {{"Name", ESetting::NativeEvent, "The function in C++, a BlueprintImplementableEvent"}},
					 AddNativeEventPins});
	Types.push_back(
		{"CallParent",
		 "Parent: {Event}",
		 Events,
		 "What the Blueprint it derives from does at an event, which is else replaced by what this one does",
		 EUse::Action,
		 {},
		 {},
		 RunCallParent,
		 {{"Event", ESetting::ParentEvent, "The event"}},
		 AddCallParentPins});
}

void AddInputNodes(FTypes& Types)
{
	constexpr const char* Input = "Input";
	FBlueprintNodeType& Action = Types.emplace_back();
	Action = {"InputAction",
			  "Input Action {Action}",
			  Input,
			  "The player pressed or let go of a key of an action, as the project's settings have them",
			  EUse::Event,
			  {},
			  {Exit("Pressed"), Exit("Released")},
			  [](FCall& Call)
			  {
				  const UWorld& World = Call.GetWorld();
				  const std::string& Name = Call.GetSetting(0);
				  RunPressedAndReleased(Call,
										World.GetPlayerInput().WasActionPressed(World.GetInput(), Name),
										World.GetPlayerInput().WasActionReleased(World.GetInput(), Name));
			  },
			  {{"Action", ESetting::Action, "An action of the project's settings"}, PausedSetting},
			  CheckAction};
	Action.bEachFrame = true;
	FBlueprintNodeType& Axis = Types.emplace_back();
	Axis = {"InputAxis",
			"Input Axis {Axis}",
			Input,
			"Every frame, with how far the player pushes an axis of the project's settings",
			EUse::Event,
			{},
			{Pin("Value", EKind::Float, "From -1 to 1, or how far the mouse moved")},
			[](FCall& Call)
			{
				const UWorld& World = Call.GetWorld();
				if (!HearsInput(Call))
				{
					Call.Stop();
					return;
				}
				Call.Set(0, World.GetPlayerInput().GetAxisValue(World.GetInput(), Call.GetSetting(0)));
			},
			{{"Axis", ESetting::Axis, "An axis of the project's settings"}, PausedSetting},
			CheckAxis};
	Axis.bEachFrame = true;
	FBlueprintNodeType& Key = Types.emplace_back();
	Key = {"InputKey",
		   "Key {Key}",
		   Input,
		   "The player pressed or let go of a key",
		   EUse::Event,
		   {},
		   {Exit("Pressed"), Exit("Released")},
		   [](FCall& Call)
		   {
			   const FKey Found = FKey::FromName(Call.GetSetting(0));
			   const FInputState& State = Call.GetWorld().GetInput();
			   RunPressedAndReleased(Call, Found.WasPressed(State), Found.WasReleased(State));
		   },
		   {{"Key", ESetting::Key, "A key, or a button of the mouse or a gamepad", "E"}, PausedSetting},
		   CheckKey};
	Key.bEachFrame = true;
	Types.push_back({"IsActionDown",
					 "Is {Action} Down",
					 Input,
					 "Whether the player holds a key of an action",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call)
					 {
						 const UWorld& World = Call.GetWorld();
						 Call.Set(0, World.GetPlayerInput().IsActionDown(World.GetInput(), Call.GetSetting(0)));
					 },
					 {{"Action", ESetting::Action, "An action of the project's settings"}},
					 CheckAction});
	Types.push_back({"GetAxisValue",
					 "Get Axis {Axis}",
					 Input,
					 "How far the player pushes an axis",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Float)},
					 [](FCall& Call)
					 {
						 const UWorld& World = Call.GetWorld();
						 Call.Set(0, World.GetPlayerInput().GetAxisValue(World.GetInput(), Call.GetSetting(0)));
					 },
					 {{"Axis", ESetting::Axis, "An axis of the project's settings"}},
					 CheckAxis});
	Types.push_back({"IsKeyDown",
					 "Is {Key} Down",
					 Input,
					 "Whether the player holds a key",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call)
					 { Call.Set(0, FKey::FromName(Call.GetSetting(0)).IsDown(Call.GetWorld().GetInput())); },
					 {{"Key", ESetting::Key, "A key, or a button of the mouse or a gamepad", "E"}},
					 CheckKey});
	Types.push_back({"ShowMouseCursor",
					 "Show Mouse Cursor",
					 Input,
					 "Shows the cursor, for a menu, or gives the mouse back to the game",
					 EUse::Action,
					 {Pin("Show", EKind::Bool, true)},
					 {},
					 [](FCall& Call)
					 {
						 if (APlayerController* const Player = Call.GetWorld().GetFirstPlayerController())
						 {
							 Player->bShowMouseCursor = Call.Get<bool>(0);
						 }
					 }});
}

void AddFlowNodes(FTypes& Types)
{
	constexpr const char* Flow = "Flow";
	Types.push_back({"Branch",
					 "Branch",
					 Flow,
					 "Goes on one way or the other",
					 EUse::Flow,
					 {Enter(), Pin("Condition", EKind::Bool)},
					 {Exit("True"), Exit("False")},
					 [](FCall& Call) { Call.Then(Call.Get<bool>(0) ? 0 : 1); }});
	Types.push_back({"Sequence",
					 "Sequence",
					 Flow,
					 "Does one thing after the other",
					 EUse::Flow,
					 {Enter()},
					 {Exit("First"), Exit("Second"), Exit("Third"), Exit("Fourth"), Exit("Fifth")},
					 [](FCall& Call)
					 {
						 const size_t Last = Call.GetNode().Exits.size() - 1;
						 for (size_t Index = 0; Index < Last; ++Index)
						 {
							 if (!Call.Run(Index))
							 {
								 return;
							 }
						 }
						 Call.Then(Last);
					 }});
	Types.push_back({"ForLoop",
					 "For Loop",
					 Flow,
					 "Does something once for each whole number from First to Last",
					 EUse::Flow,
					 {Enter(), Pin("First", EKind::Int), Pin("Last", EKind::Int)},
					 {Exit("Body"), Exit("Completed"), Pin("Index", EKind::Int)},
					 RunForLoop});
	Types.push_back({"WhileLoop",
					 "While Loop",
					 Flow,
					 "Does something again and again while the condition is true, all of it in this frame",
					 EUse::Flow,
					 {Enter(), Pin("Condition", EKind::Bool)},
					 {Exit("Body"), Exit("Completed")},
					 RunWhileLoop});
	Types.push_back({"ForEachActor",
					 "For Each {Class}",
					 Flow,
					 "Does something with each actor of a class that is in the level",
					 EUse::Flow,
					 {Enter()},
					 {Exit("Body"), Exit("Completed"), Pin("Actor", EKind::Actor), Pin("Index", EKind::Int)},
					 RunForEachActor,
					 {ClassSetting},
					 CheckClass});
	Types.push_back({"Delay",
					 "Delay",
					 Flow,
					 "Goes on some seconds later. Entering it again meanwhile changes nothing",
					 EUse::Flow,
					 {Enter(), Pin("Seconds", EKind::Float, 1.0f)},
					 {Exit(BlueprintExitName)},
					 StartDelay,
					 {},
					 nullptr,
					 UpdateDelay});
	Types.push_back(
		{"PlayOverTime",
		 "Play over Time",
		 Flow,
		 "Goes from 0 to 1 in some seconds, and back with Reverse, for doors, lifts and fades: what follows "
		 "Update runs in each frame meanwhile, as Unreal's timelines do",
		 EUse::Flow,
		 {Exit("Play", "On from where it is"),
		  Exit("PlayFromStart"),
		  Exit("Reverse", "Back from where it is"),
		  Exit("Stop"),
		  Pin("Seconds", EKind::Float, 1.0f),
		  Pin("Smooth", EKind::Bool, "Begins and ends slowly"),
		  Pin("Loop", EKind::Bool, "Begins anew at the end")},
		 {Exit("Update"), Exit("Finished"), Pin("Alpha", EKind::Float, "From 0 to 1")},
		 StartPlayOverTime,
		 {},
		 nullptr,
		 UpdatePlayOverTime});
	Types.push_back({"DoOnce",
					 "Do Once",
					 Flow,
					 "Goes on the first time only, until Reset",
					 EUse::Flow,
					 {Enter(), Exit("Reset")},
					 {Exit(BlueprintExitName)},
					 [](FCall& Call)
					 {
						 bool& bDone = Call.GetState().bFlag;
						 if (Call.GetEntry() == 0 && !bDone)
						 {
							 Call.Then(0);
						 }
						 bDone = Call.GetEntry() == 0;
					 }});
	Types.push_back({"FlipFlop",
					 "Flip Flop",
					 Flow,
					 "Goes on through A, then B, then A again",
					 EUse::Flow,
					 {Enter()},
					 {Exit("A"), Exit("B"), Pin("IsA", EKind::Bool)},
					 [](FCall& Call)
					 {
						 bool& bWasA = Call.GetState().bFlag;
						 bWasA = !bWasA;
						 Call.Set(0, bWasA);
						 Call.Then(bWasA ? 0 : 1);
					 }});
	Types.push_back({"Gate",
					 "Gate",
					 Flow,
					 "Goes on while it is open",
					 EUse::Flow,
					 {Enter(), Exit("Open"), Exit("Close"), Exit("Toggle"), Pin("StartClosed", EKind::Bool)},
					 {Exit(BlueprintExitName)},
					 RunGate});
	constexpr FBlueprintSettingType EventSetting{
		"Event", ESetting::CustomEvent, "An event of this Blueprint (Custom Event) that is given nothing"};
	Types.push_back({"SetTimer",
					 "Set Timer {Event}",
					 Flow,
					 "Calls an event of this Blueprint some seconds later, or again and again",
					 EUse::Action,
					 {Pin("Seconds", EKind::Float, 1.0f), Pin("Loop", EKind::Bool)},
					 {},
					 [](FCall& Call)
					 { Call.GetInstance().SetTimer(Call.GetSetting(0), Call.Get<float>(0), Call.Get<bool>(1)); },
					 {EventSetting},
					 CheckCustomEvent});
	Types.push_back({"ClearTimer",
					 "Clear Timer {Event}",
					 Flow,
					 "Ends the timer that calls an event",
					 EUse::Action,
					 {},
					 {},
					 [](FCall& Call) { Call.GetInstance().SetTimer(Call.GetSetting(0), 0.0f, false); },
					 {EventSetting},
					 CheckCustomEvent});
}

void AddVariableNodes(FTypes& Types)
{
	constexpr const char* Variables = "Variables";
	constexpr FBlueprintSettingType Owner{"Class", ESetting::Class, "Whose it is; empty for this Blueprint"};
	constexpr FBlueprintSettingType Variable{
		"Variable", ESetting::Variable, "A variable, or a property of a C++ class"};
	Types.push_back({"GetVariable",
					 "Get {Variable}",
					 Variables,
					 "What a variable is now, or a property of a C++ class",
					 EUse::Pure,
					 {},
					 {},
					 RunGetVariable,
					 {Owner, Variable},
					 AddGetPins});
	Types.push_back({"SetVariable",
					 "Set {Variable}",
					 Variables,
					 "Gives a variable another value, or a property of a C++ class",
					 EUse::Action,
					 {},
					 {},
					 RunSetVariable,
					 {Owner, Variable},
					 AddSetPins});

	constexpr const char* Lists = "Lists";
	Types.push_back({"ForEachInList",
					 "For Each in {Variable}",
					 Lists,
					 "Does something with each entry of a list, as it is when the loop begins",
					 EUse::Flow,
					 {Enter()},
					 {Exit("Body"), Exit("Completed"), Pin("Index", EKind::Int)},
					 RunForEachInList,
					 {ListSetting},
					 AddItemOutput});
	Types.push_back({"ListAdd",
					 "Add to {Variable}",
					 Lists,
					 "Adds an entry to the end of a list",
					 EUse::Action,
					 {},
					 {},
					 [](FCall& Call)
					 {
						 FDynamicValue Item = Call.GetValue(0);
						 Call.GetList().push_back(std::move(Item));
						 Call.StoreList();
					 },
					 {ListSetting},
					 AddItemInput});
	Types.push_back({"ListGet",
					 "Get from {Variable}",
					 Lists,
					 "An entry of a list, the first of which is 0",
					 EUse::Pure,
					 {Pin("Index", EKind::Int)},
					 {},
					 [](FCall& Call)
					 {
						 if (const std::optional<size_t> Place = FindPlace(Call, 0))
						 {
							 Call.Set(0, Call.GetList()[*Place]);
						 }
					 },
					 {ListSetting},
					 AddItemOutput});
	Types.push_back({"ListSet",
					 "Set in {Variable}",
					 Lists,
					 "Puts another entry in the place of one",
					 EUse::Action,
					 {Pin("Index", EKind::Int)},
					 {},
					 [](FCall& Call)
					 {
						 if (const std::optional<size_t> Place = FindPlace(Call, 0))
						 {
							 FDynamicValue Item = Call.GetValue(1);
							 Call.GetList()[*Place] = std::move(Item);
							 Call.StoreList();
						 }
					 },
					 {ListSetting},
					 AddItemInput});
	Types.push_back({"ListRemoveAt",
					 "Remove from {Variable} at",
					 Lists,
					 "Takes the entry at a place away; those after it move up",
					 EUse::Action,
					 {Pin("Index", EKind::Int)},
					 {},
					 [](FCall& Call)
					 {
						 if (const std::optional<size_t> Place = FindPlace(Call, 0))
						 {
							 std::vector<FDynamicValue>& List = Call.GetList();
							 List.erase(List.begin() + static_cast<std::ptrdiff_t>(*Place));
							 Call.StoreList();
						 }
					 },
					 {ListSetting},
					 AddNothingToList});
	Types.push_back({"ListRemove",
					 "Remove from {Variable}",
					 Lists,
					 "Takes all entries away that are equal to one",
					 EUse::Action,
					 {},
					 {},
					 [](FCall& Call)
					 {
						 const FDynamicValue Item = Call.GetValue(0);
						 std::erase(Call.GetList(), Item);
						 Call.StoreList();
					 },
					 {ListSetting},
					 AddItemInput});
	Types.push_back({"ListClear",
					 "Clear {Variable}",
					 Lists,
					 "Takes all entries away",
					 EUse::Action,
					 {},
					 {},
					 [](FCall& Call)
					 {
						 Call.GetList().clear();
						 Call.StoreList();
					 },
					 {ListSetting},
					 AddNothingToList});
	Types.push_back({"ListLength",
					 "Length of {Variable}",
					 Lists,
					 "How many entries a list has",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Int)},
					 [](FCall& Call) { Call.Set(0, static_cast<int32>(Call.GetList().size())); },
					 {ListSetting},
					 AddNothingToList});
	Types.push_back({"ListFind",
					 "Find in {Variable}",
					 Lists,
					 "Where a list has an entry, or -1",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Int)},
					 [](FCall& Call) { Call.Set(0, FindInList(Call)); },
					 {ListSetting},
					 AddItemInput});
	Types.push_back({"ListContains",
					 "{Variable} Contains",
					 Lists,
					 "Whether a list has an entry",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call) { Call.Set(0, FindInList(Call) >= 0); },
					 {ListSetting},
					 AddItemInput});
}

void AddActorNodes(FTypes& Types)
{
	constexpr const char* Actor = "Actor";
	Types.push_back({"Self",
					 "Self",
					 Actor,
					 "This actor, or the one that this component is part of",
					 EUse::Pure,
					 {},
					 {Pin("Self", EKind::Actor)},
					 [](FCall& Call) { Call.SetActor(0, Call.GetSelf()); }});
	Types.push_back({"Call",
					 "{Function}",
					 Actor,
					 "Calls a function of a class, or an event of a Blueprint",
					 EUse::Flow,
					 {},
					 {},
					 RunCall,
					 {{"Class", ESetting::Class, "Whose function it is; empty for this Blueprint"},
					  {"Function", ESetting::Function, "The function"}},
					 AddCallPins});
	Types.push_back({"Cast",
					 "Cast to {Class}",
					 Actor,
					 "Goes on through Then if an actor is of a class, or has a component of it, else through Failed",
					 EUse::Flow,
					 {Enter(), Pin("Actor", EKind::Actor)},
					 {Exit(BlueprintExitName), Exit("Failed"), Pin("As", EKind::Actor)},
					 [](FCall& Call)
					 {
						 const UClass* const Class = Call.GetNode().Class;
						 const AActor* const Found = Call.GetActor(0);
						 const bool bFits =
							 IsValid(Found) && (Found->IsA(Class) || Found->FindComponentByClass(Class) != nullptr);
						 Call.SetActor(0, bFits ? Found : nullptr);
						 Call.Then(bFits ? 0 : 1);
					 },
					 {ClassSetting},
					 CheckClass});
	Types.push_back({"IsA",
					 "Is a {Class}",
					 Actor,
					 "Whether an actor is of a class, or has a component of it",
					 EUse::Pure,
					 {Pin("Actor", EKind::Actor)},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call)
					 {
						 const UClass* const Class = Call.GetNode().Class;
						 const AActor* const Found = Call.GetActor(0);
						 Call.Set(
							 0, IsValid(Found) && (Found->IsA(Class) || Found->FindComponentByClass(Class) != nullptr));
					 },
					 {ClassSetting},
					 CheckClass});
	Types.push_back({"IsValid",
					 "Is Valid",
					 Actor,
					 "Whether there is an actor, which was not destroyed",
					 EUse::Pure,
					 {Pin("Actor", EKind::Actor)},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call) { Call.Set(0, IsValid(Call.GetActor(0))); }});
	Types.push_back({"SameActor",
					 "Same Actor",
					 Actor,
					 "Whether two actors are the same one",
					 EUse::Pure,
					 {Pin("A", EKind::Actor), Target("B")},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call) { Call.Set(0, Call.GetActor(0) == Call.GetActor(1)); }});
	Types.push_back({"FindActor",
					 "Find Actor",
					 Actor,
					 "The actor with a name in the Outliner, or none",
					 EUse::Pure,
					 {Pin("Name", EKind::String)},
					 {Pin("Actor", EKind::Actor)},
					 [](FCall& Call) { Call.SetActor(0, Call.GetWorld().FindActor(Call.Get<std::string>(0))); }});
	Types.push_back({"FindChild",
					 "Find Child",
					 Actor,
					 "The actor with a name below another in the Outliner, however deep, or none",
					 EUse::Pure,
					 {Target(), Pin("Name", EKind::String)},
					 {Pin("Actor", EKind::Actor)},
					 [](FCall& Call)
					 {
						 const AActor* const Parent = Call.NeedActor(0);
						 Call.Set(
							 0,
							 Parent != nullptr
								 ? FindBelow(Call.GetWorld().GetScene(), Parent->GetEntity(), Call.Get<std::string>(1))
								 : NullEntity);
					 }});

	constexpr const char* Components = "Components";
	constexpr FBlueprintSettingType Property{
		"Property", ESetting::ComponentProperty, "One of its properties, by its name in scene files"};
	Types.push_back({"GetComponentValue",
					 "Get {Component} {Property}",
					 Components,
					 "A property of a component as the Details panel shows it, such as the Text of a TextBlock",
					 EUse::Pure,
					 {Target()},
					 {},
					 [](FCall& Call)
					 {
						 if (const void* const Component = FindComponent(Call))
						 {
							 Call.Set(0, GetTypedPropertyValue(*Call.GetNode().ComponentProperty, Component));
						 }
					 },
					 {ComponentSetting, Property},
					 AddComponentGetPins});
	Types.push_back({"SetComponentValue",
					 "Set {Component} {Property}",
					 Components,
					 "Changes a property of a component, such as the Intensity of a PointLight",
					 EUse::Action,
					 {Target()},
					 {},
					 [](FCall& Call)
					 {
						 void* const Component = FindComponent(Call);
						 const FPropertyInfo& Changed = *Call.GetNode().ComponentProperty;
						 if (Component != nullptr && !SetTypedPropertyValue(Changed, Component, Call.GetValue(1)))
						 {
							 Call.Warn(Changed.Name + " cannot be \"" + Call.Get<std::string>(1) + "\"");
						 }
					 },
					 {ComponentSetting, Property},
					 AddComponentSetPins});
	Types.push_back({"HasComponent",
					 "Has {Component}",
					 Components,
					 "Whether an actor has a component",
					 EUse::Pure,
					 {Target()},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call)
					 {
						 const AActor* const Found = Call.GetActor(0);
						 const FRegistry& Registry = Call.GetWorld().GetScene().GetRegistry();
						 Call.Set(0,
								  Found != nullptr && Registry.IsValid(Found->GetEntity()) &&
									  Call.GetNode().Component->Has(Registry, Found->GetEntity()));
					 },
					 {ComponentSetting},
					 CheckComponentOnly});
	Types.push_back({"AddComponent",
					 "Add {Component}",
					 Components,
					 "Gives an actor a component, unless it has it already",
					 EUse::Action,
					 {Target()},
					 {},
					 [](FCall& Call)
					 {
						 FRegistry& Registry = Call.GetWorld().GetScene().GetRegistry();
						 const AActor* const Found = Call.NeedActor(0);
						 if (Found != nullptr && Registry.IsValid(Found->GetEntity()))
						 {
							 Call.GetNode().Component->FindOrAdd(Registry, Found->GetEntity());
						 }
					 },
					 {ComponentSetting},
					 CheckComponentOnly});
	Types.push_back({"RemoveComponent",
					 "Remove {Component}",
					 Components,
					 "Takes a component away from an actor",
					 EUse::Action,
					 {Target()},
					 {},
					 [](FCall& Call)
					 {
						 FRegistry& Registry = Call.GetWorld().GetScene().GetRegistry();
						 const AActor* const Found = Call.NeedActor(0);
						 if (Found != nullptr && Registry.IsValid(Found->GetEntity()) &&
							 Call.GetNode().Component->Has(Registry, Found->GetEntity()))
						 {
							 Call.GetNode().Component->Remove(Registry, Found->GetEntity());
						 }
					 },
					 {ComponentSetting},
					 CheckComponentOnly});
}

void AddGameNodes(FTypes& Types)
{
	constexpr const char* Game = "Game";
	Types.push_back({"Print",
					 "Print",
					 Game,
					 "Writes a text to the Output Log",
					 EUse::Action,
					 {Pin("Text", EKind::String, std::string("Hello"))},
					 {},
					 [](FCall& Call) { PP_LOG(Blueprint, Log, "%s", Call.Get<std::string>(0).c_str()); }});
	Types.push_back({"SpawnActor",
					 "Spawn Actor",
					 Game,
					 "Makes an actor of a class, one of C++ or a Blueprint",
					 EUse::Action,
					 {Pin("Class", EKind::Class), Pin("Location", EKind::Vector), Pin("Rotation", EKind::Rotator)},
					 {Pin("Actor", EKind::Actor)},
					 [](FCall& Call)
					 {
						 const std::string Name = Call.Get<std::string>(0);
						 const UClass* const Class = Call.GetWorld().GetClasses().Find(Name);
						 if (Class == nullptr)
						 {
							 Call.Warn(Name.empty() ? "it has no Class" : "there is no class called " + Name);
							 Call.SetActor(0, nullptr);
							 return;
						 }
						 Call.SetActor(0,
									   Call.GetWorld().SpawnActor(
										   Class, Call.Get<FVector>(1), ToRotator(Call.Get<FVector>(2)).Quaternion()));
					 }});
	Types.push_back({"SpawnPrefab",
					 "Spawn Prefab",
					 Game,
					 "Adds a prefab or a model of the project to the level",
					 EUse::Action,
					 {Pin("Path", EKind::String, "Such as Prefabs/Enemy.prefab.json"),
					  Pin("Location", EKind::Vector),
					  Pin("Rotation", EKind::Rotator)},
					 {Pin("Actor", EKind::Actor)},
					 [](FCall& Call)
					 {
						 Call.SetActor(0,
									   Call.GetWorld().SpawnPrefab(Call.Get<std::string>(0),
																   Call.Get<FVector>(1),
																   ToRotator(Call.Get<FVector>(2)).Quaternion()));
					 }});
	Types.push_back({"GetPlayerPawn",
					 "Get Player Pawn",
					 Game,
					 "What the player controls, or none",
					 EUse::Pure,
					 {},
					 {Pin("Pawn", EKind::Actor)},
					 [](FCall& Call) { Call.SetActor(0, Call.GetWorld().GetPlayerPawn()); }});
	Types.push_back({"GetPlayerController",
					 "Get Player Controller",
					 Game,
					 "The player's controller, or none",
					 EUse::Pure,
					 {},
					 {Pin("Controller", EKind::Actor)},
					 [](FCall& Call) { Call.SetActor(0, Call.GetWorld().GetFirstPlayerController()); }});
	Types.push_back({"GetGameMode",
					 "Get Game Mode",
					 Game,
					 "The game's rules, or none",
					 EUse::Pure,
					 {},
					 {Pin("GameMode", EKind::Actor)},
					 [](FCall& Call) { Call.SetActor(0, Call.GetWorld().GetAuthGameMode()); }});
	Types.push_back({"GetTime",
					 "Get Game Time",
					 Game,
					 "Seconds the game has played, without those it was paused",
					 EUse::Pure,
					 {},
					 {Pin("Seconds", EKind::Float)},
					 [](FCall& Call) { Call.Set(0, Call.GetWorld().GetTimeSeconds()); }});
	Types.push_back({"GetDeltaSeconds",
					 "Get Delta Seconds",
					 Game,
					 "Seconds since the last frame: what moves by itself moves by its speed times this",
					 EUse::Pure,
					 {},
					 {Pin("Seconds", EKind::Float)},
					 [](FCall& Call) { Call.Set(0, Call.GetWorld().GetDeltaSeconds()); }});
	Types.push_back({"OpenLevel",
					 "Open Level",
					 Game,
					 "Plays another scene of the project from the next frame on",
					 EUse::Action,
					 {Pin("Path", EKind::String, "Such as Scenes/Level2.scene.json")},
					 {},
					 [](FCall& Call) { Call.GetWorld().OpenLevel(Call.Get<std::string>(0)); }});
	Types.push_back({"RestartLevel",
					 "Restart Level",
					 Game,
					 "Plays this level from its start",
					 EUse::Action,
					 {},
					 {},
					 [](FCall& Call) { Call.GetWorld().RestartLevel(); }});
	Types.push_back({"QuitGame",
					 "Quit Game",
					 Game,
					 "Ends the game, or stops playing in the editor",
					 EUse::Action,
					 {},
					 {},
					 [](FCall& Call) { Call.GetWorld().QuitGame(); }});
	Types.push_back({"SetGamePaused",
					 "Set Game Paused",
					 Game,
					 "Pauses the game, or lets it play on. Input events with When Paused happen meanwhile",
					 EUse::Action,
					 {Pin("Paused", EKind::Bool, true)},
					 {},
					 [](FCall& Call) { Call.GetWorld().SetGamePaused(Call.Get<bool>(0)); }});
	Types.push_back({"IsGamePaused",
					 "Is Game Paused",
					 Game,
					 "Whether the game is paused",
					 EUse::Pure,
					 {},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call) { Call.Set(0, Call.GetWorld().IsPaused()); }});
	Types.push_back({"LineTrace",
					 "Line Trace",
					 Game,
					 "The first thing between two points, triggers left out",
					 EUse::Action,
					 {Pin("Start", EKind::Vector), Pin("End", EKind::Vector), Pin("IgnoreSelf", EKind::Bool, true)},
					 {Pin("Hit", EKind::Bool),
					  Pin("Actor", EKind::Actor),
					  Pin("Location", EKind::Vector),
					  Pin("Normal", EKind::Vector, "Points away from the surface"),
					  Pin("Distance", EKind::Float)},
					 RunLineTrace});
	Types.push_back({"GetGroundHeight",
					 "Get Ground Height",
					 Game,
					 "How high a landscape is at a place",
					 EUse::Pure,
					 {Pin("Location", EKind::Vector)},
					 {Pin("Height", EKind::Float), Pin("Found", EKind::Bool)},
					 [](FCall& Call)
					 {
						 const std::optional<float> Height = Call.GetWorld().GetLandscapeHeight(Call.Get<FVector>(0));
						 Call.Set(0, Height.value_or(0.0f));
						 Call.Set(1, Height.has_value());
					 }});
	Types.push_back(
		{"SaveVariables",
		 "Save Variables",
		 Game,
		 "Saves the variables of this Blueprint under a name, for the next time the game is played. Actors are left "
		 "out, as they are of this level only",
		 EUse::Action,
		 {Pin("Slot", EKind::String, std::string("Progress"))},
		 {Pin("Saved", EKind::Bool)},
		 [](FCall& Call)
		 { Call.Set(0, Call.GetWorld().SaveBlueprintToSlot(Call.GetObject(), Call.Get<std::string>(0))); }});
	Types.push_back(
		{"LoadVariables",
		 "Load Variables",
		 Game,
		 "Gives the variables of this Blueprint what Save Variables saved",
		 EUse::Action,
		 {Pin("Slot", EKind::String, std::string("Progress"))},
		 {Pin("Loaded", EKind::Bool)},
		 [](FCall& Call)
		 { Call.Set(0, Call.GetWorld().LoadBlueprintFromSlot(Call.GetObject(), Call.Get<std::string>(0))); }});
	Types.push_back({"SaveExists",
					 "Does Save Exist",
					 Game,
					 "Whether something was saved under a name",
					 EUse::Pure,
					 {Pin("Slot", EKind::String, std::string("Progress"))},
					 {Pin("Result", EKind::Bool)},
					 [](FCall& Call) { Call.Set(0, Call.GetWorld().DoesSaveGameExist(Call.Get<std::string>(0))); }});
	Types.push_back({"DeleteSave",
					 "Delete Save",
					 Game,
					 "Forgets what was saved under a name",
					 EUse::Action,
					 {Pin("Slot", EKind::String, std::string("Progress"))},
					 {},
					 [](FCall& Call) { Call.GetWorld().DeleteGameInSlot(Call.Get<std::string>(0)); }});

	constexpr const char* Sound = "Sound and Effects";
	Types.push_back({"PlaySound",
					 "Play Sound",
					 Sound,
					 "Plays a sound once, the same wherever the listener is",
					 EUse::Action,
					 {Pin("Sound", EAssetType::Sound), Pin("Volume", EKind::Float, 1.0f)},
					 {},
					 [](FCall& Call)
					 {
						 Call.GetWorld().PlaySound2D(FSoundAsset{Call.Get<FAssetRef>(0).Id},
													 Call.Get<float>(1),
													 FindSoundGroup(Call.GetSetting(0)));
					 },
					 {GroupSetting}});
	Types.push_back(
		{"PlaySoundAtLocation",
		 "Play Sound at Location",
		 Sound,
		 "Plays a sound once at a place in the world",
		 EUse::Action,
		 {Pin("Sound", EAssetType::Sound), Pin("Location", EKind::Vector), Pin("Volume", EKind::Float, 1.0f)},
		 {},
		 [](FCall& Call)
		 {
			 Call.GetWorld().PlaySoundAtLocation(FSoundAsset{Call.Get<FAssetRef>(0).Id},
												 Call.Get<FVector>(1),
												 Call.Get<float>(2),
												 FindSoundGroup(Call.GetSetting(0)));
		 },
		 {GroupSetting}});
	Types.push_back({"SetAudioPlaying",
					 "Set Audio Playing",
					 Sound,
					 "Starts an actor's AudioSource from its beginning, or stops it",
					 EUse::Action,
					 {Target(), Pin("Play", EKind::Bool, true)},
					 {},
					 [](FCall& Call)
					 {
						 const AActor* const Actor = Call.NeedActor(0);
						 IAudioEngine* const Audio = Call.GetWorld().GetAudio();
						 if (Actor == nullptr || Audio == nullptr)
						 {
							 return;
						 }
						 if (Call.Get<bool>(1))
						 {
							 Audio->Play(Call.GetWorld().GetScene(), Actor->GetEntity());
						 }
						 else
						 {
							 Audio->Stop(Actor->GetEntity());
						 }
					 }});
	Types.push_back({"SetSoundVolume",
					 "Set {Group} Volume",
					 Sound,
					 "The volume of one kind of sound, for an options menu",
					 EUse::Action,
					 {Pin("Volume", EKind::Float, 1.0f)},
					 {},
					 [](FCall& Call)
					 { Call.GetWorld().SetSoundGroupVolume(FindSoundGroup(Call.GetSetting(0)), Call.Get<float>(0)); },
					 {GroupSetting}});
	Types.push_back({"SetMasterVolume",
					 "Set Master Volume",
					 Sound,
					 "The volume of all sounds",
					 EUse::Action,
					 {Pin("Volume", EKind::Float, 1.0f)},
					 {},
					 [](FCall& Call) { Call.GetWorld().SetMasterVolume(Call.Get<float>(0)); }});
	Types.push_back(
		{"PlayAnimation",
		 "Play Animation",
		 Sound,
		 "Plays an animation from its start on a model: the AnimationPlayer of an actor, or of one below it",
		 EUse::Action,
		 {Target(),
		  Pin("Animation", EAssetType::Animation),
		  Pin("Loop", EKind::Bool),
		  Pin("PlayRate", EKind::Float, 1.0f)},
		 {},
		 [](FCall& Call)
		 {
			 const AActor* const Actor = Call.NeedActor(0);
			 const auto Player = Actor != nullptr ? Actor->FindComponentInChildren<FAnimationPlayerComponent>()
												  : TComponentRef<FAnimationPlayerComponent>();
			 if (!Player)
			 {
				 Call.Warn("there is no AnimationPlayer");
				 return;
			 }
			 Player->bLoop = Call.Get<bool>(2);
			 Player->PlayRate = Call.Get<float>(3);
			 Player->Play(Call.Get<FAssetRef>(1).Id);
		 }});
	Types.push_back({"SetEffectPlaying",
					 "Set Effect Playing",
					 Sound,
					 "Plays the particle system of an actor from its start, or stops it",
					 EUse::Action,
					 {Target(), Pin("Play", EKind::Bool, true)},
					 {},
					 [](FCall& Call)
					 {
						 const AActor* const Actor = Call.NeedActor(0);
						 const auto Effect = Actor != nullptr ? Actor->FindComponent<FParticleSystemComponent>()
															  : TComponentRef<FParticleSystemComponent>();
						 if (!Effect)
						 {
							 Call.Warn("there is no ParticleSystem");
						 }
						 else if (Call.Get<bool>(1))
						 {
							 Effect->Play();
						 }
						 else
						 {
							 Effect->Stop();
						 }
					 }});
}

void AddNumberNodes(FTypes& Types)
{
	constexpr const char* Math = "Math";
	const auto Add = [&Types](const char* Name,
							  const char* Title,
							  const char* Tooltip,
							  std::vector<FBlueprintPin> Inputs,
							  FValueType Result,
							  FRun Run)
	{
		Types.push_back(
			{Name, Title, Math, Tooltip, EUse::Pure, std::move(Inputs), {Pin("Result", Result)}, std::move(Run)});
	};
	const std::vector<FBlueprintPin> Two = {Pin("A", EKind::Float), Pin("B", EKind::Float)};
	const std::vector<FBlueprintPin> One = {Pin("Value", EKind::Float)};
	const std::vector<FBlueprintPin> Angle = {Pin("Degrees", EKind::Float)};
	Add("Add", "Add", "A + B", Two, EKind::Float, Function([](float A, float B) { return A + B; }));
	Add("Subtract", "Subtract", "A - B", Two, EKind::Float, Function([](float A, float B) { return A - B; }));
	Add("Multiply",
		"Multiply",
		"A x B",
		{Pin("A", EKind::Float), Pin("B", EKind::Float, 1.0f)},
		EKind::Float,
		Function([](float A, float B) { return A * B; }));
	Add("Divide",
		"Divide",
		"A / B, and 0 if B is 0",
		{Pin("A", EKind::Float), Pin("B", EKind::Float, 1.0f)},
		EKind::Float,
		Function([](float A, float B) { return B != 0.0f ? A / B : 0.0f; }));
	Add("Modulo",
		"Modulo",
		"What is left of A when B is taken away as often as it can be, and 0 if B is 0",
		{Pin("A", EKind::Float), Pin("B", EKind::Float, 1.0f)},
		EKind::Float,
		Function([](float A, float B) { return B != 0.0f ? std::fmod(A, B) : 0.0f; }));
	Add("Power",
		"Power",
		"Base to the power of Exponent, and 0 where that is no number",
		{Pin("Base", EKind::Float), Pin("Exponent", EKind::Float, 2.0f)},
		EKind::Float,
		Function(
			[](float A, float B)
			{
				const float Result = std::pow(A, B);
				return std::isfinite(Result) ? Result : 0.0f;
			}));
	Add("Min", "Min", "The smaller one", Two, EKind::Float, Function([](float A, float B) { return std::min(A, B); }));
	Add("Max", "Max", "The larger one", Two, EKind::Float, Function([](float A, float B) { return std::max(A, B); }));
	Add("Clamp",
		"Clamp",
		"Keeps a number between two others",
		{Pin("Value", EKind::Float), Pin("Min", EKind::Float), Pin("Max", EKind::Float, 1.0f)},
		EKind::Float,
		Function([](float Value, float Low, float High) { return std::max(Low, std::min(Value, High)); }));
	Add("Lerp",
		"Lerp",
		"From A to B as Alpha goes from 0 to 1",
		{Pin("A", EKind::Float), Pin("B", EKind::Float, 1.0f), Pin("Alpha", EKind::Float)},
		EKind::Float,
		Function([](float A, float B, float Alpha) { return A + (B - A) * Alpha; }));
	Add("MapRange",
		"Map Range",
		"Where a number is between two others, as the same place between another two",
		{Pin("Value", EKind::Float),
		 Pin("FromMin", EKind::Float),
		 Pin("FromMax", EKind::Float, 1.0f),
		 Pin("ToMin", EKind::Float),
		 Pin("ToMax", EKind::Float, 1.0f)},
		EKind::Float,
		Function([](float Value, float FromMin, float FromMax, float ToMin, float ToMax)
				 { return FMath::GetMappedRangeValueClamped({FromMin, FromMax}, {ToMin, ToMax}, Value); }));
	Add("InterpTo",
		"Interp To",
		"A step from Current towards Target, the faster the farther it is: for what follows something",
		{Pin("Current", EKind::Float),
		 Pin("Target", EKind::Float),
		 Pin("DeltaSeconds", EKind::Float),
		 Pin("Speed", EKind::Float, 5.0f)},
		EKind::Float,
		Function([](float Current, float Goal, float DeltaSeconds, float Speed)
				 { return FMath::FInterpTo(Current, Goal, DeltaSeconds, Speed); }));
	Add("Abs", "Abs", "Without its sign", One, EKind::Float, Function([](float Value) { return std::abs(Value); }));
	Add("Negate", "Negate", "0 - Value", One, EKind::Float, Function([](float Value) { return -Value; }));
	Add("Sign", "Sign", "-1, 0 or 1", One, EKind::Float, Function([](float Value) { return FMath::Sign(Value); }));
	Add("Sqrt",
		"Square Root",
		"The square root, and 0 of a negative number",
		One,
		EKind::Float,
		Function([](float Value) { return std::sqrt(std::max(Value, 0.0f)); }));
	Add("Floor",
		"Floor",
		"The next whole number below",
		One,
		EKind::Float,
		Function([](float Value) { return std::floor(Value); }));
	Add("Ceil",
		"Ceil",
		"The next whole number above",
		One,
		EKind::Float,
		Function([](float Value) { return std::ceil(Value); }));
	Add("Round",
		"Round",
		"The nearest whole number",
		One,
		EKind::Float,
		Function([](float Value) { return std::round(Value); }));
	Add("Sin",
		"Sin",
		"Goes up and down between -1 and 1, once in 360 degrees",
		Angle,
		EKind::Float,
		Function([](float Degrees) { return std::sin(glm::radians(Degrees)); }));
	Add("Cos",
		"Cos",
		"As Sin, 90 degrees ahead",
		Angle,
		EKind::Float,
		Function([](float Degrees) { return std::cos(glm::radians(Degrees)); }));
	Add("Atan2",
		"Atan2",
		"The angle of a direction, in degrees",
		{Pin("Y", EKind::Float), Pin("X", EKind::Float)},
		EKind::Float,
		Function([](float Y, float X) { return glm::degrees(std::atan2(Y, X)); }));
	Add("RandomFloat",
		"Random Float",
		"Any number between two, another one each time",
		{Pin("Min", EKind::Float), Pin("Max", EKind::Float, 1.0f)},
		EKind::Float,
		Function([](float Low, float High) { return FMath::FRandRange(Low, High); }));
	Add("RandomInt",
		"Random Integer",
		"Any whole number from Min to Max, another one each time",
		{Pin("Min", EKind::Int), Pin("Max", EKind::Int, int32{1})},
		EKind::Int,
		Function([](int32 Low, int32 High) { return FMath::RandRange(Low, std::max(Low, High)); }));
	Add("RandomBool",
		"Random Bool",
		"True half of the time",
		{},
		EKind::Bool,
		Function([]() { return FMath::RandBool(); }));

	const std::vector<FBlueprintPin> TwoWhole = {Pin("A", EKind::Int), Pin("B", EKind::Int, int32{1})};
	Add("AddInt",
		"Add (Integer)",
		"A + B",
		TwoWhole,
		EKind::Int,
		Function([](int32 A, int32 B) { return Wrap(int64{A} + B); }));
	Add("SubtractInt",
		"Subtract (Integer)",
		"A - B",
		TwoWhole,
		EKind::Int,
		Function([](int32 A, int32 B) { return Wrap(int64{A} - B); }));
	Add("MultiplyInt",
		"Multiply (Integer)",
		"A x B",
		TwoWhole,
		EKind::Int,
		Function([](int32 A, int32 B) { return Wrap(int64{A} * B); }));
	Add("DivideInt",
		"Divide (Integer)",
		"A / B without what is left over, and 0 if B is 0",
		TwoWhole,
		EKind::Int,
		Function([](int32 A, int32 B) { return B != 0 ? Wrap(int64{A} / B) : 0; }));
	Add("ModuloInt",
		"Modulo (Integer)",
		"What is left over when A is divided by B, and 0 if B is 0",
		TwoWhole,
		EKind::Int,
		Function([](int32 A, int32 B) { return B != 0 ? Wrap(int64{A} % B) : 0; }));

	constexpr const char* Logic = "Logic";
	const auto Compare = [&Types](const char* Name, const char* Title, const char* Tooltip, FValueType Type, FRun Run)
	{
		Types.push_back({Name,
						 Title,
						 Logic,
						 Tooltip,
						 EUse::Pure,
						 {Pin("A", Type), Pin("B", Type)},
						 {Pin("Result", EKind::Bool)},
						 std::move(Run)});
	};
	Compare("Greater", "Greater", "A > B", EKind::Float, Function([](float A, float B) { return A > B; }));
	Compare(
		"GreaterEqual", "Greater or Equal", "A >= B", EKind::Float, Function([](float A, float B) { return A >= B; }));
	Compare("Less", "Less", "A < B", EKind::Float, Function([](float A, float B) { return A < B; }));
	Compare("LessEqual", "Less or Equal", "A <= B", EKind::Float, Function([](float A, float B) { return A <= B; }));
	Compare("Equal",
			"Equal",
			"Whether two numbers are the same, as good as",
			EKind::Float,
			Function([](float A, float B) { return std::abs(A - B) <= 1.0e-4f; }));
	Compare("NotEqual",
			"Not Equal",
			"Whether two numbers differ by more than nothing to speak of",
			EKind::Float,
			Function([](float A, float B) { return std::abs(A - B) > 1.0e-4f; }));
	Compare("EqualInt",
			"Equal (Integer)",
			"Whether two whole numbers are the same",
			EKind::Int,
			Function([](int32 A, int32 B) { return A == B; }));
	Compare("And", "And", "Whether both are true", EKind::Bool, Function([](bool bA, bool bB) { return bA && bB; }));
	Compare("Or",
			"Or",
			"Whether one of them is true, or both",
			EKind::Bool,
			Function([](bool bA, bool bB) { return bA || bB; }));
	Compare("Xor",
			"Xor",
			"Whether one of them is true, but not both",
			EKind::Bool,
			Function([](bool bA, bool bB) { return bA != bB; }));
	Types.push_back({"Not",
					 "Not",
					 Logic,
					 "True if it is false",
					 EUse::Pure,
					 {Pin("Value", EKind::Bool)},
					 {Pin("Result", EKind::Bool)},
					 Function([](bool bValue) { return !bValue; })});
	const auto Select = [&Types](const char* Name, const char* Title, FValueType Type)
	{
		Types.push_back({Name,
						 Title,
						 Logic,
						 "One of two values",
						 EUse::Pure,
						 {Pin("Condition", EKind::Bool), Pin("True", Type), Pin("False", Type)},
						 {Pin("Result", Type)},
						 [](FCall& Call) { Call.Set(0, Call.GetValue(Call.Get<bool>(0) ? 1 : 2)); }});
	};
	Select("SelectFloat", "Select Float", EKind::Float);
	Select("SelectInt", "Select Integer", EKind::Int);
	Select("SelectText", "Select Text", EKind::String);
	Select("SelectVector", "Select Vector", EKind::Vector);
	Select("SelectColor", "Select Color", EKind::Color);
	Select("SelectActor", "Select Actor", EKind::Actor);
}

void AddVectorNodes(FTypes& Types)
{
	constexpr const char* Vectors = "Vectors and Rotation";
	const auto Add = [&Types](const char* Name,
							  const char* Title,
							  const char* Tooltip,
							  std::vector<FBlueprintPin> Inputs,
							  std::vector<FBlueprintPin> Outputs,
							  FRun Run)
	{
		Types.push_back(
			{Name, Title, Vectors, Tooltip, EUse::Pure, std::move(Inputs), std::move(Outputs), std::move(Run)});
	};
	const std::vector<FBlueprintPin> Two = {Pin("A", EKind::Vector), Pin("B", EKind::Vector)};
	const std::vector<FBlueprintPin> VectorResult = {Pin("Result", EKind::Vector)};
	const std::vector<FBlueprintPin> RotatorResult = {Pin("Result", EKind::Rotator)};
	const std::vector<FBlueprintPin> NumberResult = {Pin("Result", EKind::Float)};
	const std::vector<FBlueprintPin> ColorResult = {Pin("Result", EKind::Color)};
	Add("MakeVector",
		"Make Vector",
		"A vector of three numbers: X is right, Y up and -Z forward",
		{Pin("X", EKind::Float), Pin("Y", EKind::Float), Pin("Z", EKind::Float)},
		VectorResult,
		Function([](float X, float Y, float Z) { return FVector(X, Y, Z); }));
	Add("BreakVector",
		"Break Vector",
		"The three numbers of a vector",
		{Pin("Vector", EKind::Vector)},
		{Pin("X", EKind::Float), Pin("Y", EKind::Float), Pin("Z", EKind::Float)},
		[](FCall& Call)
		{
			const FVector Vector = Call.Get<FVector>(0);
			Call.Set(0, Vector.x);
			Call.Set(1, Vector.y);
			Call.Set(2, Vector.z);
		});
	Add("AddVectors", "Add Vectors", "A + B", Two, VectorResult, Function([](FVector A, FVector B) { return A + B; }));
	Add("SubtractVectors",
		"Subtract Vectors",
		"A - B: the way from B to A",
		Two,
		VectorResult,
		Function([](FVector A, FVector B) { return A - B; }));
	Add("ScaleVector",
		"Scale Vector",
		"A vector times a number",
		{Pin("Vector", EKind::Vector), Pin("Scale", EKind::Float, 1.0f)},
		VectorResult,
		Function([](FVector Vector, float Scale) { return Vector * Scale; }));
	Add("MultiplyVectors",
		"Multiply Vectors",
		"Each number of A times that of B",
		Two,
		VectorResult,
		Function([](FVector A, FVector B) { return A * B; }));
	Add("VectorLength",
		"Vector Length",
		"How long it is",
		{Pin("Vector", EKind::Vector)},
		NumberResult,
		Function([](FVector Vector) { return glm::length(Vector); }));
	Add("Distance",
		"Distance",
		"Metres between two places",
		Two,
		NumberResult,
		Function([](FVector A, FVector B) { return glm::distance(A, B); }));
	Add("Normalize",
		"Normalize",
		"The same direction with a length of 1, or 0 if it has none",
		{Pin("Vector", EKind::Vector)},
		VectorResult,
		Function(
			[](FVector Vector)
			{
				const float Length = glm::length(Vector);
				return Length > FMath::SmallNumber ? Vector / Length : FVector(0.0f);
			}));
	Add("Dot",
		"Dot Product",
		"How far B goes along A, if A has a length of 1",
		Two,
		NumberResult,
		Function([](FVector A, FVector B) { return glm::dot(A, B); }));
	Add("Cross",
		"Cross Product",
		"A direction that stands on both",
		Two,
		VectorResult,
		Function([](FVector A, FVector B) { return glm::cross(A, B); }));
	Add("LerpVector",
		"Lerp (Vector)",
		"From A to B as Alpha goes from 0 to 1",
		{Pin("A", EKind::Vector), Pin("B", EKind::Vector), Pin("Alpha", EKind::Float)},
		VectorResult,
		Function([](FVector A, FVector B, float Alpha) { return A + (B - A) * Alpha; }));
	Add("InterpVectorTo",
		"Interp To (Vector)",
		"A step from Current towards Target, the faster the farther it is",
		{Pin("Current", EKind::Vector),
		 Pin("Target", EKind::Vector),
		 Pin("DeltaSeconds", EKind::Float),
		 Pin("Speed", EKind::Float, 5.0f)},
		VectorResult,
		Function([](FVector Current, FVector Goal, float DeltaSeconds, float Speed)
				 { return FMath::VInterpTo(Current, Goal, DeltaSeconds, Speed); }));
	Add("RandomDirection",
		"Random Direction",
		"Any direction, with a length of 1",
		{},
		VectorResult,
		Function([]() { return FMath::VRand(); }));
	Add("MakeRotator",
		"Make Rotator",
		"A rotation of three angles in degrees",
		{Pin("Pitch", EKind::Float, "Positive looks up"),
		 Pin("Yaw", EKind::Float, "Positive turns left"),
		 Pin("Roll", EKind::Float)},
		RotatorResult,
		Function([](float Pitch, float Yaw, float Roll) { return FVector(Pitch, Yaw, Roll); }));
	Add("BreakRotator",
		"Break Rotator",
		"The three angles of a rotation, in degrees",
		{Pin("Rotation", EKind::Rotator)},
		{Pin("Pitch", EKind::Float), Pin("Yaw", EKind::Float), Pin("Roll", EKind::Float)},
		[](FCall& Call)
		{
			const FVector Angles = Call.Get<FVector>(0);
			Call.Set(0, Angles.x);
			Call.Set(1, Angles.y);
			Call.Set(2, Angles.z);
		});
	Add("CombineRotators",
		"Combine Rotators",
		"Turns by A, and then by B",
		{Pin("A", EKind::Rotator), Pin("B", EKind::Rotator)},
		RotatorResult,
		Function([](FVector A, FVector B)
				 { return ToAngles(FRotator(ToRotator(B).Quaternion() * ToRotator(A).Quaternion())); }));
	Add("LerpRotator",
		"Lerp (Rotator)",
		"Turns from A to B, the shorter way, as Alpha goes from 0 to 1",
		{Pin("A", EKind::Rotator), Pin("B", EKind::Rotator), Pin("Alpha", EKind::Float)},
		RotatorResult,
		Function(
			[](FVector A, FVector B, float Alpha)
			{ return ToAngles(FRotator(glm::slerp(ToRotator(A).Quaternion(), ToRotator(B).Quaternion(), Alpha))); }));
	Add("InterpRotatorTo",
		"Interp To (Rotator)",
		"Turns a step from Current towards Target",
		{Pin("Current", EKind::Rotator),
		 Pin("Target", EKind::Rotator),
		 Pin("DeltaSeconds", EKind::Float),
		 Pin("Speed", EKind::Float, 5.0f)},
		RotatorResult,
		Function([](FVector Current, FVector Goal, float DeltaSeconds, float Speed)
				 { return ToAngles(FMath::RInterpTo(ToRotator(Current), ToRotator(Goal), DeltaSeconds, Speed)); }));
	Add("RotateVector",
		"Rotate Vector",
		"A vector turned by a rotation",
		{Pin("Vector", EKind::Vector), Pin("Rotation", EKind::Rotator)},
		VectorResult,
		Function([](FVector Vector, FVector Angles) { return ToRotator(Angles).Quaternion() * Vector; }));
	Add("ForwardVector",
		"Forward Vector",
		"Where something with a rotation looks",
		{Pin("Rotation", EKind::Rotator)},
		VectorResult,
		Function([](FVector Angles) { return ToRotator(Angles).Vector(); }));
	Add("LookAt",
		"Look at Rotation",
		"The rotation that looks from one place to another",
		{Pin("Start", EKind::Vector), Pin("Target", EKind::Vector)},
		RotatorResult,
		Function(
			[](FVector Start, FVector Goal)
			{
				const FVector Way = Goal - Start;
				const float Length = glm::length(Way);
				if (Length <= FMath::SmallNumber)
				{
					return FVector(0.0f);
				}
				const float Pitch = glm::degrees(std::asin(std::clamp(Way.y / Length, -1.0f, 1.0f)));
				return FVector(Pitch, glm::degrees(std::atan2(-Way.x, -Way.z)), 0.0f);
			}));
	Add("MakeVector2D",
		"Make Vector2D",
		"Two numbers, such as the place of a widget",
		{Pin("X", EKind::Float), Pin("Y", EKind::Float)},
		{Pin("Result", EKind::Vector2D)},
		Function([](float X, float Y) { return FVector2D(X, Y); }));
	Add("BreakVector2D",
		"Break Vector2D",
		"The two numbers",
		{Pin("Vector", EKind::Vector2D)},
		{Pin("X", EKind::Float), Pin("Y", EKind::Float)},
		[](FCall& Call)
		{
			const FVector2D Vector = Call.Get<FVector2D>(0);
			Call.Set(0, Vector.x);
			Call.Set(1, Vector.y);
		});
	Add("MakeColor",
		"Make Color",
		"A colour of its parts, each from 0 to 1",
		{Pin("R", EKind::Float, 1.0f),
		 Pin("G", EKind::Float, 1.0f),
		 Pin("B", EKind::Float, 1.0f),
		 Pin("A", EKind::Float, 1.0f)},
		ColorResult,
		Function([](float R, float G, float B, float A) { return FVector4(R, G, B, A); }));
	Add("LerpColor",
		"Lerp (Color)",
		"From A to B as Alpha goes from 0 to 1",
		{Pin("A", EKind::Color), Pin("B", EKind::Color), Pin("Alpha", EKind::Float)},
		ColorResult,
		Function([](FVector4 A, FVector4 B, float Alpha) { return A + (B - A) * Alpha; }));
}

void AddTextNodes(FTypes& Types)
{
	constexpr const char* Text = "Text";
	const auto Add = [&Types](const char* Name,
							  const char* Title,
							  const char* Tooltip,
							  std::vector<FBlueprintPin> Inputs,
							  FValueType Result,
							  FRun Run)
	{
		Types.push_back(
			{Name, Title, Text, Tooltip, EUse::Pure, std::move(Inputs), {Pin("Result", Result)}, std::move(Run)});
	};
	Add("Append",
		"Append",
		"One text after the other",
		{Pin("A", EKind::String), Pin("B", EKind::String)},
		EKind::String,
		Function([](std::string A, std::string B) { return A + B; }));
	Add("FormatText",
		"Format Text",
		"A text with others in the places of {A}, {B} and {C}, such as \"{A} of {B} coins\"",
		{Pin("Text", EKind::String, std::string("{A}")),
		 Pin("A", EKind::String),
		 Pin("B", EKind::String),
		 Pin("C", EKind::String)},
		EKind::String,
		Function([](std::string Whole, std::string A, std::string B, std::string C)
				 { return FillIn(Whole, {A, B, C}); }));
	Add("NumberToText",
		"Number to Text",
		"A number with so many digits behind the point",
		{Pin("Number", EKind::Float), Pin("Decimals", EKind::Int)},
		EKind::String,
		Function([](float Number, int32 Decimals) { return FormatDecimals(Number, Decimals); }));
	Add("EqualText",
		"Equal (Text)",
		"Whether two texts are the same",
		{Pin("A", EKind::String), Pin("B", EKind::String)},
		EKind::Bool,
		Function([](std::string A, std::string B) { return A == B; }));
	Add("TextContains",
		"Contains",
		"Whether a text has another in it",
		{Pin("Text", EKind::String), Pin("Part", EKind::String)},
		EKind::Bool,
		Function([](std::string Whole, std::string Part) { return Whole.find(Part) != std::string::npos; }));
	Add("TextLength",
		"Length (Text)",
		"How many letters a text has",
		{Pin("Text", EKind::String)},
		EKind::Int,
		Function(
			[](std::string Whole)
			{
				// Of the bytes of a letter with an accent, all but the first begin with the bits 10.
				return static_cast<int32>(
					std::count_if(Whole.begin(),
								  Whole.end(),
								  [](char Byte) { return (static_cast<unsigned char>(Byte) & 0xc0u) != 0x80u; }));
			}));
	Add("ToUpper",
		"To Upper",
		"In capital letters",
		{Pin("Text", EKind::String)},
		EKind::String,
		Function([](std::string Whole) { return ChangeLetters<std::toupper>(std::move(Whole)); }));
	Add("ToLower",
		"To Lower",
		"In small letters",
		{Pin("Text", EKind::String)},
		EKind::String,
		Function([](std::string Whole) { return ChangeLetters<std::tolower>(std::move(Whole)); }));
}

/** "GetActorLocation" as "Get Actor Location". */
std::string SplitWords(const std::string& Name)
{
	std::string Text;
	for (size_t Index = 0; Index < Name.size(); ++Index)
	{
		const auto IsUpper = [&Name](size_t Place)
		{ return Place < Name.size() && std::isupper(static_cast<unsigned char>(Name[Place])) != 0; };
		const auto IsLower = [&Name](size_t Place)
		{ return Place < Name.size() && std::islower(static_cast<unsigned char>(Name[Place])) != 0; };
		if (Index > 0 && IsUpper(Index) && (IsLower(Index - 1) || IsLower(Index + 1)))
		{
			Text += ' ';
		}
		Text += Name[Index];
	}
	return Text;
}

const FBlueprintPin* FindPin(const std::vector<FBlueprintPin>& Pins, std::string_view Name)
{
	const auto Found =
		std::find_if(Pins.begin(), Pins.end(), [Name](const FBlueprintPin& Each) { return Each.Name == Name; });
	return Found != Pins.end() ? &*Found : nullptr;
}

/** The class that a node names, which the Blueprint is when it is empty or its own name. Null with the reason. */
const UClass* FindOwner(const FBlueprint& Blueprint,
						std::string_view ClassName,
						const FBlueprintContext& Context,
						bool& bOutOwn,
						std::string& OutError)
{
	bOutOwn = ClassName.empty() || ClassName == Context.ClassName;
	const std::string_view Name = bOutOwn ? std::string_view(Blueprint.Parent) : ClassName;
	const UClass* const Class = Context.Classes != nullptr ? Context.Classes->Find(Name) : nullptr;
	if (Class == nullptr)
	{
		OutError = "there is no class called " + std::string(Name);
	}
	return Class;
}
} // namespace

const FBlueprintPin* FBlueprintPins::FindInput(std::string_view Name) const
{
	return FindPin(Inputs, Name);
}

const FBlueprintPin* FBlueprintPins::FindOutput(std::string_view Name) const
{
	return FindPin(Outputs, Name);
}

const FBlueprintSettingType* FBlueprintNodeType::FindSetting(std::string_view SettingName) const
{
	const auto Found =
		std::find_if(Settings.begin(),
					 Settings.end(),
					 [SettingName](const FBlueprintSettingType& Each) { return Each.Name == SettingName; });
	return Found != Settings.end() ? &*Found : nullptr;
}

const std::vector<FBlueprintNodeType>& GetBlueprintNodeTypes()
{
	static const FTypes All = []
	{
		FTypes Types;
		AddEventNodes(Types);
		AddInputNodes(Types);
		AddFlowNodes(Types);
		AddVariableNodes(Types);
		AddActorNodes(Types);
		AddGameNodes(Types);
		AddNumberNodes(Types);
		AddVectorNodes(Types);
		AddTextNodes(Types);
		return Types;
	}();
	return All;
}

const FBlueprintNodeType* FindBlueprintNodeType(std::string_view Name)
{
	const std::vector<FBlueprintNodeType>& Types = GetBlueprintNodeTypes();
	const auto Found =
		std::find_if(Types.begin(), Types.end(), [Name](const FBlueprintNodeType& Type) { return Type.Name == Name; });
	return Found != Types.end() ? &*Found : nullptr;
}

FBlueprintPins
GetBlueprintPins(const FBlueprint& Blueprint, const FBlueprintNode& Node, const FBlueprintContext& Context)
{
	FBlueprintPins Pins;
	const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type);
	if (Type == nullptr)
	{
		Pins.Problem = "there is no kind of node called " + Node.Type;
		return Pins;
	}
	Pins.Inputs = Type->Inputs;
	Pins.Outputs = Type->Outputs;
	if (Type->AddPins != nullptr)
	{
		Type->AddPins({Blueprint, Node, Context}, Pins);
	}
	const bool bHasExit = std::any_of(Type->Outputs.begin(),
									  Type->Outputs.end(),
									  [](const FBlueprintPin& Each) { return Each.Type.Kind == EKind::Exec; });
	if (Type->Use == EUse::Action)
	{
		AddEntryAndExit(Pins);
	}
	else if (Type->Use == EUse::Event && !bHasExit)
	{
		Pins.Outputs.insert(Pins.Outputs.begin(), Exit(BlueprintExitName));
	}
	return Pins;
}

std::string GetBlueprintSetting(const FBlueprintNode& Node, std::string_view Name)
{
	if (const std::string& Own = Node.GetSetting(Name); !Own.empty())
	{
		return Own;
	}
	const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type);
	const FBlueprintSettingType* const Setting = Type != nullptr ? Type->FindSetting(Name) : nullptr;
	return Setting != nullptr ? Setting->Default : std::string();
}

std::string GetBlueprintNodeTitle(const FBlueprintNode& Node)
{
	const FBlueprintNodeType* const Type = FindBlueprintNodeType(Node.Type);
	if (Type == nullptr)
	{
		return Node.Type;
	}
	std::string Title;
	std::string_view Rest = Type->Title;
	while (!Rest.empty())
	{
		const size_t End = Rest.front() == '{' ? Rest.find('}') : std::string_view::npos;
		if (End == std::string_view::npos)
		{
			Title += Rest.front();
			Rest.remove_prefix(1);
			continue;
		}
		const std::string_view Name = Rest.substr(1, End - 1);
		const std::string Value = GetBlueprintSetting(Node, Name);
		Title += Name == "Function" || Name == "Property" ? SplitWords(Value) : Value;
		Rest.remove_prefix(End + 1);
	}
	return Title;
}

std::optional<FBlueprintVariableInfo> FindBlueprintVariable(const FBlueprint& Blueprint,
															std::string_view ClassName,
															std::string_view Name,
															const FBlueprintContext& Context,
															std::string& OutError)
{
	bool bOwn = false;
	const UClass* const Class = FindOwner(Blueprint, ClassName, Context, bOwn, OutError);
	if (const FBlueprintVariable* const Variable = bOwn ? Blueprint.FindVariable(Name) : nullptr)
	{
		OutError.clear();
		return FBlueprintVariableInfo{Variable->Type, true, nullptr};
	}
	if (Class == nullptr)
	{
		return std::nullopt;
	}
	const FClassProperty* const Property = Class->FindProperty(Name);
	if (Property == nullptr || !Property->CanBlueprintsRead())
	{
		OutError = Name.empty()
					   ? "it needs a Variable"
					   : (bOwn ? "there is no variable called " : Class->GetName() + " has no variable called ") +
							 std::string(Name);
		return std::nullopt;
	}
	return FBlueprintVariableInfo{Property->Type, Property->CanBlueprintsWrite(), Property};
}

std::optional<FBlueprintFunctionInfo> FindBlueprintFunction(const FBlueprint& Blueprint,
															std::string_view ClassName,
															std::string_view Name,
															const FBlueprintContext& Context,
															std::string& OutError)
{
	bool bOwn = false;
	const UClass* const Class = FindOwner(Blueprint, ClassName, Context, bOwn, OutError);
	FBlueprintFunctionInfo Info;
	if (const FBlueprintNode* const Event = bOwn ? Blueprint.FindCustomEvent(Name) : nullptr)
	{
		OutError.clear();
		for (const FBlueprintParameter& Parameter : Event->Parameters)
		{
			Info.Parameters.push_back({Parameter.Name, Parameter.Type, MakeDefaultValue(Parameter.Type)});
		}
		return Info;
	}
	if (Class == nullptr)
	{
		return std::nullopt;
	}
	const FClassFunction* const Function = Class->FindFunction(Name);
	if (Function == nullptr || !Function->HasFlag(EClassFunctionFlags::Callable))
	{
		OutError = Name.empty() ? "it needs a Function"
								: (bOwn ? "there is no event or function called "
										: Class->GetName() + " has no function for Blueprints called ") +
									  std::string(Name);
		return std::nullopt;
	}
	Info.Parameters = Function->Parameters;
	Info.Result = Function->Result;
	Info.bPure = Function->HasFlag(EClassFunctionFlags::Pure);
	Info.Function = Function;
	return Info;
}

std::optional<std::vector<FBlueprintParameter>>
FindParentEvent(const FBlueprint& Blueprint, std::string_view Name, const FBlueprintContext& Context)
{
	std::vector<FBlueprintParameter> Parameters;
	if (const FBlueprintNodeType* const Type = FindBlueprintNodeType(Name);
		Type != nullptr && Type->Use == EUse::Event && !Type->bEachFrame && Type->AddPins == nullptr)
	{
		for (const FBlueprintPin& Output : Type->Outputs)
		{
			Parameters.push_back({Output.Name, Output.Type});
		}
		return Parameters;
	}
	const UClass* const Parent = Context.Classes != nullptr ? Context.Classes->Find(Blueprint.Parent) : nullptr;
	const FClassFunction* const Event = Parent != nullptr ? Parent->FindFunction(Name) : nullptr;
	if (Event == nullptr ||
		!(Event->HasFlag(EClassFunctionFlags::Blueprint) || Event->HasFlag(EClassFunctionFlags::Event)))
	{
		return std::nullopt;
	}
	for (const FFunctionParameter& Parameter : Event->Parameters)
	{
		Parameters.push_back({Parameter.Name, Parameter.Type});
	}
	return Parameters;
}

bool IsOnlyOneInGame(const UClass& Class)
{
	return Class.IsChildOf(UGameInstance::StaticClass());
}
