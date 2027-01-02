#include "../LogCapture.h"
#include "BlueprintFixture.h"
#include "Gameplay/BlueprintNodes.h"

#include <doctest/doctest.h>

#include <cmath>
#include <set>
#include <string>
#include <vector>

namespace
{
/** Whether two values are the same but for what rounding does to numbers. */
bool IsNear(const FDynamicValue& Actual, const FDynamicValue& Expected)
{
	const auto Near = [](float A, float B) { return std::abs(A - B) < 1.0e-3f; };
	if (Actual.index() != Expected.index())
	{
		return false;
	}
	if (const float* const Number = std::get_if<float>(&Actual))
	{
		return Near(*Number, std::get<float>(Expected));
	}
	if (const FVector* const Vector = std::get_if<FVector>(&Actual))
	{
		return glm::distance(*Vector, std::get<FVector>(Expected)) < 1.0e-3f;
	}
	if (const FVector4* const Color = std::get_if<FVector4>(&Actual))
	{
		return glm::distance(*Color, std::get<FVector4>(Expected)) < 1.0e-3f;
	}
	return Actual == Expected;
}

struct FPureCase
{
	const char* Node;
	/** "{...}" */
	const char* Values;
	FDynamicValue Expected;
	/** Another output than the first. */
	const char* Output = "";
};

/** Runs what follows BeginPlay, node 1, and gives the actor. */
FEntity Play(FBlueprintFixture& Fixture, const std::string& Variables, const std::string& Nodes)
{
	Fixture.AddGraph("Graph", Variables, Nodes);
	const FEntity Entity = Fixture.AddActor("Graph", "Graph");
	Fixture.Start();
	Fixture.Tick();
	return Entity;
}
} // namespace

TEST_CASE("Every kind of node says what it is, in a way that the editor and agents can show")
{
	std::set<std::string> Names;
	for (const FBlueprintNodeType& Type : GetBlueprintNodeTypes())
	{
		INFO(Type.Name);
		CHECK(Names.insert(Type.Name).second);
		CHECK(FindBlueprintNodeType(Type.Name) == &Type);
		CHECK(std::string(Type.Title) != "");
		CHECK(std::string(Type.Category) != "");
		CHECK(std::string(Type.Tooltip) != "");
		// What has nothing to run is an event, or is run by what its settings name.
		CHECK((Type.Run || Type.Use == EBlueprintNodeUse::Event));
		std::set<std::string> Pins;
		for (const FBlueprintPin& Pin : Type.Inputs)
		{
			CHECK(Pins.insert(Pin.Name).second);
			CHECK((Pin.Type.bList || Pin.Type.Kind == EValueKind::Exec ||
				   Pin.Default.index() == MakeDefaultValue(Pin.Type).index()));
		}
		Pins.clear();
		for (const FBlueprintPin& Pin : Type.Outputs)
		{
			CHECK(Pins.insert(Pin.Name).second);
		}
		for (const FBlueprintSettingType& Setting : Type.Settings)
		{
			CHECK(std::string(Setting.Tooltip) != "");
			CHECK(Type.FindSetting(Setting.Name) == &Setting);
			CHECK((Setting.Type != EBlueprintSetting::Choice || std::string(Setting.Choices) != ""));
		}
	}
	CHECK(FindBlueprintNodeType("Nothing") == nullptr);
}

