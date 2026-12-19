#pragma once

#include "Core/CoreTypes.h"

#include <glm/glm.hpp>

#include <cmath>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

/** A bone of a test model, without rotation or scale. */
struct FTestFbxBone
{
	std::string Name;
	/** Index of the bone it hangs from, before it in the list, or -1. */
	int32 Parent = -1;
	/** From its parent. */
	glm::vec3 Position{0.0f};
};

struct FTestFbxMesh
{
	std::string Name;
	std::vector<glm::vec3> Vertices;
	/** Four vertices each, counter clockwise. */
	std::vector<glm::ivec4> Quads;
	/** The bones each vertex follows, with their weights. Empty for a mesh that is not skinned. */
	std::vector<std::vector<std::pair<int32, float>>> Weights;
	/** The bone its node hangs from, or -1. */
	int32 Parent = -1;
};

struct FTestFbxKey
{
	double Time = 0.0;
	glm::vec3 Value{0.0f};
};

/** Keys of one property of a bone or a mesh's node, joined by straight lines. */
struct FTestFbxCurve
{
	std::string Node;
	/** "Lcl Translation", "Lcl Rotation" (degrees) or "Lcl Scaling". */
	std::string Property;
	std::vector<FTestFbxKey> Keys;
};

struct FTestFbxAnimation
{
	std::string Name;
	double Duration = 0.0;
	std::vector<FTestFbxCurve> Curves;
};

/** Writes ASCII FBX files with bones, skinned meshes and animations, in metres with +Y up. */
class FTestFbxWriter
{
public:
	static std::string Write(const std::vector<FTestFbxBone>& Bones,
							 const std::vector<FTestFbxMesh>& Meshes,
							 const std::vector<FTestFbxAnimation>& Animations)
	{
		FTestFbxWriter Writer;
		Writer.AddBones(Bones);
		for (const FTestFbxMesh& Mesh : Meshes)
		{
			Writer.AddMesh(Mesh);
		}
		for (const FTestFbxAnimation& Animation : Animations)
		{
			Writer.AddAnimation(Animation);
		}
		return Header + Writer.Objects + "}\nConnections:  {\n" + Writer.Connections + "}\n";
	}

private:
	static constexpr double TicksPerSecond = 46186158000.0;
	inline static const std::string Header = R"(; FBX 7.4.0 project file
FBXHeaderExtension:  {
	FBXHeaderVersion: 1003
	FBXVersion: 7400
	Creator: "Polygon Pounder tests"
}
GlobalSettings:  {
	Version: 1000
	Properties70:  {
		P: "UpAxis", "int", "Integer", "",1
		P: "UpAxisSign", "int", "Integer", "",1
		P: "FrontAxis", "int", "Integer", "",2
		P: "FrontAxisSign", "int", "Integer", "",1
		P: "CoordAxis", "int", "Integer", "",0
		P: "CoordAxisSign", "int", "Integer", "",1
		P: "UnitScaleFactor", "double", "Number", "",100
	}
}
Objects:  {
)";

	static std::string ToText(double Value)
	{
		char Text[64];
		std::snprintf(Text, sizeof(Text), "%.9g", Value);
		return Text;
	}

	static std::string ToTicks(double Seconds) { return std::to_string(std::llround(Seconds * TicksPerSecond)); }

	template <typename T, typename TToText>
	static std::string MakeArray(const std::string& Name, const std::vector<T>& Values, TToText&& ValueToText)
	{
		std::string Text = "\t\t" + Name + ": *" + std::to_string(Values.size()) + " {\n\t\t\ta: ";
		for (size_t Index = 0; Index < Values.size(); ++Index)
		{
			Text += (Index > 0 ? "," : "") + ValueToText(Values[Index]);
		}
		return Text + "\n\t\t}\n";
	}

	static std::string MakeArray(const std::string& Name, const std::vector<double>& Values)
	{
		return MakeArray(Name, Values, [](double Value) { return ToText(Value); });
	}

	static std::string MakeArray(const std::string& Name, const std::vector<int32>& Values)
	{
		return MakeArray(Name, Values, [](int32 Value) { return std::to_string(Value); });
	}

	static std::vector<double> MakeTranslation(const glm::vec3& Offset)
	{
		return {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, Offset.x, Offset.y, Offset.z, 1};
	}

	std::string NewId() { return std::to_string(NextId++); }

	void Connect(const std::string& Child, const std::string& Parent, const std::string& Property = {})
	{
		Connections += Property.empty() ? "\tC: \"OO\"," + Child + "," + Parent + "\n"
										: "\tC: \"OP\"," + Child + "," + Parent + ", \"" + Property + "\"\n";
	}

