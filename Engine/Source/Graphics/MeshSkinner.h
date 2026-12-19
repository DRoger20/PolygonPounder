#pragma once

#include "Core/Components.h"
#include "Core/MeshData.h"
#include "Core/Skeleton.h"
#include "Graphics/RenderDevice.h"

#include <nvrhi/nvrhi.h>

#include <memory>
#include <optional>
#include <unordered_map>
#include <vector>

class FScene;

/** An entity's skinned mesh in the pose its skeleton has. */
struct FPosedMesh
{
	/** Its first vertex in FMeshSkinner::GetVertexBuffer. The rest follow in the order the mesh has them in. */
	uint32 FirstVertex = 0;
	/** A box around it in the entity's space. It can be larger than the mesh. */
	FBounds Bounds;
};

/**
 * Bends skinned meshes (FMeshData::SkinWeights) with the skeletons of a scene's animation players. A compute shader
 * writes the moved vertices of them all into one buffer, once for each image, and every pass draws from that: the
 * passes know nothing of bones. FRenderer owns one.
 */
class FMeshSkinner
{
public:
	/** Returns nullptr (after logging) if the pipeline cannot be created. */
	static std::unique_ptr<FMeshSkinner> Create(FRenderDevice& Device);

	FMeshSkinner(const FMeshSkinner&) = delete;
	FMeshSkinner& operator=(const FMeshSkinner&) = delete;

	/**
	 * Takes in a skinned mesh. Vertices is the buffer with its vertices, which must allow raw views. Records the upload
	 * of its weights into the open CommandList. False if its buffers cannot be created.
	 */
	bool AddMesh(nvrhi::ICommandList& CommandList, FMeshId Id, const FMeshData& Data, nvrhi::IBuffer* Vertices);

	/**
	 * Finds the skinned meshes of the scene that have a pose, for Find and Dispatch. What it found holds until the next
	 * call. False if the buffers for them cannot be created.
	 */
	bool Prepare(const FScene& Scene);

	/** Records the moving of their vertices into the open CommandList. */
	void Dispatch(nvrhi::ICommandList& CommandList);

	/** An entity's posed mesh, or nullptr if it is drawn as it is in its file. */
	const FPosedMesh* Find(FEntity Entity) const;

	/** The vertices (FVertex) of all posed meshes. */
	nvrhi::IBuffer* GetVertexBuffer() const { return PosedVertices; }

	/** FPosedMesh::Bounds for one entity, without Prepare. Nothing if its mesh has no pose. */
	std::optional<FBounds> GetPosedBounds(const FScene& Scene, FEntity Entity, FMeshId Mesh) const;

private:
	struct FSkinnedMesh
	{
		std::vector<FSkinBone> Bones;
		/** A box around the vertices that each bone moves, in the mesh's space. Nothing for a bone that moves none. */
		std::vector<std::optional<FBounds>> BoneBounds;
		uint32 NumVertices = 0;
		nvrhi::BufferHandle Weights;
		nvrhi::BindingSetHandle BindingSet;
		/** The skeleton BoneIndices is for. */
		std::shared_ptr<const FSkeleton> Skeleton;
		/** For each of Bones, its index in the skeleton, or -1. */
		std::vector<int32> BoneIndices;
	};

	struct FDispatch
	{
		const FSkinnedMesh* Mesh = nullptr;
		uint32 FirstOutput = 0;
		uint32 FirstBone = 0;
	};

	explicit FMeshSkinner(FRenderDevice& InDevice) : Device(InDevice) {}

	bool Initialize();
	bool EnsureBuffers();
	/** The pose an entity's mesh takes: that of the closest animation player from it upwards. Null if there is none. */
	static const FSkeletonPose* FindPose(const FScene& Scene, FEntity Entity);
	static std::vector<int32> FindBones(const FSkinnedMesh& Mesh, const FSkeleton& Skeleton);
	/** Adds what each of the mesh's bones does to its vertices to OutMatrices, and returns the box they end up in. */
	static FBounds AddBoneMatrices(const FSkinnedMesh& Mesh,
								   const std::vector<int32>& BoneIndices,
								   const FSkeletonPose& Pose,
								   std::vector<glm::mat4>& OutMatrices);

	FRenderDevice& Device;
	nvrhi::BindingLayoutHandle MeshLayout;
	nvrhi::BindingLayoutHandle FrameLayout;
	nvrhi::ComputePipelineHandle Pipeline;
	std::unordered_map<FMeshId, FSkinnedMesh> Meshes;
	nvrhi::BufferHandle BoneBuffer;
	nvrhi::BufferHandle PosedVertices;
	nvrhi::BindingSetHandle FrameBindingSet;
	bool bLoggedTooMany = false;

	// What Prepare found, kept for its memory.
	std::unordered_map<FEntity, FPosedMesh> Posed;
	std::vector<FDispatch> Dispatches;
	std::vector<glm::mat4> BoneMatrices;
	uint32 NumPosedVertices = 0;
};
