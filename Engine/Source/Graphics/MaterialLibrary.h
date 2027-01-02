#pragma once

#include "Core/Components.h"
#include "Core/Material.h"
#include "Graphics/RenderDevice.h"

#include <nvrhi/nvrhi.h>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <vector>

/** A material from the Material Editor as FRenderer draws with it. */
struct FGpuMaterial
{
	/** Null for one that cannot be drawn with: its meshes get a colour that nobody overlooks. */
	std::shared_ptr<const FCompiledMaterial> Source;
	/** Which of FMaterialLibrary's programs has its shaders; 0 for none. */
	uint32 Program = 0;
	/** Binding set 1 of every pass that runs its shaders. */
	nvrhi::BindingSetHandle Set;
};

/**
 * The materials that FRenderer has from graphs (Core/Material.h). Materials with the same shaders, such as the children
 * of one graph, share a program, and so the pipelines that FRenderer makes of it.
 */
class FMaterialLibrary
{
public:
	/** Returns nullptr if the binding layout cannot be created. Sampler is for all their textures. */
	static std::unique_ptr<FMaterialLibrary> Create(FRenderDevice& Device, nvrhi::ISampler* Sampler);

	/**
	 * Adds a material, with a texture for each of its FCompiledMaterial::Textures, and records the upload of its
	 * numbers into an open command list. One that has no shaders, or none that fit this renderer, is added too, after
	 * logging why, so that a scene keeps its reference.
	 */
	FMaterialId Add(const FMaterialInstance& Instance,
					std::span<nvrhi::ITexture* const> Textures,
					nvrhi::ICommandList& CommandList);

	/** Makes another one of a material. Returns the program that no material has any more, if there is one. */
	std::optional<uint32> Replace(FMaterialId Id,
								  const FMaterialInstance& Instance,
								  std::span<nvrhi::ITexture* const> Textures,
								  nvrhi::ICommandList& CommandList);

	/** Null if there is none. Valid until the next one is added. */
	const FGpuMaterial* Find(FMaterialId Id) const;
	uint32 GetNum() const { return static_cast<uint32>(Materials.size()); }

	nvrhi::IShader* GetShader(uint32 Program, EMaterialShader Shader) const;
	nvrhi::IBindingLayout* GetLayout() const { return Layout; }

private:
	struct FProgram
	{
		uint64 SourceId = 0;
		std::array<nvrhi::ShaderHandle, NumMaterialShaders> Shaders;
		uint32 NumMaterials = 0;
	};

	FMaterialLibrary(FRenderDevice& InDevice, nvrhi::ISampler* InSampler) : Device(InDevice), Sampler(InSampler) {}

	FGpuMaterial Make(const FMaterialInstance& Instance,
					  std::span<nvrhi::ITexture* const> Textures,
					  nvrhi::ICommandList& CommandList);
	/** The program for a material, for one more that has it; 0 if its shaders cannot be used. */
	uint32 TakeProgram(const FCompiledMaterial& Material);
	/** For one less. Returns whether that was the last one. */
	bool LetGoOfProgram(uint32 Program);

	FRenderDevice& Device;
	nvrhi::SamplerHandle Sampler;
	nvrhi::BindingLayoutHandle Layout;
	std::vector<FGpuMaterial> Materials;
	/** The first is program 1. */
	std::vector<FProgram> Programs;
};
