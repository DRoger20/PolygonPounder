#include "Editor/MaterialGraph.h"

#include "Core/Assert.h"

#include <algorithm>
#include <cmath>
#include <iterator>
#include <set>
#include <string>
#include <utility>

namespace
{
using EType = EMaterialPropertyType;

constexpr const char* Numbers = "Constants";
constexpr const char* Parameters = "Parameters";
constexpr const char* Textures = "Textures";
constexpr const char* Coordinates = "Coordinates";
constexpr const char* World = "World";
constexpr const char* Math = "Math";
constexpr const char* Vectors = "Vectors";
constexpr const char* Effects = "Effects";

/** What the pixel's place in the textures is called where nothing else is connected. */
constexpr const char* DefaultUV = "PixelUV";
constexpr const char* DefaultTime = "PixelTime";

/** The outputs of a node whose Setup makes a vec4 that is a colour. */
std::vector<FMaterialOutputType> MakeColorOutputs()
{
	return {{"RGB", 3, "{Node}.rgb"},
			{"R", 1, "{Node}.r"},
			{"G", 1, "{Node}.g"},
			{"B", 1, "{Node}.b"},
			{"A", 1, "{Node}.a"},
			{"RGBA", 4, "{Node}"}};
}

FMaterialPropertyType MakeNameProperty()
{
	return {"Name", EType::Text, 1, {}, "What children of this material know it as", "", false};
}

/** A node that does one thing with one value of any size. */
FMaterialNodeType MakeUnary(const char* Name, const char* Title, const char* Tooltip, const char* Code)
{
	return {Name, Title, Math, Tooltip, {{"Value"}}, {{"", 0, Code}}, {}};
}

/** The same with two values, both of Default. */
FMaterialNodeType MakeBinary(const char* Name, const char* Title, const char* Tooltip, const char* Code, float Default)
{
	return {Name, Title, Math, Tooltip, {{"A", 0, Default}, {"B", 0, Default}}, {{"", 0, Code}}, {}};
}

std::vector<FMaterialNodeType> MakeNodeTypes()
{
	const glm::vec4 White(1.0f);
	std::vector<FMaterialNodeType> Types;
	Types.push_back({"Constant", "Constant", Numbers, "A number", {}, {{"", 1, "{Value}"}}, {{"Value"}}});
	Types.push_back({"Constant2Vector",
					 "Constant 2 Vector",
					 Numbers,
					 "Two numbers",
					 {},
					 {{"", 2, "{Node}"}, {"X", 1, "{Node}.x"}, {"Y", 1, "{Node}.y"}},
					 {{"Value", EType::Numbers, 2}},
					 "vec2 {Node} = {Value};"});
	Types.push_back({"Constant3Vector",
					 "Constant 3 Vector",
					 Numbers,
					 "A colour, or three numbers",
					 {},
					 {{"RGB", 3, "{Node}"}, {"R", 1, "{Node}.r"}, {"G", 1, "{Node}.g"}, {"B", 1, "{Node}.b"}},
					 {{"Value", EType::Color, 3, White}},
					 "vec3 {Node} = {Value};"});
	Types.push_back({"Constant4Vector",
					 "Constant 4 Vector",
					 Numbers,
					 "A colour with alpha, or four numbers",
					 {},
					 MakeColorOutputs(),
					 {{"Value", EType::Color, 4, White}},
					 "vec4 {Node} = {Value};"});

	Types.push_back({"ScalarParameter",
					 "Scalar Parameter",
					 Parameters,
					 "A number that children of this material can change",
					 {},
					 {{"", 1, "{Value}"}},
					 {MakeNameProperty(), {"Value"}}});
	Types.push_back({"VectorParameter",
					 "Vector Parameter",
					 Parameters,
					 "A colour, or four numbers, that children of this material can change",
					 {},
					 MakeColorOutputs(),
					 {MakeNameProperty(), {"Value", EType::Color, 4, White}},
					 "vec4 {Node} = {Value};"});

	const FMaterialPropertyType Texture{"Texture", EType::Texture, 1, {}, "An image of the project", "", false};
	const FMaterialPropertyType TextureName{"Name",
											EType::Text,
											1,
											{},
											"If children of this material can change the texture: what they know it as",
											"",
											false};
	Types.push_back({"TextureSample",
					 "Texture Sample",
					 Textures,
					 "What is in an image at a place, 0 to 1 from its left and its top",
					 {{"UV", 2, 0.0f, DefaultUV, "the mesh's"}},
					 MakeColorOutputs(),
					 {Texture,
					  TextureName,
					  {"Kind",
					   EType::Choice,
					   1,
					   {},
					   "Color: for what people see. Data: for roughness, height and masks. Normal: for normal maps",
					   "Color,Data,Normal",
					   true}},
					 "vec4 {Node} = Read{Kind}(texture(sampler2D({Texture}, MaterialSampler), {UV}));"});
	Types.push_back({"WorldAlignedTexture",
					 "World Aligned Texture",
					 Textures,
					 "An image laid onto the surface from all sides of the world, whatever texture coordinates it has",
					 {{"Size", 1, 1.0f}},
					 MakeColorOutputs(),
					 {Texture,
					  TextureName,
					  {"Kind",
					   EType::Choice,
					   1,
					   {},
					   "Color: for what people see. Data: for roughness, height and masks",
					   "Color,Data",
					   true}},
					 "vec4 {Node} = Read{Kind}(SampleWorldAligned({Texture}, {Size}));"});

	Types.push_back({"TextureCoordinate",
					 "Texture Coordinate",
					 Coordinates,
					 "Where on the mesh's textures the pixel is",
					 {},
					 {{"", 2, "PixelUV * vec2({UTiling}, {VTiling})"},
					  {"U", 1, "PixelUV.x * {UTiling}"},
					  {"V", 1, "PixelUV.y * {VTiling}"}},
					 {{"UTiling", EType::Numbers, 1, White, "How often textures repeat along U"},
					  {"VTiling", EType::Numbers, 1, White, "How often textures repeat along V"}}});
	Types.push_back({"Panner",
					 "Panner",
					 Coordinates,
					 "Moves texture coordinates on and on, such as for flowing water",
					 {{"Coordinate", 2, 0.0f, DefaultUV, "the mesh's"}, {"Time", 1, 0.0f, DefaultTime, "seconds"}},
					 {{"", 2, "{Coordinate} + fract({Time} * vec2({SpeedX}, {SpeedY}))"}},
					 {{"SpeedX", EType::Numbers, 1, {}, "In widths of the texture per second"},
					  {"SpeedY", EType::Numbers, 1, {}, "In heights of the texture per second"}}});
	Types.push_back({"Rotator",
					 "Rotator",
					 Coordinates,
					 "Turns texture coordinates on and on",
					 {{"Coordinate", 2, 0.0f, DefaultUV, "the mesh's"}, {"Time", 1, 0.0f, DefaultTime, "seconds"}},
					 {{"", 2, "RotateCoordinate({Coordinate}, {Center}, {Time} * {Speed})"}},
					 {{"Center", EType::Numbers, 2, glm::vec4(0.5f), "What they turn around"},
					  {"Speed", EType::Numbers, 1, glm::vec4(0.25f), "Turns per second"}}});

	Types.push_back(
		{"Time", "Time", World, "Seconds since the game began, without pauses", {}, {{"", 1, "PixelTime"}}, {}});
	Types.push_back({"WorldPosition",
					 "World Position",
					 World,
					 "Where the pixel is, in metres",
					 {},
					 {{"XYZ", 3, "PixelPosition"},
					  {"X", 1, "PixelPosition.x"},
					  {"Y", 1, "PixelPosition.y"},
					  {"Z", 1, "PixelPosition.z"}},
					 {}});
	Types.push_back({"ObjectPosition",
					 "Object Position",
					 World,
					 "Where the mesh's entity is, in metres",
					 {},
					 {{"", 3, "PixelObject.World[3].xyz"}},
					 {}});
	Types.push_back(
		{"VertexNormal",
		 "Vertex Normal",
		 World,
		 "Where the surface faces, in the world, without the bumps of a normal map. Its Y is 1 on a floor",
		 {},
		 {{"XYZ", 3, "PixelNormal"}, {"X", 1, "PixelNormal.x"}, {"Y", 1, "PixelNormal.y"}, {"Z", 1, "PixelNormal.z"}},
		 {}});
	Types.push_back({"CameraVector",
					 "Camera Vector",
					 World,
					 "From the surface to the camera, 1 long",
					 {},
					 {{"", 3, "PixelToCamera"}},
					 {}});
	Types.push_back({"CameraPosition",
					 "Camera Position",
					 World,
					 "Where the camera is, in metres",
					 {},
					 {{"", 3, "View.CameraPosition.xyz"}},
					 {}});
	Types.push_back({"CameraDistance",
					 "Camera Distance",
					 World,
					 "How far the surface is from the camera, in metres",
					 {},
					 {{"", 1, "distance(PixelPosition, View.CameraPosition.xyz)"}},
					 {}});
	Types.push_back({"ObjectColor",
					 "Object Color",
					 World,
					 "The Base Color of the Mesh Renderer: one material for things of all colours",
					 {},
					 MakeColorOutputs(),
					 {},
					 "vec4 {Node} = PixelObject.BaseColor;"});
	Types.push_back({"CustomData",
					 "Custom Data",
					 World,
					 "The Custom Data of the Mesh Renderer: four numbers that the game can change for each mesh",
					 {},
					 {{"X", 1, "PixelObject.CustomData.x"},
					  {"Y", 1, "PixelObject.CustomData.y"},
					  {"Z", 1, "PixelObject.CustomData.z"},
					  {"W", 1, "PixelObject.CustomData.w"},
					  {"XYZ", 3, "PixelObject.CustomData.xyz"},
					  {"XYZW", 4, "PixelObject.CustomData"}},
					 {}});

	Types.push_back(MakeBinary("Add", "Add", "A + B", "{A} + {B}", 0.0f));
	Types.push_back(MakeBinary("Subtract", "Subtract", "A - B", "{A} - {B}", 0.0f));
	Types.push_back(
		MakeBinary("Multiply", "Multiply", "A * B, which mixes masks and darkens colours", "{A} * {B}", 1.0f));
	Types.push_back(MakeBinary("Divide", "Divide", "A / B, and 0 where B is 0", "DivideSafely({A}, {B})", 1.0f));
	Types.push_back({"Lerp",
					 "Linear Interpolate",
					 Math,
					 "From A, where Alpha is 0, to B, where it is 1",
					 {{"A", 0, 0.0f}, {"B", 0, 1.0f}, {"Alpha", 1, 0.5f}},
					 {{"", 0, "mix({A}, {B}, {Alpha})"}},
					 {}});
	Types.push_back(MakeBinary("Min", "Min", "The smaller one", "min({A}, {B})", 0.0f));
	Types.push_back(MakeBinary("Max", "Max", "The larger one", "max({A}, {B})", 0.0f));
	Types.push_back({"Clamp",
					 "Clamp",
					 Math,
					 "Not less than Min and not more than Max",
					 {{"Value"}, {"Min", 1, 0.0f}, {"Max", 1, 1.0f}},
					 {{"", 0, "clamp({Value}, {Min}, max({Min}, {Max}))"}},
					 {}});
	Types.push_back(
		MakeUnary("Saturate", "Saturate", "Not less than 0 and not more than 1", "clamp({Value}, 0.0, 1.0)"));
	Types.push_back(MakeUnary("OneMinus", "One Minus", "1 - Value, which turns a mask around", "1.0 - {Value}"));
	Types.push_back({"Power",
					 "Power",
					 Math,
					 "Base to the power of Exponent: more contrast above 1, less below. Negative ones count as 0",
					 {{"Base", 0, 0.0f}, {"Exponent", 1, 2.0f}},
					 {{"", 0, "PowerSafely({Base}, {Exponent})"}},
					 {}});
	Types.push_back(MakeUnary("SquareRoot", "Square Root", "Negative ones count as 0", "sqrt(max({Value}, 0.0))"));
	Types.push_back(MakeUnary("Abs", "Abs", "Without its sign", "abs({Value})"));
	Types.push_back(MakeUnary("Sign", "Sign", "-1, 0 or 1", "sign({Value})"));
	Types.push_back(MakeUnary("Floor", "Floor", "The next whole number below", "floor({Value})"));
	Types.push_back(MakeUnary("Ceil", "Ceil", "The next whole number above", "ceil({Value})"));
	Types.push_back(MakeUnary("Round", "Round", "The nearest whole number", "floor({Value} + 0.5)"));
	Types.push_back(MakeUnary("Frac", "Frac", "What is behind the decimal point", "fract({Value})"));
	Types.push_back({"Sine",
					 "Sine",
					 Math,
					 "A wave between -1 and 1 that begins at 0 and goes up",
					 {{"Value"}},
					 {{"", 0, "sin({Value} * (6.28318531 / NotZero({Period})))"}},
					 {{"Period", EType::Numbers, 1, White, "How much Value grows from one wave to the next"}}});
	Types.push_back({"Cosine",
					 "Cosine",
					 Math,
					 "A wave between -1 and 1 that begins at 1",
					 {{"Value"}},
					 {{"", 0, "cos({Value} * (6.28318531 / NotZero({Period})))"}},
					 {{"Period", EType::Numbers, 1, White, "How much Value grows from one wave to the next"}}});
	Types.push_back({"Step",
					 "Step",
					 Math,
					 "1 where Value is at least Edge, and 0 elsewhere",
					 {{"Edge", 1, 0.5f}, {"Value"}},
					 {{"", 0, "step({Edge}, {Value})"}},
					 {}});
	Types.push_back({"SmoothStep",
					 "Smooth Step",
					 Math,
					 "From 0, where Value is Min, smoothly to 1, where it is Max",
					 {{"Min", 1, 0.0f}, {"Max", 1, 1.0f}, {"Value"}},
					 {{"", 0, "SmoothStepSafely({Min}, {Max}, {Value})"}},
					 {}});
	Types.push_back({"If",
					 "If",
					 Math,
					 "One value where A is at least B, and another one where it is less",
					 {{"A", 1, 0.0f}, {"B", 1, 0.0f}, {"GreaterOrEqual", 0, 1.0f}, {"Less", 0, 0.0f}},
					 {{"", 0, "({A} >= {B} ? {GreaterOrEqual} : {Less})"}},
					 {}});

	Types.push_back({"ComponentMask",
					 "Component Mask",
					 Vectors,
					 "Some of the numbers of a value, such as its R and G alone",
					 {{"Value"}},
					 {{"", 0, ""}},
					 {{"R", EType::Bool, 1, White, "", "", true},
					  {"G", EType::Bool, 1, White, "", "", true},
					  {"B", EType::Bool, 1, {}, "", "", true},
					  {"A", EType::Bool, 1, {}, "", "", true}}});
	Types.push_back({"AppendVector",
					 "Append Vector",
					 Vectors,
					 "The numbers of A and then those of B, up to four together",
					 {{"A"}, {"B"}},
					 {{"", 0, ""}},
					 {}});
	Types.push_back({"BreakOutComponents",
					 "Break Out Components",
					 Vectors,
					 "The numbers of a value, each on its own; those that it does not have are 0",
					 {{"Value"}},
					 {{"R", 1, "GetComponent({Value}, 0)"},
					  {"G", 1, "GetComponent({Value}, 1)"},
					  {"B", 1, "GetComponent({Value}, 2)"},
					  {"A", 1, "GetComponent({Value}, 3)"}},
					 {}});
	Types.push_back({"DotProduct",
					 "Dot Product",
					 Vectors,
					 "1 for directions that are the same, 0 for a right angle, -1 for opposite ones",
					 {{"A"}, {"B"}},
					 {{"", 1, "dot({A}, {B})"}},
					 {}});
	Types.push_back({"CrossProduct",
					 "Cross Product",
					 Vectors,
					 "A direction that is at a right angle to both",
					 {{"A", 3}, {"B", 3}},
					 {{"", 3, "cross({A}, {B})"}},
					 {}});
	Types.push_back({"Normalize",
					 "Normalize",
					 Vectors,
					 "The same direction, 1 long",
					 {{"Value"}},
					 {{"", 0, "DivideSafely({Value}, length({Value}))"}},
					 {}});
	Types.push_back(
		{"Length", "Length", Vectors, "How long a direction is", {{"Value"}}, {{"", 1, "length({Value})"}}, {}});
	Types.push_back({"Distance",
					 "Distance",
					 Vectors,
					 "How far two places are apart",
					 {{"A"}, {"B"}},
					 {{"", 1, "distance({A}, {B})"}},
					 {}});

	Types.push_back(
		{"Fresnel",
		 "Fresnel",
		 Effects,
		 "0 where the surface faces the camera, up to 1 at its edges: for glowing outlines, glass and velvet",
		 {{"Exponent", 1, 5.0f}, {"Base", 1, 0.0f}},
		 {{"", 1, "GetFresnel({Exponent}, {Base})"}},
		 {}});
	Types.push_back({"Noise",
					 "Noise",
					 Effects,
					 "Irregular, soft spots from 0 to 1, for dirt, clouds and things that differ a little",
					 {{"Position", 3, 0.0f, "PixelPosition", "the world's"}, {"Scale", 1, 1.0f}},
					 {{"", 1, "GetNoise({Position} * {Scale}, {Levels})"}},
					 {{"Levels",
					   EType::Choice,
					   1,
					   {},
					   "How many times finer spots are added to the large ones",
					   "4,1,2,3,5,6,7,8",
					   true}}});
	Types.push_back({"Cells",
					 "Cells",
					 Effects,
					 "How far it is to the nearest of points that are strewn about, for stones, scales and bubbles",
					 {{"Position", 3, 0.0f, "PixelPosition", "the world's"}, {"Scale", 1, 1.0f}},
					 {{"", 1, "GetCells({Position} * {Scale})"}},
					 {}});
	Types.push_back({"Checker",
					 "Checker",
					 Effects,
					 "0 and 1 as on a chess board, whose squares are 1 wide",
					 {{"Coordinate", 2, 0.0f, DefaultUV, "the mesh's"}},
					 {{"", 1, "GetChecker({Coordinate})"}},
					 {}});
	Types.push_back({"Desaturation",
					 "Desaturation",
					 Effects,
					 "A colour with less of it: grey where Fraction is 1",
					 {{"Color", 3}, {"Fraction", 1, 1.0f}},
					 {{"", 3, "mix({Color}, vec3(dot({Color}, vec3(0.2126, 0.7152, 0.0722))), {Fraction})"}},
					 {}});
	Types.push_back({"NormalStrength",
					 "Normal Strength",
					 Effects,
					 "Makes the bumps of a normal map deeper, or flat where Strength is 0",
					 {{"Normal", 3, 0.0f, "vec3(0.0, 0.0, 1.0)", "flat"}, {"Strength", 1, 1.0f}},
					 {{"", 3, "vec3({Normal}.xy * {Strength}, {Normal}.z)"}},
					 {}});
	Types.push_back(
		{"BlendNormals",
		 "Blend Normals",
		 Effects,
		 "The bumps of two normal maps together",
		 {{"Base", 3, 0.0f, "vec3(0.0, 0.0, 1.0)", "flat"}, {"Detail", 3, 0.0f, "vec3(0.0, 0.0, 1.0)", "flat"}},
		 {{"", 3, "vec3({Base}.xy + {Detail}.xy, {Base}.z * {Detail}.z)"}},
		 {}});
	return Types;
}

FMaterialNodeType MakeSurfaceType()
{
	return {"Material",
			"Material",
			"",
			"What the surface looks like",
			{{"BaseColor", 3, 0.5f},
			 {"Metallic", 1, 0.0f},
			 {"Roughness", 1, 0.5f},
			 {"EmissiveColor", 3, 0.0f},
			 {"Opacity", 1, 1.0f},
			 {"Normal", 3, 0.0f, "vec3(0.0, 0.0, 1.0)", "flat"},
			 {"AmbientOcclusion", 1, 1.0f}},
			{},
			{}};
}

template <typename T>
const T* FindByName(const std::vector<T>& Items, std::string_view Name)
{
	const auto Found = std::find_if(Items.begin(), Items.end(), [Name](const T& Item) { return Item.Name == Name; });
	return Found == Items.end() ? nullptr : &*Found;
}

/** Whether Name is in a list with commas. */
bool IsChoice(std::string_view Choices, std::string_view Name)
{
	while (!Choices.empty())
	{
		const size_t End = std::min(Choices.find(','), Choices.size());
		if (Choices.substr(0, End) == Name)
		{
			return true;
		}
		Choices.remove_prefix(std::min(End + 1, Choices.size()));
	}
	return false;
}

/** One number, or a list of them. Their number is 0 if Value is neither. */
uint32 ReadNumberList(const FJson& Value, glm::vec4& OutNumbers)
{
	if (Value.is_number())
	{
		OutNumbers = glm::vec4(Value.get<float>());
		return 1;
	}
	if (!Value.is_array() || Value.empty() || Value.size() > 4)
	{
		return 0;
	}
	OutNumbers = glm::vec4(0.0f);
	for (size_t Index = 0; Index < Value.size(); ++Index)
	{
		if (!Value[Index].is_number())
		{
			return 0;
		}
		OutNumbers[static_cast<glm::length_t>(Index)] = Value[Index].get<float>();
	}
	return static_cast<uint32>(Value.size());
}

FJson WriteNumberList(const glm::vec4& Values, uint32 NumComponents)
{
	if (NumComponents == 1)
	{
		return Values.x;
	}
	FJson List = FJson::array();
	for (uint32 Index = 0; Index < NumComponents; ++Index)
	{
		List.push_back(Values[static_cast<glm::length_t>(Index)]);
	}
	return List;
}

/** What a property is in a file, or nothing if it cannot be that. */
std::optional<FMaterialParameter> ReadProperty(const FMaterialPropertyType& Type, const FJson& Value)
{
	glm::vec4 Read(0.0f);
	switch (Type.Type)
	{
		case EMaterialPropertyType::Numbers:
		case EMaterialPropertyType::Color:
		{
			const uint32 Count = ReadNumberList(Value, Read);
			if (Count == 3 && Type.NumComponents == 4)
			{
				Read.w = 1.0f;
				return Read;
			}
			if (Count != Type.NumComponents && Count != 1)
			{
				return std::nullopt;
			}
			return Read;
		}
		case EMaterialPropertyType::Bool:
			return Value.is_boolean() ? std::optional<FMaterialParameter>(glm::vec4(Value.get<bool>() ? 1.0f : 0.0f))
									  : std::nullopt;
		case EMaterialPropertyType::Choice:
		{
			const std::string Name = Value.is_number_integer() ? std::to_string(Value.get<int64>())
									 : Value.is_string()	   ? Value.get<std::string>()
															   : std::string();
			return IsChoice(Type.Choices, Name) ? std::optional<FMaterialParameter>(Name) : std::nullopt;
		}
		case EMaterialPropertyType::Text:
		case EMaterialPropertyType::Texture:
			return Value.is_string() ? std::optional<FMaterialParameter>(Value.get<std::string>()) : std::nullopt;
	}
	return std::nullopt;
}

const char* DescribeExpected(const FMaterialPropertyType& Type)
{
	switch (Type.Type)
	{
		case EMaterialPropertyType::Numbers:
		case EMaterialPropertyType::Color:
			return Type.NumComponents == 1	 ? "a number"
				   : Type.NumComponents == 2 ? "a list of 2 numbers"
				   : Type.NumComponents == 3 ? "a list of 3 numbers"
											 : "a list of 4 numbers";
		case EMaterialPropertyType::Bool:
			return "true or false";
		case EMaterialPropertyType::Choice:
			return Type.Choices;
		case EMaterialPropertyType::Text:
			return "a text";
		case EMaterialPropertyType::Texture:
			return "the path of a texture";
	}
	return "";
}

FJson WriteProperty(const FMaterialPropertyType& Type, const FMaterialParameter& Value)
{
	if (const std::string* const Text = std::get_if<std::string>(&Value))
	{
		return *Text;
	}
	const glm::vec4& Written = std::get<glm::vec4>(Value);
	return Type.Type == EMaterialPropertyType::Bool ? FJson(Written.x != 0.0f)
													: WriteNumberList(Written, Type.NumComponents);
}

void ReadPosition(const FJson& Node, glm::vec2& OutPosition)
{
	glm::vec4 Place(0.0f);
	const auto Found = Node.find("Position");
	if (Found != Node.end() && ReadNumberList(*Found, Place) == 2)
	{
		OutPosition = glm::vec2(Place);
	}
}

/** What connects a node, for when all nodes are there. */
struct FConnection
{
	uint32 To = 0;
	std::string Input;
	std::string From;
};

void ReadInputs(const FJson& Document,
				FMaterialNode& Node,
				std::vector<FConnection>& OutConnections,
				std::vector<std::string>& OutWarnings)
{
	const auto Inputs = Document.find("Inputs");
	if (Inputs == Document.end())
	{
		return;
	}
	if (!Inputs->is_object())
	{
		OutWarnings.push_back(Node.Describe() + ": Inputs has to be an object with a value for each input");
		return;
	}
	for (const auto& [Name, Value] : Inputs->items())
	{
		const FMaterialInputType* const Type = Node.Type->FindInput(Name);
		if (Type == nullptr)
		{
			OutWarnings.push_back(Node.Describe() + " has no input '" + Name + "'");
			continue;
		}
		if (Value.is_string())
		{
			OutConnections.push_back({Node.Id, Name, Value.get<std::string>()});
			continue;
		}
		FMaterialInput Input;
		Input.NumComponents = ReadNumberList(Value, Input.Numbers);
		if (Input.NumComponents == 1)
		{
			// One number is given to all.
			Input.Numbers = glm::vec4(Input.Numbers.x, 0.0f, 0.0f, 0.0f);
		}
		if (Input.NumComponents == 0 ||
			(Type->NumComponents != 0 && Input.NumComponents != 1 && Input.NumComponents != Type->NumComponents))
		{
			OutWarnings.push_back(Node.Describe() + ": its input '" + Name + "' has to be \"node.output\" or " +
								  (Type->NumComponents == 0 ? "1 to 4" : std::to_string(Type->NumComponents)) +
								  " numbers");
			continue;
		}
		Node.Inputs.insert_or_assign(Name, Input);
	}
}

/** The index of a name that Document[Key] has among Names, or Default, with a warning if it is another one. */
template <size_t Count>
size_t ReadChoice(const FJson& Document,
				  const char* Key,
				  const char* const (&Names)[Count],
				  std::vector<std::string>& OutWarnings)
{
	const auto Found = Document.find(Key);
	if (Found == Document.end())
	{
		return 0;
	}
	std::string Known;
	for (size_t Index = 0; Index < Count; ++Index)
	{
		if (Found->is_string() && Found->get<std::string>() == Names[Index])
		{
			return Index;
		}
		Known += std::string(Index == 0 ? "" : ", ") + Names[Index];
	}
	OutWarnings.push_back(std::string(Key) + " has to be one of " + Known);
	return 0;
}

FJson WriteNodeParts(const FMaterialNode& Node, FJson Document)
{
	Document["Position"] = FJson::array({std::round(Node.Position.x), std::round(Node.Position.y)});
	for (const FMaterialPropertyType& Type : Node.Type->Properties)
	{
		const auto Found = Node.Properties.find(Type.Name);
		if (Found != Node.Properties.end())
		{
			Document[Type.Name] = WriteProperty(Type, Found->second);
		}
	}
	FJson Inputs = FJson::object();
	for (const FMaterialInputType& Type : Node.Type->Inputs)
	{
		const auto Found = Node.Inputs.find(Type.Name);
		if (Found == Node.Inputs.end())
		{
			continue;
		}
		const FMaterialInput& Input = Found->second;
		if (Input.Node != 0)
		{
			Inputs[Type.Name] = std::to_string(Input.Node) + (Input.Output.empty() ? "" : "." + Input.Output);
		}
		else if (Input.NumComponents != 0)
		{
			Inputs[Type.Name] = WriteNumberList(Input.Numbers, Input.NumComponents);
		}
	}
	if (!Inputs.empty())
	{
		Document["Inputs"] = std::move(Inputs);
	}
	return Document;
}
} // namespace

