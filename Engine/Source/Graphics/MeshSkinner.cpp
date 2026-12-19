#include "Graphics/MeshSkinner.h"

#include "Core/Log.h"
#include "Core/Scene.h"
#include "Graphics/BindingConventions.h"

#include "Skinning_comp.spv.h"

#include <algorithm>
#include <cstddef>

namespace
{
// Must match the FSkinning push constant block in Skinning.comp.
struct FSkinningConstants
{
	uint32 FirstVertex;
	uint32 NumVertices;
	uint32 FirstOutput;
	uint32 FirstBone;
};

// What Skinning.comp takes for granted.
static_assert(sizeof(FVertex) == 48 && offsetof(FVertex, Normal) == 12 && offsetof(FVertex, UV) == 24 &&
				  offsetof(FVertex, Tangent) == 32,
			  "FVertex must match what Skinning.comp reads and writes");
static_assert(sizeof(FSkinWeights) == 24 && offsetof(FSkinWeights, Weights) == 8,
			  "FSkinWeights must match what Skinning.comp reads");

constexpr uint32 VerticesPerGroup = 64;
/** The most groups that every device can be given at once, and the most bytes a shader can be given in one buffer. */
constexpr uint32 MaxGroups = 65535;
constexpr uint32 MaxBufferSize = 1u << 27;
constexpr uint32 MaxPosedVertices = MaxBufferSize / sizeof(FVertex);

/** How many things a buffer is made for that has to hold NumNeeded: some more, so that it is not made anew each frame
 * while a scene fills. */
uint32 GetCapacity(uint32 NumNeeded, uint32 Max)
{
	uint32 Capacity = 256;
	while (Capacity < NumNeeded && Capacity < Max)
	{
		Capacity *= 2;
	}
	return std::min(Capacity, Max);
}
} // namespace

std::unique_ptr<FMeshSkinner> FMeshSkinner::Create(FRenderDevice& Device)
{
	std::unique_ptr<FMeshSkinner> Skinner(new FMeshSkinner(Device));
	if (!Skinner->Initialize())
	{
		PP_LOG(Renderer, Error, "Failed to create the pipeline for skinned meshes");
		return nullptr;
	}
	return Skinner;
}

bool FMeshSkinner::Initialize()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	const nvrhi::ShaderHandle Shader =
		Device.CreateShader(nvrhi::ShaderType::Compute, Skinning_comp_spv, sizeof(Skinning_comp_spv));
	nvrhi::BindingLayoutDesc MeshDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Compute);
	MeshDesc.addItem(nvrhi::BindingLayoutItem::PushConstants(0, sizeof(FSkinningConstants)));
	MeshDesc.addItem(nvrhi::BindingLayoutItem::RawBuffer_SRV(0));
	MeshDesc.addItem(nvrhi::BindingLayoutItem::RawBuffer_SRV(1));
	MeshDesc.setRegisterSpaceAndDescriptorSet(0);
	MeshLayout = NvDevice->createBindingLayout(MeshDesc);
	nvrhi::BindingLayoutDesc FrameDesc = MakeBindingLayoutDesc(nvrhi::ShaderType::Compute);
	FrameDesc.addItem(nvrhi::BindingLayoutItem::RawBuffer_SRV(0));
	FrameDesc.addItem(nvrhi::BindingLayoutItem::RawBuffer_UAV(0));
	FrameDesc.setRegisterSpaceAndDescriptorSet(1);
	FrameLayout = NvDevice->createBindingLayout(FrameDesc);
	if (!Shader || !MeshLayout || !FrameLayout)
	{
		return false;
	}
	nvrhi::ComputePipelineDesc Desc;
	Desc.CS = Shader;
	Desc.bindingLayouts = {MeshLayout, FrameLayout};
	Pipeline = NvDevice->createComputePipeline(Desc);
	return Pipeline != nullptr;
}

