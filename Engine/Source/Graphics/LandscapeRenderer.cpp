#include "Graphics/LandscapeRenderer.h"

#include "Core/Log.h"
#include "Graphics/BindingConventions.h"

#include "Landscape_frag.spv.h"

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
constexpr uint32 NumTileSamples = LandscapeTileSamples * LandscapeTileSamples;
constexpr uint32 NumTileVertices = NumTileSamples + 4 * LandscapeTileSamples;
/** Must match FTileConstants in Landscape.frag. */
struct FTileConstants
{
	/** xy: where the tile begins in the landscape, z: metres from sample to sample, w: samples on each side. */
	glm::vec4 Tile;
};

/**
 * How much farther off a level counts than it is: on ground that the sun lies low over, one sees bumps that are much
 * smaller than a pixel by their shade.
 */
constexpr float ErrorScale = 2.0f;

/** The squares on each side of the simple shape that says what a tile hides: those of the simplest level. */
constexpr uint32 OccluderQuads = LandscapeTileQuads >> (NumLandscapeLevels - 1);

/**
 * A shape below all levels of a tile, of a few triangles: each corner is as low as the lowest sample of the squares
 * around it. So whatever it hides the ground hides too, whichever level is drawn.
 */
FMeshGeometry MakeOccluder(const FLandscapeTile& Tile, float Spacing)
{
	constexpr int32 Step = static_cast<int32>(LandscapeTileQuads / OccluderQuads);
	constexpr int32 Side = static_cast<int32>(OccluderQuads) + 1;
	FMeshGeometry Occluder;
	for (int32 Z = 0; Z < Side; ++Z)
	{
		for (int32 X = 0; X < Side; ++X)
		{
			float Lowest = std::numeric_limits<float>::max();
			for (int32 SampleZ = std::max(Z - 1, 0) * Step; SampleZ <= std::min(Z + 1, Side - 1) * Step; ++SampleZ)
			{
				const auto Row = Tile.Heights.begin() + SampleZ * static_cast<int32>(LandscapeTileSamples);
				Lowest = std::min(
					Lowest,
					*std::min_element(Row + std::max(X - 1, 0) * Step, Row + std::min(X + 1, Side - 1) * Step + 1));
			}
			Occluder.Positions.emplace_back(
				static_cast<float>(X * Step) * Spacing, Lowest, static_cast<float>(Z * Step) * Spacing);
		}
	}
	for (int32 Z = 0; Z + 1 < Side; ++Z)
	{
		for (int32 X = 0; X + 1 < Side; ++X)
		{
			const uint32 A = static_cast<uint32>(Z * Side + X);
			const uint32 B = A + 1;
			const uint32 C = A + static_cast<uint32>(Side);
			const uint32 D = C + 1;
			Occluder.Indices.insert(Occluder.Indices.end(), {A, D, B, A, C, D});
		}
	}
	return Occluder;
}
} // namespace

std::unique_ptr<FLandscapeRenderer> FLandscapeRenderer::Create(FRenderDevice& Device)
{
	std::unique_ptr<FLandscapeRenderer> Renderer(new FLandscapeRenderer(Device));
	if (!Renderer->Initialize())
	{
		PP_LOG(Renderer, Error, "Failed to create the landscape shader");
		return nullptr;
	}
	return Renderer;
}