const FMaterialInputType* FMaterialNodeType::FindInput(std::string_view InputName) const
{
	return FindByName(Inputs, InputName);
}

const FMaterialOutputType* FMaterialNodeType::FindOutput(std::string_view OutputName) const
{
	return FindByName(Outputs, OutputName);
}

const FMaterialPropertyType* FMaterialNodeType::FindProperty(std::string_view PropertyName) const
{
	return FindByName(Properties, PropertyName);
}

const std::vector<FMaterialNodeType>& GetMaterialNodeTypes()
{
	static const std::vector<FMaterialNodeType> Types = MakeNodeTypes();
	return Types;
}

const FMaterialNodeType* FindMaterialNodeType(std::string_view Name)
{
	return FindByName(GetMaterialNodeTypes(), Name);
}

const FMaterialNodeType& GetMaterialSurfaceType()
{
	static const FMaterialNodeType Type = MakeSurfaceType();
	return Type;
}

glm::vec4 FMaterialNode::GetNumbers(std::string_view Property) const
{
	const auto Found = Properties.find(Property);
	if (Found != Properties.end() && std::holds_alternative<glm::vec4>(Found->second))
	{
		return std::get<glm::vec4>(Found->second);
	}
	const FMaterialPropertyType* const Default = Type->FindProperty(Property);
	return Default != nullptr ? Default->Default : glm::vec4(0.0f);
}