TEST_CASE("Nodes that only give something give what they say")
{
	const std::vector<FPureCase> Cases = {
		{"Add", R"({ "A": 2, "B": 0.5 })", 2.5f},
		{"Subtract", R"({ "A": 2, "B": 0.5 })", 1.5f},
		{"Multiply", R"({ "A": 2, "B": 0.5 })", 1.0f},
		{"Divide", R"({ "A": 2, "B": 0.5 })", 4.0f},
		{"Divide", R"({ "A": 2, "B": 0 })", 0.0f},
		{"Modulo", R"({ "A": 5.5, "B": 2 })", 1.5f},
		{"Modulo", R"({ "A": 5.5, "B": 0 })", 0.0f},
		{"Power", R"({ "Base": 2, "Exponent": 3 })", 8.0f},
		{"Min", R"({ "A": 2, "B": 0.5 })", 0.5f},
		{"Max", R"({ "A": 2, "B": 0.5 })", 2.0f},
		{"Clamp", R"({ "Value": 5, "Min": 0, "Max": 3 })", 3.0f},
		{"Lerp", R"({ "A": 1, "B": 3, "Alpha": 0.25 })", 1.5f},
		{"MapRange", R"({ "Value": 5, "FromMin": 0, "FromMax": 10, "ToMin": 100, "ToMax": 200 })", 150.0f},
		{"InterpTo", R"({ "Current": 1, "Target": 1, "DeltaSeconds": 1, "Speed": 2 })", 1.0f},
		{"Abs", R"({ "Value": -2 })", 2.0f},
		{"Negate", R"({ "Value": -2 })", 2.0f},
		{"Sign", R"({ "Value": -2 })", -1.0f},
		{"Sqrt", R"({ "Value": 9 })", 3.0f},
		{"Sqrt", R"({ "Value": -9 })", 0.0f},
		{"Floor", R"({ "Value": -1.5 })", -2.0f},
		{"Ceil", R"({ "Value": -1.5 })", -1.0f},
		{"Round", R"({ "Value": 1.6 })", 2.0f},
		{"Sin", R"({ "Degrees": 90 })", 1.0f},
		{"Cos", R"({ "Degrees": 180 })", -1.0f},
		{"Atan2", R"({ "Y": 1, "X": 0 })", 90.0f},
		{"RandomFloat", R"({ "Min": 3, "Max": 3 })", 3.0f},
		{"RandomInt", R"({ "Min": 4, "Max": 4 })", 4},
		{"AddInt", R"({ "A": 2147483647, "B": 1 })", -2147483647 - 1},
		{"SubtractInt", R"({ "A": 7, "B": 9 })", -2},
		{"MultiplyInt", R"({ "A": 7, "B": 9 })", 63},
		{"DivideInt", R"({ "A": 7, "B": 2 })", 3},
		{"DivideInt", R"({ "A": 7, "B": 0 })", 0},
		{"DivideInt", R"({ "A": -2147483648, "B": -1 })", -2147483647 - 1},
		{"ModuloInt", R"({ "A": 7, "B": 4 })", 3},
		{"ModuloInt", R"({ "A": 7, "B": 0 })", 0},
		{"Greater", R"({ "A": 2, "B": 1 })", true},
		{"GreaterEqual", R"({ "A": 1, "B": 1 })", true},
		{"Less", R"({ "A": 2, "B": 1 })", false},
		{"LessEqual", R"({ "A": 1, "B": 1 })", true},
		{"Equal", R"({ "A": 1, "B": 1 })", true},
		{"NotEqual", R"({ "A": 1, "B": 1 })", false},
		{"EqualInt", R"({ "A": 3, "B": 3 })", true},
		{"And", R"({ "A": true, "B": false })", false},
		{"Or", R"({ "A": true, "B": false })", true},
		{"Xor", R"({ "A": true, "B": true })", false},
		{"Not", R"({ "Value": false })", true},
		{"SelectFloat", R"({ "Condition": true, "True": 1, "False": 2 })", 1.0f},
		{"SelectInt", R"({ "Condition": false, "True": 1, "False": 2 })", 2},
		{"SelectText", R"({ "Condition": false, "True": "a", "False": "b" })", std::string("b")},
		{"SelectVector", R"({ "Condition": true, "True": [1, 2, 3] })", FVector(1.0f, 2.0f, 3.0f)},
		{"SelectColor", R"({ "Condition": true, "True": [1, 0.5, 0, 1] })", FVector4(1.0f, 0.5f, 0.0f, 1.0f)},
		{"MakeVector", R"({ "X": 1, "Y": 2, "Z": 3 })", FVector(1.0f, 2.0f, 3.0f)},
		{"BreakVector", R"({ "Vector": [1, 2, 3] })", 3.0f, "Z"},
		{"AddVectors", R"({ "A": [1, 2, 3], "B": [1, 1, 1] })", FVector(2.0f, 3.0f, 4.0f)},
		{"SubtractVectors", R"({ "A": [1, 2, 3], "B": [1, 1, 1] })", FVector(0.0f, 1.0f, 2.0f)},
		{"ScaleVector", R"({ "Vector": [1, 2, 3], "Scale": 2 })", FVector(2.0f, 4.0f, 6.0f)},
		{"MultiplyVectors", R"({ "A": [1, 2, 3], "B": [2, 2, 0] })", FVector(2.0f, 4.0f, 0.0f)},
		{"VectorLength", R"({ "Vector": [3, 0, 4] })", 5.0f},
		{"Distance", R"({ "A": [1, 0, 0], "B": [4, 0, 4] })", 5.0f},
		{"Normalize", R"({ "Vector": [0, 5, 0] })", FVector(0.0f, 1.0f, 0.0f)},
		{"Normalize", R"({ "Vector": [0, 0, 0] })", FVector(0.0f)},
		{"Dot", R"({ "A": [1, 2, 3], "B": [1, 1, 1] })", 6.0f},
		{"Cross", R"({ "A": [1, 0, 0], "B": [0, 1, 0] })", FVector(0.0f, 0.0f, 1.0f)},
		{"LerpVector", R"({ "A": [0, 0, 0], "B": [2, 4, 6], "Alpha": 0.5 })", FVector(1.0f, 2.0f, 3.0f)},
		{"MakeRotator", R"({ "Pitch": 1, "Yaw": 2, "Roll": 3 })", FVector(1.0f, 2.0f, 3.0f)},
		{"BreakRotator", R"({ "Rotation": [1, 2, 3] })", 2.0f, "Yaw"},
		{"CombineRotators", R"({ "A": [0, 30, 0], "B": [0, 40, 0] })", FVector(0.0f, 70.0f, 0.0f)},
		{"LerpRotator", R"({ "A": [0, 170, 0], "B": [0, -170, 0], "Alpha": 0.25 })", FVector(0.0f, 175.0f, 0.0f)},
		{"RotateVector", R"({ "Vector": [0, 0, -1], "Rotation": [0, 90, 0] })", FVector(-1.0f, 0.0f, 0.0f)},
		{"ForwardVector", R"({ "Rotation": [0, 0, 0] })", FVector(0.0f, 0.0f, -1.0f)},
		{"LookAt", R"({ "Start": [0, 0, 0], "Target": [-5, 0, 0] })", FVector(0.0f, 90.0f, 0.0f)},
		{"MakeVector2D", R"({ "X": 1, "Y": 2 })", FVector2D(1.0f, 2.0f)},
		{"BreakVector2D", R"({ "Vector": [1, 2] })", 2.0f, "Y"},
		{"MakeColor", R"({ "R": 1, "G": 0.5, "B": 0, "A": 1 })", FVector4(1.0f, 0.5f, 0.0f, 1.0f)},
		{"LerpColor", R"({ "A": [0, 0, 0, 0], "B": [1, 1, 1, 1], "Alpha": 0.5 })", FVector4(0.5f)},
		{"Append", R"({ "A": "Poly", "B": "gon" })", std::string("Polygon")},
		{"FormatText", R"({ "Text": "{A} of {B}, {D} {", "A": "3", "B": "10" })", std::string("3 of 10, {D} {")},
		{"NumberToText", R"({ "Number": 1.25, "Decimals": 1 })", std::string("1.2")},
		{"EqualText", R"({ "A": "a", "B": "A" })", false},
		{"TextContains", R"({ "Text": "Polygon", "Part": "gon" })", true},
		{"TextLength", R"({ "Text": "four" })", 4},
		{"ToUpper", R"({ "Text": "ä ab1" })", std::string("ä AB1")},
		{"ToLower", R"({ "Text": "AB1" })", std::string("ab1")},
	};
	for (const FPureCase& Case : Cases)
	{
		INFO(Case.Node << " " << Case.Values);
		const FBlueprintNodeType* const Type = FindBlueprintNodeType(Case.Node);
		REQUIRE(Type != nullptr);
		const std::string Output = *Case.Output != '\0' ? Case.Output : Type->Outputs.front().Name;
		FBlueprintPins Pins;
		Pins.Outputs = Type->Outputs;
		const std::string ValueType = LexToString(Pins.FindOutput(Output)->Type);
		FBlueprintFixture Fixture;
		const FEntity Entity =
			Play(Fixture,
				 R"([{ "Name": "Given", "Type": ")" + ValueType + R"(" }])",
				 R"([{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
										{ "Id": 2, "Type": "SetVariable", "Variable": "Given", "Inputs": { "Value": "3.)" +
					 Output + R"(" } }, { "Id": 3, "Type": ")" + Case.Node + R"(", "Values": )" + Case.Values + " }]");
		const FDynamicValue Given = Fixture.GetValue(Entity, "Given");
		CHECK(IsNear(Given, Case.Expected));
	}
}