	std::string AddNode(const std::string& Name, const char* Type, const glm::vec3& Position, const std::string& Parent)
	{
		const std::string Id = NewId();
		Objects += "\tModel: " + Id + ", \"Model::" + Name + "\", \"" + Type +
				   "\" {\n\t\tVersion: 232\n\t\tProperties70:  {\n\t\t\tP: \"Lcl Translation\", \"Lcl "
				   "Translation\", \"\", \"A\"," +
				   ToText(Position.x) + "," + ToText(Position.y) + "," + ToText(Position.z) + "\n\t\t}\n\t}\n";
		Connect(Id, Parent);
		Nodes.emplace_back(Name, Id);
		return Id;
	}

	void AddBones(const std::vector<FTestFbxBone>& Bones)
	{
		for (const FTestFbxBone& Bone : Bones)
		{
			const bool bTop = Bone.Parent < 0;
			const size_t Parent = static_cast<size_t>(bTop ? 0 : Bone.Parent);
			const std::string Id =
				AddNode(Bone.Name, "LimbNode", Bone.Position, bTop ? std::string("0") : BoneIds[Parent]);
			const std::string Attribute = NewId();
			Objects += "\tNodeAttribute: " + Attribute +
					   ", \"NodeAttribute::\", \"LimbNode\" {\n\t\tTypeFlags: \"Skeleton\"\n\t}\n";
			Connect(Attribute, Id);
			BonePositions.push_back(Bone.Position + (bTop ? glm::vec3(0.0f) : BonePositions[Parent]));
			BoneIds.push_back(Id);
		}
	}

	void AddMesh(const FTestFbxMesh& Mesh)
	{
		const std::string Geometry = NewId();
		std::vector<double> Positions;
		for (const glm::vec3& Vertex : Mesh.Vertices)
		{
			Positions.insert(Positions.end(), {Vertex.x, Vertex.y, Vertex.z});
		}
		std::vector<int32> Indices;
		for (const glm::ivec4& Quad : Mesh.Quads)
		{
			Indices.insert(Indices.end(), {Quad.x, Quad.y, Quad.z, -Quad.w - 1});
		}
		Objects += "\tGeometry: " + Geometry + ", \"Geometry::" + Mesh.Name + "\", \"Mesh\" {\n" +
				   MakeArray("Vertices", Positions) + MakeArray("PolygonVertexIndex", Indices) +
				   "\t\tGeometryVersion: 124\n\t}\n";
		Connect(Geometry,
				AddNode(Mesh.Name,
						"Mesh",
						glm::vec3(0.0f),
						Mesh.Parent < 0 ? std::string("0") : BoneIds[static_cast<size_t>(Mesh.Parent)]));
		if (Mesh.Weights.empty())
		{
			return;
		}
		const std::string Skin = NewId();
		Objects += "\tDeformer: " + Skin + ", \"Deformer::\", \"Skin\" {\n\t\tVersion: 101\n\t}\n";
		Connect(Skin, Geometry);
		for (size_t Bone = 0; Bone < BoneIds.size(); ++Bone)
		{
			std::vector<int32> Vertices;
			std::vector<double> Weights;
			for (size_t Vertex = 0; Vertex < Mesh.Weights.size(); ++Vertex)
			{
				for (const auto& [Follows, Weight] : Mesh.Weights[Vertex])
				{
					if (static_cast<size_t>(Follows) == Bone)
					{
						Vertices.push_back(static_cast<int32>(Vertex));
						Weights.push_back(Weight);
					}
				}
			}
			if (Vertices.empty())
			{
				continue;
			}
			const std::string Cluster = NewId();
			Objects += "\tDeformer: " + Cluster + ", \"SubDeformer::\", \"Cluster\" {\n\t\tVersion: 100\n" +
					   MakeArray("Indexes", Vertices) + MakeArray("Weights", Weights) +
					   MakeArray("Transform", MakeTranslation(-BonePositions[Bone])) +
					   MakeArray("TransformLink", MakeTranslation(BonePositions[Bone])) + "\t}\n";
			Connect(Cluster, Skin);
			Connect(BoneIds[Bone], Cluster);
		}
	}