std::string FMaterialNode::GetText(std::string_view Property) const
{
	const auto Found = Properties.find(Property);
	if (Found != Properties.end() && std::holds_alternative<std::string>(Found->second))
	{
		return std::get<std::string>(Found->second);
	}
	const FMaterialPropertyType* const Default = Type->FindProperty(Property);
	const std::string_view Choices = Default != nullptr ? Default->Choices : "";
	return std::string(Choices.substr(0, Choices.find(',')));
}

void FMaterialNode::SetProperty(std::string_view Property, FMaterialParameter Value)
{
	const auto Old = Properties.find(Property);
	if (Old != Properties.end())
	{
		Properties.erase(Old);
	}
	const FMaterialPropertyType* const PropertyType = Type->FindProperty(Property);
	PP_CHECKF(PropertyType != nullptr, "The node has no such property");
	if (glm::vec4* const Given = std::get_if<glm::vec4>(&Value))
	{
		// What it has no room for means nothing, and is the same in all, so that equal ones are equal.
		for (glm::length_t Index = static_cast<glm::length_t>(PropertyType->NumComponents); Index < 4; ++Index)
		{
			(*Given)[Index] = PropertyType->Default[Index];
		}
	}
	// Without it, this is the default.
	const bool bDefault = std::holds_alternative<glm::vec4>(Value) ? std::get<glm::vec4>(Value) == GetNumbers(Property)
																   : std::get<std::string>(Value) == GetText(Property);
	if (!bDefault)
	{
		Properties.emplace(Property, std::move(Value));
	}
}