bool FLandscapeRenderer::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	PixelShader = Device.CreateShader(nvrhi::ShaderType::Pixel, Landscape_frag_spv, sizeof(Landscape_frag_spv));

	nvrhi::BindingLayoutDesc LookDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	LookDesc.setRegisterSpaceAndDescriptorSet(1);
	LookDesc.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));
	for (uint32 Slot = 0; Slot < 2 * NumLandscapeLayers; ++Slot)
	{
		LookDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(Slot));
	}
	LookDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	LookLayout = NvDevice->createBindingLayout(LookDesc);

	nvrhi::BindingLayoutDesc TileDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	TileDesc.setRegisterSpaceAndDescriptorSet(2);
	TileDesc.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));
	TileDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(0));
	TileDesc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(1));
	TileDesc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	TileLayout = NvDevice->createBindingLayout(TileDesc);

	nvrhi::SamplerDesc SamplerDesc;
	SamplerDesc.setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Wrap);
	SamplerDesc.maxAnisotropy = 8.0f;
	LayerSampler = NvDevice->createSampler(SamplerDesc);
	SamplerDesc.setAllAddressModes(nvrhi::SamplerAddressMode::Clamp);
	SamplerDesc.maxAnisotropy = 1.0f;
	TileSampler = NvDevice->createSampler(SamplerDesc);
	Uploads = NvDevice->createCommandList();
	return PixelShader && LookLayout && TileLayout && LayerSampler && TileSampler && Uploads;
}

nvrhi::ICommandList& FLandscapeRenderer::GetUploads()
{
	if (!bUploadsAreOpen)
	{
		bUploadsAreOpen = true;
		Uploads->open();
	}
	return *Uploads;
}

nvrhi::BufferHandle FLandscapeRenderer::CreateBuffer(size_t Size, nvrhi::ResourceStates State, const char* DebugName)
{
	nvrhi::BufferDesc Desc;
	Desc.byteSize = Size;
	Desc.isVertexBuffer = State == nvrhi::ResourceStates::VertexBuffer;
	Desc.isIndexBuffer = State == nvrhi::ResourceStates::IndexBuffer;
	Desc.isConstantBuffer = State == nvrhi::ResourceStates::ConstantBuffer;
	Desc.debugName = DebugName;
	Desc.initialState = State;
	Desc.keepInitialState = true;
	return Device.GetDevice()->createBuffer(Desc);
}

void FLandscapeRenderer::Begin()
{
	for (auto& [Id, Ground] : Grounds)
	{
		Ground.bUsed = false;
	}
	for (auto& [Entity, Look] : Looks)
	{
		Look.bUsed = false;
	}
}

void FLandscapeRenderer::End()
{
	if (bUploadsAreOpen)
	{
		bUploadsAreOpen = false;
		Uploads->close();
		Device.GetDevice()->executeCommandList(Uploads);
	}
	std::erase_if(Grounds, [](const auto& Entry) { return !Entry.second.bUsed; });
	std::erase_if(Looks, [](const auto& Entry) { return !Entry.second.bUsed; });
}

const std::vector<FLandscapeTileDraw>& FLandscapeRenderer::Prepare(FLandscapeId Id,
																   const std::shared_ptr<const FLandscape>& Landscape)
{
	FGround& Ground = Grounds[Id];
	Ground.bUsed = true;
	if (Ground.Source == Landscape)
	{
		return Ground.Draws;
	}
	const FLandscapeSize& Size = Landscape->GetSize();
	if (Ground.Source == nullptr || Ground.Source->GetSize() != Size)
	{
		Ground.Tiles.clear();
		Ground.Draws.clear();
		for (uint32 Z = 0; Z < Size.TilesZ; ++Z)
		{
			for (uint32 X = 0; X < Size.TilesX; ++X)
			{
				const glm::vec2 Origin = Landscape->GetTileOrigin(X, Z);
				FTile& Tile = *Ground.Tiles.emplace_back(std::make_unique<FTile>());
				if (!CreateTile(Size, Origin, Tile))
				{
					PP_LOG(Renderer, Error, "Cannot make the buffers of a landscape: it is not drawn");
					Ground.Tiles.clear();
					Ground.Draws.clear();
					// Not tried again until it changes.
					Ground.Source = Landscape;
					return Ground.Draws;
				}
				Ground.Draws.push_back({&Tile.Mesh, Tile.Set, glm::vec3(Origin.x, 0.0f, Origin.y)});
			}
		}
	}
	else if (Ground.Tiles.empty())
	{
		return Ground.Draws;
	}
	Ground.Source = Landscape;
	for (size_t Index = 0; Index < Ground.Tiles.size(); ++Index)
	{
		FTile& Tile = *Ground.Tiles[Index];
		const std::shared_ptr<const FLandscapeTile>& Source =
			Landscape->GetTile(static_cast<uint32>(Index) % Size.TilesX, static_cast<uint32>(Index) / Size.TilesX);
		if (Tile.Source != Source)
		{
			Tile.Source = Source;
			UploadTile(Size, Tile);
		}
	}
	return Ground.Draws;
}