bool FMeshSkinner::AddMesh(nvrhi::ICommandList& CommandList,
						   FMeshId Id,
						   const FMeshData& Data,
						   nvrhi::IBuffer* Vertices)
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	FSkinnedMesh Mesh;
	Mesh.Bones = Data.SkinBones;
	Mesh.BoneBounds.resize(Data.SkinBones.size());
	Mesh.NumVertices = static_cast<uint32>(Data.Vertices.size());
	for (size_t Vertex = 0; Vertex < Data.Vertices.size(); ++Vertex)
	{
		const glm::vec3& Position = Data.Vertices[Vertex].Position;
		const FSkinWeights& Skin = Data.SkinWeights[Vertex];
		for (size_t Influence = 0; Influence < Skin.Weights.size(); ++Influence)
		{
			if (Skin.Weights[Influence] != 0.0f)
			{
				std::optional<FBounds>& Bounds = Mesh.BoneBounds[Skin.Bones[Influence]];
				Bounds = Bounds ? FBounds{glm::min(Bounds->Min, Position), glm::max(Bounds->Max, Position)}
								: FBounds{Position, Position};
			}
		}
	}

	nvrhi::BufferDesc Desc;
	Desc.byteSize = Data.SkinWeights.size() * sizeof(FSkinWeights);
	Desc.canHaveRawViews = true;
	Desc.debugName = "Mesh Skin Weights";
	Desc.initialState = nvrhi::ResourceStates::ShaderResource;
	Desc.keepInitialState = true;
	Mesh.Weights = NvDevice->createBuffer(Desc);
	if (!Mesh.Weights)
	{
		return false;
	}
	CommandList.writeBuffer(Mesh.Weights, Data.SkinWeights.data(), Desc.byteSize);
	nvrhi::BindingSetDesc SetDesc;
	SetDesc.addItem(nvrhi::BindingSetItem::PushConstants(0, sizeof(FSkinningConstants)));
	SetDesc.addItem(nvrhi::BindingSetItem::RawBuffer_SRV(0, Vertices));
	SetDesc.addItem(nvrhi::BindingSetItem::RawBuffer_SRV(1, Mesh.Weights));
	Mesh.BindingSet = NvDevice->createBindingSet(SetDesc, MeshLayout);
	if (!Mesh.BindingSet)
	{
		return false;
	}
	Meshes.insert_or_assign(Id, std::move(Mesh));
	return true;
}

const FSkeletonPose* FMeshSkinner::FindPose(const FScene& Scene, FEntity Entity)
{
	const FEntity Player = Scene.FindAnimationPlayer(Entity);
	if (Player.IsNull())
	{
		return nullptr;
	}
	const FSkeletonPose& Pose = Scene.GetRegistry().GetComponent<FAnimationPlayerComponent>(Player).Pose;
	return Pose.Skeleton != nullptr ? &Pose : nullptr;
}

std::vector<int32> FMeshSkinner::FindBones(const FSkinnedMesh& Mesh, const FSkeleton& Skeleton)
{
	std::vector<int32> Indices;
	Indices.reserve(Mesh.Bones.size());
	for (const FSkinBone& Bone : Mesh.Bones)
	{
		Indices.push_back(Skeleton.FindBone(Bone.Name));
	}
	return Indices;
}

FBounds FMeshSkinner::AddBoneMatrices(const FSkinnedMesh& Mesh,
									  const std::vector<int32>& BoneIndices,
									  const FSkeletonPose& Pose,
									  std::vector<glm::mat4>& OutMatrices)
{
	std::optional<FBounds> Result;
	for (size_t Bone = 0; Bone < Mesh.Bones.size(); ++Bone)
	{
		// What follows bones the skeleton does not have stays where the file has it.
		const glm::mat4 Matrix = BoneIndices[Bone] >= 0 ? Pose.BoneToModel[static_cast<size_t>(BoneIndices[Bone])] *
															  Mesh.Bones[Bone].MeshToBone
														: glm::mat4(1.0f);
		OutMatrices.push_back(Matrix);
		// A vertex is somewhere between the places its bones would each take it to.
		if (const std::optional<FBounds>& Bounds = Mesh.BoneBounds[Bone])
		{
			const FBounds Moved = Bounds->TransformedBy(Matrix);
			Result = Result ? FBounds{glm::min(Result->Min, Moved.Min), glm::max(Result->Max, Moved.Max)} : Moved;
		}
	}
	return Result.value_or(FBounds{});
}

bool FMeshSkinner::Prepare(const FScene& Scene)
{
	Posed.clear();
	Dispatches.clear();
	BoneMatrices.clear();
	NumPosedVertices = 0;
	if (Meshes.empty())
	{
		return true;
	}
	bool bTooMany = false;
	Scene.GetRegistry().ForEach<FMeshRendererComponent>(
		[&](FEntity Entity, const FMeshRendererComponent& MeshRenderer)
		{
			const auto Found = Meshes.find(MeshRenderer.MeshId);
			const FSkeletonPose* Pose = Found != Meshes.end() ? FindPose(Scene, Entity) : nullptr;
			if (Pose == nullptr)
			{
				return;
			}
			FSkinnedMesh& Mesh = Found->second;
			if (Mesh.NumVertices > MaxPosedVertices - NumPosedVertices ||
				(BoneMatrices.size() + Mesh.Bones.size()) * sizeof(glm::mat4) > MaxBufferSize)
			{
				bTooMany = true;
				return;
			}
			if (Mesh.Skeleton != Pose->Skeleton)
			{
				Mesh.Skeleton = Pose->Skeleton;
				Mesh.BoneIndices = FindBones(Mesh, *Mesh.Skeleton);
			}
			Dispatches.push_back({&Mesh, NumPosedVertices, static_cast<uint32>(BoneMatrices.size())});
			Posed.emplace(Entity,
						  FPosedMesh{NumPosedVertices, AddBoneMatrices(Mesh, Mesh.BoneIndices, *Pose, BoneMatrices)});
			NumPosedVertices += Mesh.NumVertices;
		});
	if (bTooMany && !bLoggedTooMany)
	{
		bLoggedTooMany = true;
		PP_LOG(Renderer,
			   Warning,
			   "The scene's skinned meshes have more than %u vertices: those that are too many do not move",
			   MaxPosedVertices);
	}
	if (!Dispatches.empty() && !EnsureBuffers())
	{
		Posed.clear();
		Dispatches.clear();
		return false;
	}
	return true;
}