TEST_CASE("Numbers and texts are made of each other where a node needs the other")
{
	FBlueprintFixture Fixture;
	const FEntity Entity = Play(Fixture,
								R"([{ "Name": "Text", "Type": "String" }, { "Name": "Count", "Type": "Int" },
									{ "Name": "Place", "Type": "String" }])",
								R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "SetVariable", "Variable": "Text", "Inputs": { "Value": "5" }, "Then": "3" },
		{ "Id": 3, "Type": "SetVariable", "Variable": "Count", "Inputs": { "Value": "6" }, "Then": "4" },
		{ "Id": 4, "Type": "SetVariable", "Variable": "Place", "Inputs": { "Value": "7" } },
		{ "Id": 5, "Type": "Add", "Values": { "A": 1, "B": 0.5 } },
		{ "Id": 6, "Type": "Divide", "Values": { "A": 7, "B": 2 } },
		{ "Id": 7, "Type": "MakeVector", "Values": { "X": 1, "Y": 2.5 } }])");
	CHECK(Fixture.Get<std::string>(Entity, "Text") == "1.5");
	CHECK(Fixture.Get<int32>(Entity, "Count") == 3);
	CHECK(Fixture.Get<std::string>(Entity, "Place") == "1, 2.5, 0");
}

TEST_CASE("A graph goes one way or the other, and one after the other")
{
	FBlueprintFixture Fixture;
	const FEntity Entity =
		Play(Fixture,
			 R"([{ "Name": "Order", "Type": "String" }, { "Name": "Open", "Type": "Bool", "Default": true }])",
			 R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "Sequence", "Then": { "First": "3", "Third": "4" } },
		{ "Id": 3, "Type": "Branch", "Inputs": { "Condition": "9" }, "Then": { "True": "5", "False": "6" } },
		{ "Id": 4, "Type": "Branch", "Then": { "True": "5", "False": "6" } },
		{ "Id": 5, "Type": "SetVariable", "Variable": "Order", "Inputs": { "Value": "7" } },
		{ "Id": 6, "Type": "SetVariable", "Variable": "Order", "Inputs": { "Value": "8" } },
		{ "Id": 7, "Type": "Append", "Inputs": { "A": "10" }, "Values": { "B": "yes " } },
		{ "Id": 8, "Type": "Append", "Inputs": { "A": "10" }, "Values": { "B": "no " } },
		{ "Id": 9, "Type": "GetVariable", "Variable": "Open" },
		{ "Id": 10, "Type": "GetVariable", "Variable": "Order" }])");
	CHECK(Fixture.Get<std::string>(Entity, "Order") == "yes no ");
}