bool FLandscapeRenderer::CreateTile(const FLandscapeSize& Size, const glm::vec2& Origin, FTile& Tile)
{
	const auto& Levels = GetLandscapeTileIndices();
	if (!IndexBuffer)
	{
		std::vector<uint32> Indices;
		for (const std::vector<uint32>& Level : Levels)
		{
			Indices.insert(Indices.end(), Level.begin(), Level.end());
		}
		IndexBuffer =
			CreateBuffer(Indices.size() * sizeof(uint32), nvrhi::ResourceStates::IndexBuffer, "Landscape Indices");
		if (!IndexBuffer)
		{
			return false;
		}
		GetUploads().writeBuffer(IndexBuffer, Indices.data(), Indices.size() * sizeof(uint32));
	}
	Tile.Mesh.IndexBuffer = IndexBuffer;
	Tile.Mesh.VertexBuffer =
		CreateBuffer(NumTileVertices * sizeof(FVertex), nvrhi::ResourceStates::VertexBuffer, "Landscape Vertices");
	Tile.Mesh.bGeometryIsInside = true;
	uint32 FirstIndex = 0;
	for (const std::vector<uint32>& Level : Levels)
	{
		const uint32 NumIndices = static_cast<uint32>(Level.size());
		Tile.Mesh.Levels.push_back({FirstIndex, NumIndices, 0.0f, {}});
		FirstIndex += NumIndices;
	}

	nvrhi::TextureDesc TextureDesc;
	TextureDesc.width = LandscapeTileSamples;
	TextureDesc.height = LandscapeTileSamples;
	TextureDesc.initialState = nvrhi::ResourceStates::ShaderResource;
	TextureDesc.keepInitialState = true;
	TextureDesc.format = nvrhi::Format::RG16_FLOAT;
	TextureDesc.debugName = "Landscape Normals";
	Tile.Normals = Device.GetDevice()->createTexture(TextureDesc);
	TextureDesc.format = nvrhi::Format::RGBA8_UNORM;
	TextureDesc.debugName = "Landscape Layers";
	Tile.Layers = Device.GetDevice()->createTexture(TextureDesc);
	Tile.Constants =
		CreateBuffer(sizeof(FTileConstants), nvrhi::ResourceStates::ConstantBuffer, "Landscape Tile Constants");
	if (!Tile.Mesh.VertexBuffer || !Tile.Normals || !Tile.Layers || !Tile.Constants)
	{
		return false;
	}
	const FTileConstants Constants{glm::vec4(Origin, Size.Spacing, static_cast<float>(LandscapeTileSamples))};
	GetUploads().writeBuffer(Tile.Constants, &Constants, sizeof(Constants));

	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, Tile.Constants));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(0, Tile.Normals));
	SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(1, Tile.Layers));
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, TileSampler));
	Tile.Set = Device.GetDevice()->createBindingSet(SetDesc, TileLayout);
	return Tile.Set != nullptr;
}