std::string FMaterialNode::Describe() const
{
	if (Id == 0)
	{
		return "The Material node";
	}
	const std::string Name = Type->FindProperty("Name") != nullptr ? GetText("Name") : std::string();
	return Type->Title + (Name.empty() ? "" : " '" + Name + "'") + " (node " + std::to_string(Id) + ")";
}

FMaterialGraph::FMaterialGraph()
{
	Surface.Type = &GetMaterialSurfaceType();
	Surface.Position = glm::vec2(600.0f, 0.0f);
}

FMaterialNode* FMaterialGraph::FindNode(uint32 Id)
{
	return const_cast<FMaterialNode*>(std::as_const(*this).FindNode(Id));
}

const FMaterialNode* FMaterialGraph::FindNode(uint32 Id) const
{
	if (Id == 0)
	{
		return &Surface;
	}
	const auto Found =
		std::find_if(Nodes.begin(), Nodes.end(), [Id](const FMaterialNode& Node) { return Node.Id == Id; });
	return Found == Nodes.end() ? nullptr : &*Found;
}

uint32 FMaterialGraph::AddNode(const FMaterialNodeType& Type, const glm::vec2& Position)
{
	uint32 Highest = 0;
	for (const FMaterialNode& Node : Nodes)
	{
		Highest = std::max(Highest, Node.Id);
	}
	FMaterialNode& Node = Nodes.emplace_back();
	Node.Id = Highest + 1;
	Node.Type = &Type;
	Node.Position = Position;
	return Node.Id;
}