TEST_CASE("Loops count, and go on afterwards")
{
	FBlueprintFixture Fixture;
	const FEntity Entity = Play(Fixture,
								R"([{ "Name": "Sum", "Type": "Int" }, { "Name": "Left", "Type": "Int", "Default": 3 },
									{ "Name": "Ends", "Type": "Int" }])",
								R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "ForLoop", "Values": { "First": 1, "Last": 4 }, "Then": { "Body": "3", "Completed": "6" } },
		{ "Id": 3, "Type": "SetVariable", "Variable": "Sum", "Inputs": { "Value": "4" } },
		{ "Id": 4, "Type": "AddInt", "Inputs": { "A": "5", "B": "2.Index" } },
		{ "Id": 5, "Type": "GetVariable", "Variable": "Sum" },
		{ "Id": 6, "Type": "WhileLoop", "Inputs": { "Condition": "7" }, "Then": { "Body": "9", "Completed": "11" } },
		{ "Id": 7, "Type": "Greater", "Inputs": { "A": "8" } },
		{ "Id": 8, "Type": "GetVariable", "Variable": "Left" },
		{ "Id": 9, "Type": "SetVariable", "Variable": "Left", "Inputs": { "Value": "10" } },
		{ "Id": 10, "Type": "SubtractInt", "Inputs": { "A": "8" }, "Values": { "B": 1 } },
		{ "Id": 11, "Type": "ForLoop", "Values": { "First": 5, "Last": 4 }, "Then": { "Body": "9", "Completed": "12" } },
		{ "Id": 12, "Type": "SetVariable", "Variable": "Ends", "Values": { "Value": 1 } }])");
	CHECK(Fixture.Get<int32>(Entity, "Sum") == 10);
	CHECK(Fixture.Get<int32>(Entity, "Left") == 0);
	CHECK(Fixture.Get<int32>(Entity, "Ends") == 1);
}

