#include <doctest/doctest.h>

#include "Core/Animation.h"
#include "Core/AnimationImport.h"
#include "Core/MeshImport.h"
#include "Core/ModelScene.h"
#include "Core/Scene.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <vector>

namespace
{
std::vector<uint8> ReadModel(const std::string& Name)
{
	std::ifstream Stream(std::filesystem::path(PP_UFBX_DATA_DIR) / Name, std::ios::binary);
	return {std::istreambuf_iterator<char>(Stream), std::istreambuf_iterator<char>()};
}

/** Where the vertices of a part are in the model, posed. */
std::vector<glm::vec3> GetPosedPositions(const FModelPart& Part, const FSkeletonPose& Pose)
{
	std::vector<glm::vec3> Positions;
	if (!Part.Mesh.IsSkinned())
	{
		const glm::mat4& NodeToModel = Pose.BoneToModel[static_cast<size_t>(Part.Node)];
		for (const FVertex& Vertex : Part.Mesh.Vertices)
		{
			Positions.push_back(glm::vec3(NodeToModel * glm::vec4(Vertex.Position, 1.0f)));
		}
		return Positions;
	}
	std::vector<glm::mat4> Bones;
	for (const FSkinBone& Bone : Part.Mesh.SkinBones)
	{
		const glm::mat4* BoneToModel = Pose.FindBone(Bone.Name);
		REQUIRE(BoneToModel != nullptr);
		Bones.push_back(*BoneToModel * Bone.MeshToBone);
	}
	for (size_t Index = 0; Index < Part.Mesh.Vertices.size(); ++Index)
	{
		const FSkinWeights& Skin = Part.Mesh.SkinWeights[Index];
		const glm::vec4 Position(Part.Mesh.Vertices[Index].Position, 1.0f);
		glm::vec4 Posed(0.0f);
		for (size_t Influence = 0; Influence < 4; ++Influence)
		{
			Posed += Bones[Skin.Bones[Influence]] * Position * Skin.Weights[Influence];
		}
		Positions.push_back(glm::vec3(Posed));
	}
	return Positions;
}

/** The distance from A's point that is farthest from any of B's, to the closest of those. */
float GetDistance(const std::vector<glm::vec3>& A, const std::vector<glm::vec3>& B)
{
	float Farthest = 0.0f;
	for (const glm::vec3& Point : A)
	{
		float Closest = std::numeric_limits<float>::max();
		for (const glm::vec3& Other : B)
		{
			Closest = std::min(Closest, glm::length(Point - Other));
		}
		Farthest = std::max(Farthest, Closest);
	}
	return Farthest;
}

/**
 * Poses a model of ufbx's with the engine's importer and library, at several times of each of its animations, and
 * compares where its vertices are with what ufbx works out from the curves in the file. A model without animations is
 * compared as it is, and bones are where there are no vertices.
 */
void CompareWithUfbx(const std::string& FileName, size_t NumAnimations, float Tolerance)
{
	const std::vector<uint8> Bytes = ReadModel(FileName);
	REQUIRE_FALSE(Bytes.empty());
	const FModelImportResult Model = ImportModelFromMemory(Bytes.data(), Bytes.size(), FileName);
	const FAnimationImportResult Animations = ImportAnimationsFromMemory(Bytes.data(), Bytes.size(), FileName);
	REQUIRE_MESSAGE(Animations.Data.has_value(), Animations.Error);

	FModelSceneOptions Options;
	Options.bAnimations = true;
	std::string Error;
	const FModelScenePtr Source = LoadModelScene(Bytes.data(), Bytes.size(), FileName, Options, Error);
	REQUIRE_MESSAGE(Source != nullptr, Error);
	const std::vector<FModelSceneAnimation> Stacks = GetModelAnimations(*Source);
	REQUIRE(Stacks.size() == NumAnimations);
	REQUIRE(Animations.Data->Animations.size() == NumAnimations);

	FAnimationLibrary Library;
	const FSkeletonId Skeleton = Library.AddSkeleton(Animations.Data->Skeleton);
	for (size_t Index = 0; Index < std::max<size_t>(Stacks.size(), 1); ++Index)
	{
		const bool bAnimated = !Stacks.empty();
		const FAnimationClip Clip = bAnimated ? Animations.Data->Animations[Index] : FAnimationClip{};
		const ufbx_anim* SourceAnimation = bAnimated ? Stacks[Index].Stack->anim : Source->anim;
		if (bAnimated)
		{
			CHECK(Clip.Name == Stacks[Index].Name);
			CHECK(Clip.Duration > 0.0f);
		}

		FScene Scene;
		const FEntity Entity = Scene.CreateEntity("Model");
		FAnimationPlayerComponent& Player = Scene.GetRegistry().AddComponent<FAnimationPlayerComponent>(Entity);
		Player.SkeletonId = Skeleton;
		Player.AnimationId = bAnimated ? Library.AddAnimation(Clip) : InvalidAnimationId;
		for (const float Share : {0.0f, 0.1f, 0.37f, 0.5f, 0.83f, 1.0f})
		{
			CAPTURE(Share);
			Player.Position = Share * Clip.Duration;
			Library.UpdatePoses(Scene);

			ufbx_evaluate_opts Evaluate{};
			Evaluate.evaluate_skinning = true;
			const double Time =
				(bAnimated ? Stacks[Index].Stack->time_begin : 0.0) + static_cast<double>(Player.Position);
			const FModelScenePtr Posed(ufbx_evaluate_scene(Source.get(), SourceAnimation, Time, &Evaluate, nullptr));
			REQUIRE(Posed != nullptr);
			std::vector<glm::vec3> Expected;
			std::vector<glm::vec3> Actual;
			const std::vector<const ufbx_node*> Nodes = GetModelNodes(*Posed);
			REQUIRE(Nodes.size() == Player.Pose.BoneToModel.size());
			for (size_t Bone = 0; Bone < Nodes.size(); ++Bone)
			{
				const ufbx_node* Node = Nodes[Bone];
				if (!Model.Model)
				{
					// Its origin, and the ends of its axes.
					const glm::mat4 NodeToModel = ToMat4(Node->node_to_world);
					for (const glm::vec4 Point : {glm::vec4(0.0f, 0.0f, 0.0f, 1.0f),
												  glm::vec4(1.0f, 0.0f, 0.0f, 1.0f),
												  glm::vec4(0.0f, 1.0f, 0.0f, 1.0f),
												  glm::vec4(0.0f, 0.0f, 1.0f, 1.0f)})
					{
						const glm::vec3 At(Player.Pose.BoneToModel[Bone] * Point);
						CHECK(glm::length(At - glm::vec3(NodeToModel * Point)) <= Tolerance);
					}
				}
				if (!Model.Model || Node->mesh == nullptr)
				{
					continue;
				}
				const ufbx_mesh& Mesh = *Node->mesh;
				for (size_t Corner = 0; Corner < Mesh.num_indices; ++Corner)
				{
					const ufbx_vec3 Position = ufbx_get_vertex_vec3(&Mesh.skinned_position, Corner);
					Expected.push_back(ToVec3(Mesh.skinned_is_local
												  ? ufbx_transform_position(&Node->geometry_to_world, Position)
												  : Position));
				}
			}
			if (!Model.Model)
			{
				continue;
			}
			CHECK(Model.Model->Animations.size() == NumAnimations);
			for (const FModelPart& Part : Model.Model->Parts)
			{
				const std::vector<glm::vec3> Positions = GetPosedPositions(Part, Player.Pose);
				Actual.insert(Actual.end(), Positions.begin(), Positions.end());
			}
			REQUIRE_FALSE(Actual.empty());
			CHECK(GetDistance(Actual, Expected) <= Tolerance);
			CHECK(GetDistance(Expected, Actual) <= Tolerance);
		}
	}
}
} // namespace