void FMaterialGraph::RemoveNode(uint32 Id)
{
	if (Id == 0)
	{
		return;
	}
	const auto LetGo = [Id](FMaterialNode& Node)
	{ std::erase_if(Node.Inputs, [Id](const auto& Input) { return Input.second.Node == Id; }); };
	LetGo(Surface);
	std::for_each(Nodes.begin(), Nodes.end(), LetGo);
	std::erase_if(Nodes, [Id](const FMaterialNode& Node) { return Node.Id == Id; });
}

bool FMaterialGraph::DependsOn(uint32 Node, uint32 Other) const
{
	std::set<uint32> Seen;
	std::vector<uint32> Open = {Node};
	while (!Open.empty())
	{
		const uint32 Id = Open.back();
		Open.pop_back();
		if (Id == Other)
		{
			return true;
		}
		const FMaterialNode* const Found = FindNode(Id);
		if (Found == nullptr || !Seen.insert(Id).second)
		{
			continue;
		}
		for (const auto& [Name, Input] : Found->Inputs)
		{
			if (Input.Node != 0)
			{
				Open.push_back(Input.Node);
			}
		}
	}
	return false;
}

bool FMaterialGraph::Connect(
	uint32 From, std::string_view Output, uint32 To, std::string_view Input, std::string& OutError)
{
	const FMaterialNode* const Source = From == 0 ? nullptr : FindNode(From);
	FMaterialNode* const Target = FindNode(To);
	if (Source == nullptr || Target == nullptr)
	{
		OutError = "There is no node " + std::to_string(Source == nullptr ? From : To);
		return false;
	}
	if (Source->Type->FindOutput(Output) == nullptr)
	{
		OutError = Source->Describe() + " has no output '" + std::string(Output) + "'";
		return false;
	}
	if (Target->Type->FindInput(Input) == nullptr)
	{
		OutError = Target->Describe() + " has no input '" + std::string(Input) + "'";
		return false;
	}
	if (DependsOn(From, To))
	{
		OutError = Target->Describe() + " would depend on itself";
		return false;
	}
	FMaterialInput& Changed = Target->Inputs[std::string(Input)];
	Changed.Node = From;
	Changed.Output = Output;
	return true;
}