TEST_CASE("Lists are made, changed and looked through")
{
	FBlueprintFixture Fixture;
	const FEntity Entity = Play(Fixture,
								R"([{ "Name": "Names", "Type": "String[]", "Default": ["a", "b", "c", "b"] },
									{ "Name": "Joined", "Type": "String" }, { "Name": "Length", "Type": "Int" },
									{ "Name": "Place", "Type": "Int" }, { "Name": "Missing", "Type": "Bool", "Default": true },
									{ "Name": "Beyond", "Type": "String", "Default": "x" }])",
								R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "ListAdd", "Variable": "Names", "Values": { "Item": "d" }, "Then": "3" },
		{ "Id": 3, "Type": "ListRemove", "Variable": "Names", "Values": { "Item": "b" }, "Then": "4" },
		{ "Id": 4, "Type": "ListSet", "Variable": "Names", "Values": { "Index": 0, "Item": "A" }, "Then": "5" },
		{ "Id": 5, "Type": "ListRemoveAt", "Variable": "Names", "Values": { "Index": 9 }, "Then": "6" },
		{ "Id": 6, "Type": "ForEachInList", "Variable": "Names", "Then": { "Body": "7", "Completed": "10" } },
		{ "Id": 7, "Type": "SetVariable", "Variable": "Joined", "Inputs": { "Value": "8" } },
		{ "Id": 8, "Type": "Append", "Inputs": { "A": "9", "B": "6.Item" } },
		{ "Id": 9, "Type": "GetVariable", "Variable": "Joined" },
		{ "Id": 10, "Type": "SetVariable", "Variable": "Length", "Inputs": { "Value": "11" }, "Then": "12" },
		{ "Id": 11, "Type": "ListLength", "Variable": "Names" },
		{ "Id": 12, "Type": "SetVariable", "Variable": "Place", "Inputs": { "Value": "13" }, "Then": "14" },
		{ "Id": 13, "Type": "ListFind", "Variable": "Names", "Values": { "Item": "d" } },
		{ "Id": 14, "Type": "SetVariable", "Variable": "Missing", "Inputs": { "Value": "15" }, "Then": "16" },
		{ "Id": 15, "Type": "ListContains", "Variable": "Names", "Values": { "Item": "z" } },
		{ "Id": 16, "Type": "SetVariable", "Variable": "Beyond", "Inputs": { "Value": "17" } },
		{ "Id": 17, "Type": "ListGet", "Variable": "Names", "Values": { "Index": 9 } }])");
	// Both b went.
	CHECK(Fixture.Get<std::string>(Entity, "Joined") == "Acd");
	CHECK(Fixture.Get<int32>(Entity, "Length") == 3);
	CHECK(Fixture.Get<int32>(Entity, "Place") == 2);
	CHECK_FALSE(Fixture.Get<bool>(Entity, "Missing"));
	CHECK(Fixture.Get<std::string>(Entity, "Beyond").empty());
}

