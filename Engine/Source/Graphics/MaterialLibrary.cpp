#include "Graphics/MaterialLibrary.h"

#include "Core/Log.h"
#include "Graphics/BindingConventions.h"
#include "Graphics/MaterialInterface.h"

#include <algorithm>

namespace
{
using FMaterialConstants = std::array<glm::vec4, MaxMaterialValues>;
static_assert(sizeof(FMaterialConstants) == 1024, "Must match FMaterialValues in MaterialNodes.glsl");
} // namespace

std::unique_ptr<FMaterialLibrary> FMaterialLibrary::Create(FRenderDevice& Device, nvrhi::ISampler* Sampler)
{
	std::unique_ptr<FMaterialLibrary> Library(new FMaterialLibrary(Device, Sampler));
	nvrhi::BindingLayoutDesc Desc = MakeBindingLayoutDesc(nvrhi::ShaderType::Pixel);
	Desc.setRegisterSpaceAndDescriptorSet(1);
	Desc.addItem(nvrhi::BindingLayoutItem::ConstantBuffer(0));
	for (uint32 Slot = 0; Slot < MaxMaterialTextures; ++Slot)
	{
		Desc.addItem(nvrhi::BindingLayoutItem::Texture_SRV(Slot));
	}
	Desc.addItem(nvrhi::BindingLayoutItem::Sampler(0));
	Library->Layout = Device.GetDevice()->createBindingLayout(Desc);
	return Library->Layout ? std::move(Library) : nullptr;
}

FMaterialId FMaterialLibrary::Add(const FMaterialInstance& Instance,
								  std::span<nvrhi::ITexture* const> Textures,
								  nvrhi::ICommandList& CommandList)
{
	Materials.push_back(Make(Instance, Textures, CommandList));
	return static_cast<FMaterialId>(Materials.size() - 1);
}

std::optional<uint32> FMaterialLibrary::Replace(FMaterialId Id,
												const FMaterialInstance& Instance,
												std::span<nvrhi::ITexture* const> Textures,
												nvrhi::ICommandList& CommandList)
{
	// The new one first, so that a program they share stays.
	FGpuMaterial Material = Make(Instance, Textures, CommandList);
	const uint32 OldProgram = Materials[Id].Program;
	Materials[Id] = std::move(Material);
	return OldProgram != 0 && LetGoOfProgram(OldProgram) ? std::optional(OldProgram) : std::nullopt;
}

const FGpuMaterial* FMaterialLibrary::Find(FMaterialId Id) const
{
	return Id < Materials.size() ? &Materials[Id] : nullptr;
}

nvrhi::IShader* FMaterialLibrary::GetShader(uint32 Program, EMaterialShader Shader) const
{
	return Programs[Program - 1].Shaders[static_cast<size_t>(Shader)];
}

FGpuMaterial FMaterialLibrary::Make(const FMaterialInstance& Instance,
									std::span<nvrhi::ITexture* const> Textures,
									nvrhi::ICommandList& CommandList)
{
	FGpuMaterial Material;
	if (Instance.Material == nullptr)
	{
		return Material;
	}
	const uint32 Program = TakeProgram(*Instance.Material);
	if (Program == 0)
	{
		return Material;
	}

	FMaterialConstants Constants{};
	std::copy_n(Instance.Values.begin(),
				std::min(Instance.Values.size(), static_cast<size_t>(MaxMaterialValues)),
				Constants.begin());
	nvrhi::BufferDesc BufferDesc;
	BufferDesc.byteSize = sizeof(Constants);
	BufferDesc.isConstantBuffer = true;
	BufferDesc.debugName = "Material Values";
	BufferDesc.initialState = nvrhi::ResourceStates::ConstantBuffer;
	BufferDesc.keepInitialState = true;
	const nvrhi::BufferHandle Values = Device.GetDevice()->createBuffer(BufferDesc);
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::ConstantBuffer(0, Values));
	for (uint32 Slot = 0; Slot < MaxMaterialTextures; ++Slot)
	{
		// The layout has them all, so those that the material does not have get one that it has.
		const bool bUsed = Slot < Instance.Material->Textures.size();
		const bool bColor = !bUsed || Instance.Material->Textures[Slot].Kind == EMaterialTextureKind::Color;
		SetDesc.addItem(nvrhi::BindingSetItem::Texture_SRV(
			Slot, Textures[bUsed ? Slot : 0], bColor ? nvrhi::Format::UNKNOWN : nvrhi::Format::RGBA8_UNORM));
	}
	SetDesc.addItem(nvrhi::BindingSetItem::Sampler(0, Sampler));
	Material.Set = Values ? Device.GetDevice()->createBindingSet(SetDesc, Layout) : nullptr;
	if (!Material.Set)
	{
		PP_LOG(Renderer, Error, "Failed to create the resources of a material");
		LetGoOfProgram(Program);
		return Material;
	}
	CommandList.writeBuffer(Values, Constants.data(), sizeof(Constants));
	Material.Source = Instance.Material;
	Material.Program = Program;
	return Material;
}

uint32 FMaterialLibrary::TakeProgram(const FCompiledMaterial& Material)
{
	if (Material.InterfaceId != GetMaterialInterfaceId())
	{
		PP_LOG(Renderer, Warning, "A material was compiled for another version of the engine: compile it again");
		return 0;
	}
	const auto Known = std::find_if(Programs.begin(),
									Programs.end(),
									[&Material](const FProgram& Program)
									{ return Program.NumMaterials > 0 && Program.SourceId == Material.SourceId; });
	if (Known != Programs.end())
	{
		++Known->NumMaterials;
		return static_cast<uint32>(Known - Programs.begin()) + 1;
	}
	FProgram Program;
	Program.SourceId = Material.SourceId;
	Program.NumMaterials = 1;
	for (size_t Index = 0; Index < NumMaterialShaders; ++Index)
	{
		const std::vector<uint32>& Code = Material.Shaders[Index];
		const bool bNeeded =
			Index == static_cast<size_t>(EMaterialShader::Color) || Material.AlphaMode != EAlphaMode::Opaque;
		if (!Code.empty())
		{
			Program.Shaders[Index] =
				Device.CreateShader(nvrhi::ShaderType::Pixel, Code.data(), Code.size() * sizeof(uint32));
		}
		if (bNeeded && !Program.Shaders[Index])
		{
			PP_LOG(Renderer, Warning, "A material has shaders that cannot be used");
			return 0;
		}
	}
	const auto Free =
		std::find_if(Programs.begin(), Programs.end(), [](const FProgram& Other) { return Other.NumMaterials == 0; });
	if (Free != Programs.end())
	{
		*Free = std::move(Program);
		return static_cast<uint32>(Free - Programs.begin()) + 1;
	}
	Programs.push_back(std::move(Program));
	return static_cast<uint32>(Programs.size());
}

bool FMaterialLibrary::LetGoOfProgram(uint32 Program)
{
	FProgram& Known = Programs[Program - 1];
	--Known.NumMaterials;
	if (Known.NumMaterials == 0)
	{
		Known.Shaders = {};
		return true;
	}
	return false;
}