	void AddAnimation(const FTestFbxAnimation& Animation)
	{
		const std::string Stack = NewId();
		const std::string Layer = NewId();
		Objects += "\tAnimationStack: " + Stack + ", \"AnimStack::" + Animation.Name +
				   "\", \"\" {\n\t\tProperties70:  {\n\t\t\tP: \"LocalStart\", \"KTime\", \"Time\", \"\",0\n\t\t\tP: "
				   "\"LocalStop\", \"KTime\", \"Time\", \"\"," +
				   ToTicks(Animation.Duration) + "\n\t\t}\n\t}\n\tAnimationLayer: " + Layer +
				   ", \"AnimLayer::BaseLayer\", \"\" {\n\t}\n";
		Connect(Layer, Stack);
		for (const FTestFbxCurve& Curve : Animation.Curves)
		{
			const std::string Node = NewId();
			Objects +=
				"\tAnimationCurveNode: " + Node + ", \"AnimCurveNode::" + Curve.Property[4] + "\", \"\" {\n\t}\n";
			Connect(Node, Layer);
			for (const auto& [Name, Id] : Nodes)
			{
				if (Name == Curve.Node)
				{
					Connect(Node, Id, Curve.Property);
				}
			}
			for (int32 Axis = 0; Axis < 3; ++Axis)
			{
				const std::string AxisCurve = NewId();
				std::vector<double> Values;
				for (const FTestFbxKey& Key : Curve.Keys)
				{
					Values.push_back(Key.Value[Axis]);
				}
				// Flags 4 is a straight line to the next key.
				Objects += "\tAnimationCurve: " + AxisCurve + ", \"AnimCurve::\", \"\" {\n\t\tKeyVer: 4008\n" +
						   MakeArray("KeyTime", Curve.Keys, [](const FTestFbxKey& Key) { return ToTicks(Key.Time); }) +
						   MakeArray("KeyValueFloat", Values) + MakeArray("KeyAttrFlags", std::vector<int32>{4}) +
						   MakeArray("KeyAttrDataFloat", std::vector<double>{0, 0, 0, 0}) +
						   MakeArray("KeyAttrRefCount", std::vector<int32>{static_cast<int32>(Curve.Keys.size())}) +
						   "\t}\n";
				Connect(AxisCurve, Node, std::string("d|") + "XYZ"[Axis]);
			}
		}
	}

	std::string Objects;
	std::string Connections;
	/** Every node's name and id. */
	std::vector<std::pair<std::string, std::string>> Nodes;
	std::vector<std::string> BoneIds;
	/** In the model. */
	std::vector<glm::vec3> BonePositions;
	int64 NextId = 100;
};

/**
 * A pole of two bones, 2 m high and 0.4 m wide, facing +Z: "Base" at its foot and "Tip" in its middle, at a height of
 * 1 m. Its mesh, "Pole", follows Base below and Tip above; the middle follows both alike. "Flag", a 0.4 m square, hangs
 * from Tip without a skin. Its animations are a second long: "Bend" turns Tip by 90 degrees to +X, as a straight line
 * would fall, and "Slide" moves Base by 2 m along +X.
 */
inline std::string MakePoleFbx()
{
	const std::vector<FTestFbxBone> Bones = {{"Base", -1, glm::vec3(0.0f)}, {"Tip", 0, glm::vec3(0.0f, 1.0f, 0.0f)}};
	FTestFbxMesh Pole;
	Pole.Name = "Pole";
	for (int32 Row = 0; Row < 3; ++Row)
	{
		const float Height = static_cast<float>(Row);
		Pole.Vertices.insert(Pole.Vertices.end(), {glm::vec3(-0.2f, Height, 0.0f), glm::vec3(0.2f, Height, 0.0f)});
		const std::vector<std::pair<int32, float>> Weights =
			Row == 1 ? std::vector<std::pair<int32, float>>{{0, 0.5f}, {1, 0.5f}}
					 : std::vector<std::pair<int32, float>>{{Row == 0 ? 0 : 1, 1.0f}};
		Pole.Weights.insert(Pole.Weights.end(), 2, Weights);
	}
	Pole.Quads = {{0, 1, 3, 2}, {2, 3, 5, 4}};
	FTestFbxMesh Flag;
	Flag.Name = "Flag";
	Flag.Vertices = {{0.2f, 0.6f, 0.0f}, {0.6f, 0.6f, 0.0f}, {0.6f, 1.0f, 0.0f}, {0.2f, 1.0f, 0.0f}};
	Flag.Quads = {{0, 1, 2, 3}};
	Flag.Parent = 1;
	const std::vector<FTestFbxAnimation> Animations = {
		{"Bend", 1.0, {{"Tip", "Lcl Rotation", {{0.0, glm::vec3(0.0f)}, {1.0, glm::vec3(0.0f, 0.0f, -90.0f)}}}}},
		{"Slide", 1.0, {{"Base", "Lcl Translation", {{0.0, glm::vec3(0.0f)}, {1.0, glm::vec3(2.0f, 0.0f, 0.0f)}}}}},
	};
	return FTestFbxWriter::Write(Bones, {Pole, Flag}, Animations);
}
