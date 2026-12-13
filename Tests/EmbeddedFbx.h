#pragma once

#include "Core/CoreTypes.h"

#include <string>
#include <string_view>
#include <vector>

/** A texture of a test model: connected to a material property, with an image inside the file when it has Data. */
struct FTestFbxTexture
{
	/** The material property it is connected to, such as "DiffuseColor". */
	std::string Property;
	/** The texture's own name in the file. */
	std::string Name;
	/** The image file it names, with backslashes as FBX files have them, or empty. */
	std::string File;
	std::vector<uint8> Data;
};

inline std::string EncodeBase64(const std::vector<uint8>& Data)
{
	constexpr std::string_view Digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string Text;
	for (size_t First = 0; First < Data.size(); First += 3)
	{
		const size_t NumBytes = Data.size() - First < 3 ? Data.size() - First : 3;
		uint32 Bits = 0;
		for (size_t Byte = 0; Byte < 3; ++Byte)
		{
			Bits = Bits << 8 | (Byte < NumBytes ? uint32{Data[First + Byte]} : 0u);
		}
		for (size_t Digit = 0; Digit < 4; ++Digit)
		{
			Text += Digit <= NumBytes ? Digits[(Bits >> (18 - 6 * Digit)) & 63] : '=';
		}
	}
	return Text;
}

/** The kind of material a test model has, which decides what its properties are called. */
enum class ETestFbxMaterial
{
	/** FBX's own: "DiffuseColor", "NormalMap" and so on. */
	Phong,
	/** 3ds Max's glTF material: "3dsMax|main|metalnessMap", "3dsMax|main|ambientOcclusionMap" and so on. */
	Gltf,
};

/**
 * An ASCII FBX file in metres with +Y up: a 1 m quad facing +Z called "Board", with texture coordinates, and one
 * material, "Paint", with the given textures. Properties are more lines for the material's properties.
 */
inline std::string MakeTexturedFbx(const std::vector<FTestFbxTexture>& Textures,
								   ETestFbxMaterial Material = ETestFbxMaterial::Phong,
								   std::string_view Properties = {})
{
	std::string Objects = R"(; FBX 7.4.0 project file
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
	Geometry: 100, "Geometry::Board", "Mesh" {
		Vertices: *12 {
			a: -0.5,-0.5,0,0.5,-0.5,0,0.5,0.5,0,-0.5,0.5,0
		}
		PolygonVertexIndex: *4 {
			a: 0,1,2,-4
		}
		GeometryVersion: 124
		LayerElementUV: 0 {
			Version: 101
			Name: "UVMap"
			MappingInformationType: "ByPolygonVertex"
			ReferenceInformationType: "Direct"
			UV: *8 {
				a: 0,0,1,0,1,1,0,1
			}
		}
		Layer: 0 {
			Version: 100
			LayerElement:  {
				Type: "LayerElementUV"
				TypedIndex: 0
			}
		}
	}
	Model: 200, "Model::Board", "Mesh" {
		Version: 232
	}
	Material: 300, "Material::Paint", "" {
		Version: 102
)";
	// 3ds Max materials are recognised by their class ids.
	Objects += Material == ETestFbxMaterial::Gltf ? R"(		ShadingModel: "unknown"
		Properties70:  {
			P: "3dsMax|ClassIDa", "int", "Integer", "",943849874
			P: "3dsMax|ClassIDb", "int", "Integer", "",1174294043
)"
												  : R"(		ShadingModel: "phong"
		Properties70:  {
			P: "DiffuseColor", "Color", "", "A",0.5,0.5,0.5
)";
	Objects += Properties;
	Objects += "\t\t}\n\t}\n";
	std::string Connections = R"(}
Connections:  {
	C: "OO",200,0
	C: "OO",100,200
	C: "OO",300,200
)";
	for (size_t Index = 0; Index < Textures.size(); ++Index)
	{
		const FTestFbxTexture& Texture = Textures[Index];
		const std::string TextureId = std::to_string(400 + Index);
		const std::string VideoId = std::to_string(500 + Index);
		const std::string Files = Texture.File.empty() ? std::string()
													   : "\t\tFileName: \"C:\\Art\\" + Texture.File +
															 "\"\n\t\tRelativeFilename: \"" + Texture.File + "\"\n";
		Objects += "\tTexture: " + TextureId + ", \"Texture::" + Texture.Name +
				   "\", \"\" {\n\t\tType: \"TextureVideoClip\"\n" + Files + "\t}\n";
		Connections += "\tC: \"OP\"," + TextureId + ",300, \"" + Texture.Property + "\"\n";
		if (!Texture.Data.empty())
		{
			Objects += "\tVideo: " + VideoId + ", \"Video::" + Texture.Name + "\", \"Clip\" {\n\t\tType: \"Clip\"\n" +
					   Files + "\t\tContent: ,\n\t\t\t\"" + EncodeBase64(Texture.Data) + "\"\n\t}\n";
			Connections += "\tC: \"OO\"," + VideoId + "," + TextureId + "\n";
		}
	}
	return Objects + Connections + "}\n";
}