TEST_CASE("Delays, timers and what takes time go on with the game, and wait while it is paused")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph(
		"Graph",
		R"([{ "Name": "Late", "Type": "Bool" }, { "Name": "Rings", "Type": "Int" }, { "Name": "Alpha", "Type": "Float" },
						 { "Name": "Arrived", "Type": "Bool" }])",
		R"([
		{ "Id": 1, "Type": "BeginPlay", "Then": "2" },
		{ "Id": 2, "Type": "Sequence", "Then": { "First": "3", "Second": "5", "Third": "9.Play" } },
		{ "Id": 3, "Type": "Delay", "Values": { "Seconds": 0.25 }, "Then": "4" },
		{ "Id": 4, "Type": "SetVariable", "Variable": "Late", "Values": { "Value": true } },
		{ "Id": 5, "Type": "SetTimer", "Event": "Ring", "Values": { "Seconds": 0.2, "Loop": true } },
		{ "Id": 6, "Type": "CustomEvent", "Name": "Ring", "Then": "7" },
		{ "Id": 7, "Type": "SetVariable", "Variable": "Rings", "Inputs": { "Value": "8" } },
		{ "Id": 8, "Type": "AddInt", "Inputs": { "A": "12" }, "Values": { "B": 1 } },
		{ "Id": 9, "Type": "PlayOverTime", "Values": { "Seconds": 1, "Smooth": false },
			"Then": { "Update": "10", "Finished": "11" } },
		{ "Id": 10, "Type": "SetVariable", "Variable": "Alpha", "Inputs": { "Value": "9.Alpha" } },
		{ "Id": 11, "Type": "SetVariable", "Variable": "Arrived", "Values": { "Value": true } },
		{ "Id": 12, "Type": "GetVariable", "Variable": "Rings" }])");
	const FEntity Entity = Fixture.AddActor("Graph", "Graph");
	Fixture.Start();
	Fixture.Tick(0.1);
	CHECK_FALSE(Fixture.Get<bool>(Entity, "Late"));
	for (int32 Frame = 0; Frame < 10; ++Frame)
	{
		Fixture.TickPaused(0.1);
	}
	CHECK_FALSE(Fixture.Get<bool>(Entity, "Late"));
	CHECK(Fixture.Get<int32>(Entity, "Rings") == 0);
	const float Before = Fixture.Get<float>(Entity, "Alpha");
	for (int32 Frame = 0; Frame < 4; ++Frame)
	{
		Fixture.Tick(0.1);
	}
	CHECK(Fixture.Get<bool>(Entity, "Late"));
	CHECK(Fixture.Get<int32>(Entity, "Rings") == 2);
	CHECK(Fixture.Get<float>(Entity, "Alpha") == doctest::Approx(Before + 0.4f));
	CHECK_FALSE(Fixture.Get<bool>(Entity, "Arrived"));
	Fixture.Tick(1.0);
	CHECK(Fixture.Get<bool>(Entity, "Arrived"));
	CHECK(Fixture.Get<float>(Entity, "Alpha") == 1.0f);
}