TEST_CASE("Models move as ufbx says, whichever program saved them")
{
	struct FExample
	{
		const char* File;
		size_t NumAnimations;
		/** In metres. Curves become straight lines between 30 keys a second. */
		float Tolerance;
	};
	// Skinned ones, with pivots, transforms above and below the mesh, several meshes with one skin, and vertices that
	// follow no bone, and then others, with layers and every way of interpolating.
	for (const FExample& Example : {FExample{"max7_skin_5000_binary.fbx", 1, 0.005f},
									FExample{"max_transformed_skin_6100_ascii.fbx", 1, 0.001f},
									FExample{"max_transformed_skin_7500_binary.fbx", 1, 0.001f},
									FExample{"maya_transformed_skin_6100_binary.fbx", 1, 0.001f},
									FExample{"maya_transformed_skin_7700_ascii.fbx", 1, 0.001f},
									FExample{"maya_skinned_pivot_7700_ascii.fbx", 0, 0.001f},
									FExample{"maya_advanced_skinned_pivot_7700_binary.fbx", 0, 0.001f},
									FExample{"maya_instanced_skin_7700_ascii.fbx", 1, 0.001f},
									FExample{"blender_293_half_skinned_7400_binary.fbx", 0, 0.001f},
									FExample{"maya_transform_animation_7500_binary.fbx", 1, 0.001f},
									FExample{"maya_anim_interpolation_7700_ascii.fbx", 1, 0.001f},
									FExample{"maya_anim_layers_over_acc_7500_binary.fbx", 1, 0.001f},
									FExample{"maya_anim_pivot_rotate_7700_ascii.fbx", 1, 0.001f}})
	{
		CAPTURE(Example.File);
		CompareWithUfbx(Example.File, Example.NumAnimations, Example.Tolerance);
	}
}

TEST_CASE("Animations are read from files without meshes")
{
	// Bones whose scales their children do not inherit.
	const std::string FileName = "maya_anim_no_inherit_scale_7700_ascii.fbx";
	const std::vector<uint8> Bytes = ReadModel(FileName);
	CHECK_FALSE(ImportModelFromMemory(Bytes.data(), Bytes.size(), FileName).Model.has_value());
	CompareWithUfbx(FileName, 1, 0.001f);

	// The bones of a rig of another program.
	const std::vector<uint8> Rig = ReadModel("maya_human_ik_7400_binary.fbx");
	const FAnimationImportResult Result = ImportAnimationsFromMemory(Rig.data(), Rig.size(), "Rig.fbx");
	REQUIRE_MESSAGE(Result.Data.has_value(), Result.Error);
	CHECK(Result.Data->Animations.empty());
	const FSkeleton& Skeleton = Result.Data->Skeleton;
	const int32 Hand = Skeleton.FindBone("Character1_Ctrl_LeftHand");
	REQUIRE(Hand >= 0);
	const int32 ForeArm = Skeleton.GetBones()[static_cast<size_t>(Hand)].Parent;
	REQUIRE(ForeArm >= 0);
	CHECK(Skeleton.GetBones()[static_cast<size_t>(ForeArm)].Name == "Character1_Ctrl_LeftForeArm");
	CHECK(Skeleton.FindBone("Tail") == -1);
}