bool FMeshSkinner::EnsureBuffers()
{
	nvrhi::IDevice* NvDevice = Device.GetDevice();
	const size_t BonesSize = BoneMatrices.size() * sizeof(glm::mat4);
	if (!BoneBuffer || BoneBuffer->getDesc().byteSize < BonesSize)
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetCapacity(static_cast<uint32>(BoneMatrices.size()),
									MaxBufferSize / static_cast<uint32>(sizeof(glm::mat4))) *
						sizeof(glm::mat4);
		Desc.canHaveRawViews = true;
		Desc.debugName = "Bone Matrices";
		Desc.initialState = nvrhi::ResourceStates::ShaderResource;
		Desc.keepInitialState = true;
		BoneBuffer = NvDevice->createBuffer(Desc);
		FrameBindingSet = nullptr;
	}
	if (!PosedVertices || PosedVertices->getDesc().byteSize < NumPosedVertices * sizeof(FVertex))
	{
		nvrhi::BufferDesc Desc;
		Desc.byteSize = GetCapacity(NumPosedVertices, MaxPosedVertices) * sizeof(FVertex);
		Desc.canHaveUAVs = true;
		Desc.canHaveRawViews = true;
		Desc.isVertexBuffer = true;
		Desc.debugName = "Posed Vertices";
		Desc.initialState = nvrhi::ResourceStates::VertexBuffer;
		Desc.keepInitialState = true;
		PosedVertices = NvDevice->createBuffer(Desc);
		FrameBindingSet = nullptr;
	}
	if (!BoneBuffer || !PosedVertices)
	{
		PP_LOG(Renderer, Error, "Failed to create the buffers for skinned meshes");
		return false;
	}
	if (!FrameBindingSet)
	{
		nvrhi::BindingSetDesc SetDesc;
		SetDesc.addItem(nvrhi::BindingSetItem::RawBuffer_SRV(0, BoneBuffer));
		SetDesc.addItem(nvrhi::BindingSetItem::RawBuffer_UAV(0, PosedVertices));
		FrameBindingSet = NvDevice->createBindingSet(SetDesc, FrameLayout);
	}
	return FrameBindingSet != nullptr;
}

void FMeshSkinner::Dispatch(nvrhi::ICommandList& CommandList)
{
	if (Dispatches.empty())
	{
		return;
	}
	CommandList.writeBuffer(BoneBuffer, BoneMatrices.data(), BoneMatrices.size() * sizeof(glm::mat4));
	// Each mesh writes vertices of its own, so none has to wait for another.
	CommandList.setEnableUavBarriersForBuffer(PosedVertices, false);
	for (const FDispatch& Item : Dispatches)
	{
		nvrhi::ComputeState State;
		State.pipeline = Pipeline;
		State.bindings = {Item.Mesh->BindingSet, FrameBindingSet};
		CommandList.setComputeState(State);
		constexpr uint32 MaxVertices = MaxGroups * VerticesPerGroup;
		for (uint32 First = 0; First < Item.Mesh->NumVertices; First += MaxVertices)
		{
			FSkinningConstants Constants;
			Constants.FirstVertex = First;
			Constants.NumVertices = std::min(Item.Mesh->NumVertices - First, MaxVertices);
			Constants.FirstOutput = Item.FirstOutput + First;
			Constants.FirstBone = Item.FirstBone;
			CommandList.setPushConstants(&Constants, sizeof(Constants));
			CommandList.dispatch((Constants.NumVertices + VerticesPerGroup - 1) / VerticesPerGroup);
		}
	}
	CommandList.setEnableUavBarriersForBuffer(PosedVertices, true);
}

const FPosedMesh* FMeshSkinner::Find(FEntity Entity) const
{
	const auto Found = Posed.find(Entity);
	return Found != Posed.end() ? &Found->second : nullptr;
}

std::optional<FBounds> FMeshSkinner::GetPosedBounds(const FScene& Scene, FEntity Entity, FMeshId Mesh) const
{
	const auto Found = Meshes.find(Mesh);
	const FSkeletonPose* Pose = Found != Meshes.end() ? FindPose(Scene, Entity) : nullptr;
	if (Pose == nullptr)
	{
		return std::nullopt;
	}
	std::vector<glm::mat4> Matrices;
	return AddBoneMatrices(Found->second, FindBones(Found->second, *Pose->Skeleton), *Pose, Matrices);
}