TEST_CASE("A node remembers whether it let something through, and which way it went last")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph("Graph",
					 R"([{ "Name": "Log", "Type": "String" }])",
					 R"([
		{ "Id": 1, "Type": "CustomEvent", "Name": "Knock", "Then": "2" },
		{ "Id": 2, "Type": "Sequence", "Then": { "First": "3", "Second": "4", "Third": "5" } },
		{ "Id": 3, "Type": "DoOnce", "Then": "10" },
		{ "Id": 4, "Type": "FlipFlop", "Then": { "A": "11", "B": "12" } },
		{ "Id": 5, "Type": "Gate", "Values": { "StartClosed": true }, "Then": "13" },
		{ "Id": 6, "Type": "CustomEvent", "Name": "Open", "Then": "7" },
		{ "Id": 7, "Type": "Sequence", "Then": { "First": "5.Open", "Second": "3.Reset" } },
		{ "Id": 10, "Type": "SetVariable", "Variable": "Log", "Inputs": { "Value": "20" } },
		{ "Id": 11, "Type": "SetVariable", "Variable": "Log", "Inputs": { "Value": "21" } },
		{ "Id": 12, "Type": "SetVariable", "Variable": "Log", "Inputs": { "Value": "22" } },
		{ "Id": 13, "Type": "SetVariable", "Variable": "Log", "Inputs": { "Value": "23" } },
		{ "Id": 20, "Type": "Append", "Inputs": { "A": "30" }, "Values": { "B": "once " } },
		{ "Id": 21, "Type": "Append", "Inputs": { "A": "30" }, "Values": { "B": "A " } },
		{ "Id": 22, "Type": "Append", "Inputs": { "A": "30" }, "Values": { "B": "B " } },
		{ "Id": 23, "Type": "Append", "Inputs": { "A": "30" }, "Values": { "B": "gate " } },
		{ "Id": 30, "Type": "GetVariable", "Variable": "Log" }])");
	const FEntity Entity = Fixture.AddActor("Graph", "Graph");
	Fixture.Start();
	Fixture.Tick();
	IBlueprintInstance& Blueprint = *Fixture.World->GetActor(Entity)->GetBlueprint();
	CHECK(Blueprint.CallEvent("Knock", {}));
	CHECK(Blueprint.CallEvent("Knock", {}));
	CHECK(Fixture.Get<std::string>(Entity, "Log") == "once A B ");
	CHECK(Blueprint.CallEvent("Open", {}));
	CHECK(Blueprint.CallEvent("Knock", {}));
	CHECK(Fixture.Get<std::string>(Entity, "Log") == "once A B once A gate ");
	CHECK_FALSE(Blueprint.CallEvent("Nobody", {}));
}

TEST_CASE("A graph that does not end is stopped, and the game goes on")
{
	FBlueprintFixture Fixture;
	Fixture.AddGraph("Endless",
					 "[]",
					 R"([{ "Id": 1, "Type": "Tick", "Then": "2" },
						 { "Id": 2, "Type": "WhileLoop", "Values": { "Condition": true } }])");
	Fixture.AddGraph("Deep",
					 "[]",
					 R"([{ "Id": 1, "Type": "Tick", "Then": "2" }, { "Id": 2, "Type": "Call", "Function": "Again" },
						 { "Id": 3, "Type": "CustomEvent", "Name": "Again", "Then": "2" }])");
	Fixture.AddActor("Endless", "Endless");
	Fixture.AddActor("Deep", "Deep");
	Fixture.Start();
	FScopedLogCapture Log;
	Fixture.Tick();
	Fixture.Tick();
	CHECK(Log.Count("The Blueprint Endless goes round and round in a loop that does not end: this object of it does "
					"nothing any more") == 1);
	CHECK(Log.Count("The Blueprint Deep has events that call each other without end: this object of it does nothing "
					"any more") == 1);
}