void FLandscapeRenderer::UploadTile(const FLandscapeSize& Size, FTile& Tile)
{
	const FLandscapeTile& Source = *Tile.Source;
	const float Skirt = GetLandscapeSkirtDepth(Source, Size.Spacing);
	std::vector<FVertex> Vertices(NumTileVertices);
	std::vector<uint32> Normals(NumTileSamples);
	for (uint32 Index = 0; Index < NumTileVertices; ++Index)
	{
		const bool bSkirt = Index >= NumTileSamples;
		const uint32 Sample = bSkirt ? GetLandscapeSkirtSample(Index - NumTileSamples) : Index;
		const glm::vec2 Place = glm::vec2(Sample % LandscapeTileSamples, Sample / LandscapeTileSamples) * Size.Spacing;
		FVertex& Vertex = Vertices[Index];
		Vertex.Position = glm::vec3(Place.x, Source.Heights[Sample] - (bSkirt ? Skirt : 0.0f), Place.y);
		Vertex.Normal = Source.Normals[Sample];
		Vertex.UV = Place;
		Vertex.Tangent = glm::vec4(1.0f, 0.0f, 0.0f, 1.0f);
		if (!bSkirt)
		{
			Normals[Sample] = glm::packHalf2x16(glm::vec2(Vertex.Normal.x, Vertex.Normal.z));
		}
	}
	GetUploads().writeBuffer(Tile.Mesh.VertexBuffer, Vertices.data(), Vertices.size() * sizeof(FVertex));
	constexpr size_t RowPitch = LandscapeTileSamples * sizeof(uint32);
	GetUploads().writeTexture(Tile.Normals, 0, 0, Normals.data(), RowPitch);
	GetUploads().writeTexture(Tile.Layers, 0, 0, Source.Layers.data(), RowPitch);

	const float Width = static_cast<float>(LandscapeTileQuads) * Size.Spacing;
	Tile.Mesh.Bounds = FBounds{glm::vec3(0.0f, Source.MinHeight, 0.0f), glm::vec3(Width, Source.MaxHeight, Width)};
	Tile.Mesh.Geometry = MakeOccluder(Source, Size.Spacing);
	for (uint32 Level = 0; Level < NumLandscapeLevels; ++Level)
	{
		Tile.Mesh.Levels[Level].Error = ErrorScale * Source.Errors[Level];
	}
}

nvrhi::IBindingSet*
FLandscapeRenderer::PrepareLook(FEntity Entity, const FLandscapeComponent& Component, const FTextureSource& Textures)
{
	FLookConstants Values;
	FLookTextures Found;
	for (uint32 Index = 0; Index < NumLandscapeLayers; ++Index)
	{
		const FLandscapeLayer& Layer = Component.Layers[Index];
		Values.Colors[Index] = glm::vec4(glm::max(Layer.Color, glm::vec3(0.0f)), Layer.Roughness);
		Values.TexturesPerMetre[static_cast<glm::length_t>(Index)] = 1.0f / std::max(Layer.TextureSize, 0.01f);
		Found[Index] = Textures(Layer.TextureId, false);
		Found[NumLandscapeLayers + Index] = Textures(Layer.NormalTextureId, true);
	}
	FLook& Look = Looks[Entity];
	Look.bUsed = true;
	if (!Look.Constants)
	{
		Look.Constants =
			CreateBuffer(sizeof(FLookConstants), nvrhi::ResourceStates::ConstantBuffer, "Landscape Look Constants");
		if (!Look.Constants)
		{
			return nullptr;
		}
		GetUploads().writeBuffer(Look.Constants, &Values, sizeof(Values));
		Look.Values = Values;
	}
	if (Look.Values != Values)
	{
		GetUploads().writeBuffer(Look.Constants, &Values, sizeof(Values));
		Look.Values = Values;
	}
	if (!Look.Set || Look.Textures != Found)
	{
		nvrhi::BindingSetDesc SetDesc;
		SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, Look.Constants));
		for (uint32 Slot = 0; Slot < Found.size(); ++Slot)
		{
			const bool bColor = Slot < NumLandscapeLayers;
			SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(
				Slot, Found[Slot], bColor ? nvrhi::Format::UNKNOWN : nvrhi::Format::RGBA8_UNORM));
		}
		SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, LayerSampler));
		Look.Set = Device.GetDevice()->createBindingSet(SetDesc, LookLayout);
		Look.Textures = Found;
	}
	return Look.Set;
}