void FMaterialGraph::Disconnect(uint32 To, std::string_view Input)
{
	FMaterialNode* const Target = FindNode(To);
	if (Target == nullptr)
	{
		return;
	}
	const auto Found = Target->Inputs.find(Input);
	if (Found == Target->Inputs.end())
	{
		return;
	}
	Found->second.Node = 0;
	Found->second.Output.clear();
	if (Found->second.NumComponents == 0)
	{
		Target->Inputs.erase(Found);
	}
}

std::optional<FMaterialGraph>
ReadMaterialGraph(const FJson& Document, std::vector<std::string>& OutWarnings, std::string& OutError)
{
	if (!CheckMaterialDocument(Document, OutError))
	{
		return std::nullopt;
	}
	if (IsMaterialChild(Document))
	{
		OutError = "it has a Parent, so it has no nodes of its own";
		return std::nullopt;
	}
	FMaterialGraph Graph;
	Graph.AlphaMode = static_cast<EAlphaMode>(ReadChoice(Document, "AlphaMode", MaterialAlphaModeNames, OutWarnings));
	Graph.Shading = static_cast<EMaterialShading>(ReadChoice(Document, "Shading", MaterialShadingNames, OutWarnings));
	if (const auto Cutoff = Document.find("AlphaCutoff"); Cutoff != Document.end() && Cutoff->is_number())
	{
		Graph.AlphaCutoff = std::clamp(Cutoff->get<float>(), 0.0f, 1.0f);
	}
	if (const auto TwoSided = Document.find("TwoSided"); TwoSided != Document.end() && TwoSided->is_boolean())
	{
		Graph.bTwoSided = TwoSided->get<bool>();
	}

	std::vector<FConnection> Connections;
	if (const auto Surface = Document.find("Material"); Surface != Document.end())
	{
		if (!Surface->is_object())
		{
			OutError = "its Material has to be an object, the node with the surface's Inputs";
			return std::nullopt;
		}
		ReadPosition(*Surface, Graph.Surface.Position);
		ReadInputs(*Surface, Graph.Surface, Connections, OutWarnings);
	}
	const auto Nodes = Document.find("Nodes");
	if (Nodes != Document.end() && !Nodes->is_array())
	{
		OutError = "its Nodes have to be a list";
		return std::nullopt;
	}
	// Those that are left out, so that what was connected to them is not said twice.
	std::set<uint32> Unknown;
	for (const FJson& Entry : Nodes != Document.end() ? *Nodes : FJson::array())
	{
		const auto Id = Entry.is_object() ? Entry.find("Id") : Entry.end();
		if (!Entry.is_object() || Id == Entry.end() || !Id->is_number_unsigned() || Id->get<uint64>() == 0 ||
			Id->get<uint64>() > 0x7FFFFFFFu)
		{
			OutError = "each of its Nodes has to be an object with an Id, a whole number above 0";
			return std::nullopt;
		}
		const uint32 Number = Id->get<uint32>();
		if (Graph.FindNode(Number) != nullptr || Unknown.contains(Number))
		{
			OutError = "it has two nodes with the Id " + std::to_string(Number);
			return std::nullopt;
		}
		const auto TypeName = Entry.find("Type");
		const std::string Name =
			TypeName != Entry.end() && TypeName->is_string() ? TypeName->get<std::string>() : std::string();
		const FMaterialNodeType* const Type = FindMaterialNodeType(Name);
		if (Type == nullptr)
		{
			OutWarnings.push_back("Node " + std::to_string(Number) + " is left out: there are no nodes of the Type '" +
								  Name + "'");
			Unknown.insert(Number);
			continue;
		}
		FMaterialNode& Node = Graph.Nodes.emplace_back();
		Node.Id = Number;
		Node.Type = Type;
		ReadPosition(Entry, Node.Position);
		for (const auto& [Key, Value] : Entry.items())
		{
			if (Key == "Id" || Key == "Type" || Key == "Position" || Key == "Inputs")
			{
				continue;
			}
			const FMaterialPropertyType* const Property = Type->FindProperty(Key);
			if (Property == nullptr)
			{
				OutWarnings.push_back(Node.Describe() + " has no property '" + Key + "'");
				continue;
			}
			std::optional<FMaterialParameter> Read = ReadProperty(*Property, Value);
			if (!Read)
			{
				OutWarnings.push_back(Node.Describe() + ": its " + Key + " has to be " + DescribeExpected(*Property));
				continue;
			}
			Node.SetProperty(Key, std::move(*Read));
		}
		ReadInputs(Entry, Node, Connections, OutWarnings);
	}

	for (const FConnection& Connection : Connections)
	{
		const size_t Dot = Connection.From.find('.');
		const std::string Number = Connection.From.substr(0, Dot);
		const bool bIsNumber = !Number.empty() && Number.size() < 10 &&
							   std::all_of(Number.begin(), Number.end(), [](char C) { return C >= '0' && C <= '9'; });
		const uint32 From = bIsNumber ? static_cast<uint32>(std::stoul(Number)) : 0;
		if (Unknown.contains(From))
		{
			continue;
		}
		std::string Output = Dot == std::string::npos ? std::string() : Connection.From.substr(Dot + 1);
		const FMaterialNode* const Source = From == 0 ? nullptr : Graph.FindNode(From);
		if (Source != nullptr && Output.empty() && !Source->Type->Outputs.empty())
		{
			Output = Source->Type->Outputs.front().Name;
		}
		std::string Error = "'" + Connection.From + "' is no \"node.output\"";
		if (!bIsNumber || !Graph.Connect(From, Output, Connection.To, Connection.Input, Error))
		{
			OutWarnings.push_back(Graph.FindNode(Connection.To)->Describe() + ": its input '" + Connection.Input +
								  "' is not connected: " + Error);
		}
	}
	return Graph;
}

FJson WriteMaterialGraph(const FMaterialGraph& Graph)
{
	FJson Document = FJson::object();
	Document["Format"] = MaterialFormat;
	Document["Version"] = MaterialVersion;
	Document["AlphaMode"] = MaterialAlphaModeNames[static_cast<size_t>(Graph.AlphaMode)];
	Document["Shading"] = MaterialShadingNames[static_cast<size_t>(Graph.Shading)];
	Document["TwoSided"] = Graph.bTwoSided;
	Document["AlphaCutoff"] = Graph.AlphaCutoff;
	Document["Material"] = WriteNodeParts(Graph.Surface, FJson::object());
	FJson& Nodes = Document["Nodes"] = FJson::array();
	for (const FMaterialNode& Node : Graph.Nodes)
	{
		FJson Entry = FJson::object();
		Entry["Id"] = Node.Id;
		Entry["Type"] = Node.Type->Name;
		Nodes.push_back(WriteNodeParts(Node, std::move(Entry)));
	}
	return Document;
}
