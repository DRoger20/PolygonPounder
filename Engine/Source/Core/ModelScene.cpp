#include "Core/ModelScene.h"

#include <algorithm>
#include <unordered_map>
#include <utility>

ufbx_file_format GetModelFileFormat(std::string_view FileName)
{
	const size_t Dot = FileName.find_last_of('.');
	if (Dot == std::string_view::npos || FileName.find_first_of("/\\", Dot) != std::string_view::npos)
	{
		return UFBX_FILE_FORMAT_UNKNOWN;
	}
	std::string Extension(FileName.substr(Dot));
	for (char& Character : Extension)
	{
		if (Character >= 'A' && Character <= 'Z')
		{
			Character = static_cast<char>(Character - 'A' + 'a');
		}
	}
	if (Extension == ".fbx")
	{
		return UFBX_FILE_FORMAT_FBX;
	}
	if (Extension == ".obj")
	{
		return UFBX_FILE_FORMAT_OBJ;
	}
	return UFBX_FILE_FORMAT_UNKNOWN;
}

FModelScenePtr LoadModelScene(
	const uint8* Data, size_t Size, std::string_view FileName, const FModelSceneOptions& Options, std::string& OutError)
{
	const std::string Name(FileName);
	ufbx_load_opts LoadOptions{};
	LoadOptions.file_format = GetModelFileFormat(FileName);
	if (LoadOptions.file_format == UFBX_FILE_FORMAT_UNKNOWN)
	{
		OutError = "'" + Name + "' is not a model file: meshes load from .fbx and .obj files";
		return nullptr;
	}
	LoadOptions.no_format_from_content = true;
	LoadOptions.no_format_from_extension = true;
	LoadOptions.ignore_animation = !Options.bAnimations;
	LoadOptions.ignore_embedded = !Options.bTextures;
	LoadOptions.load_external_files = false;
	LoadOptions.generate_missing_normals = true;
	LoadOptions.target_axes = ufbx_axes_right_handed_y_up;
	LoadOptions.target_unit_meters = 1.0;
	LoadOptions.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
	LoadOptions.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE;
	LoadOptions.obj_axes = ufbx_axes_right_handed_y_up;
	LoadOptions.obj_unit_meters = 1.0;
	if (Options.MaterialLibrary != nullptr)
	{
		LoadOptions.obj_mtl_data.data = Options.MaterialLibrary->data();
		LoadOptions.obj_mtl_data.size = Options.MaterialLibrary->size();
	}

	ufbx_error Error{};
	FModelScenePtr Scene(ufbx_load_memory(Data, Size, &LoadOptions, &Error));
	if (!Scene)
	{
		OutError = "Cannot read '" + Name + "': " + ToString(Error.description);
		if (Error.info_length > 0)
		{
			OutError += " (" + std::string(Error.info, Error.info_length) + ")";
		}
	}
	return Scene;
}

void AddModelSceneWarnings(const ufbx_scene& Scene, const std::string& Name, std::vector<std::string>& OutWarnings)
{
	for (size_t Index = 0; Index < Scene.metadata.warnings.count; ++Index)
	{
		const ufbx_warning& Warning = Scene.metadata.warnings.data[Index];
		std::string Text = Name + ": " + ToString(Warning.description);
		if (Warning.count > 1)
		{
			Text += " (" + std::to_string(Warning.count) + " times)";
		}
		OutWarnings.push_back(std::move(Text));
	}
}

std::vector<const ufbx_node*> GetModelNodes(const ufbx_scene& Scene)
{
	std::vector<const ufbx_node*> Nodes;
	Nodes.reserve(Scene.nodes.count);
	std::vector<const ufbx_node*> ToVisit;
	const auto AddChildren = [&ToVisit](const ufbx_node& Node)
	{
		for (size_t Child = Node.children.count; Child > 0; --Child)
		{
			ToVisit.push_back(Node.children.data[Child - 1]);
		}
	};
	AddChildren(*Scene.root_node);
	while (!ToVisit.empty())
	{
		const ufbx_node* Node = ToVisit.back();
		ToVisit.pop_back();
		Nodes.push_back(Node);
		AddChildren(*Node);
	}
	return Nodes;
}

FSkeleton MakeModelSkeleton(const std::vector<const ufbx_node*>& Nodes)
{
	std::vector<FSkeletonBone> Bones;
	Bones.reserve(Nodes.size());
	std::unordered_set<std::string> Names;
	std::unordered_map<const ufbx_node*, int32> Indices;
	for (const ufbx_node* Node : Nodes)
	{
		const auto Parent = Indices.find(Node->parent);
		FSkeletonBone Bone;
		Bone.Parent = Parent != Indices.end() ? Parent->second : -1;
		std::string Name = ToString(Node->name);
		if (Node->is_scale_helper && Bone.Parent >= 0)
		{
			Name = Bones[static_cast<size_t>(Bone.Parent)].Name + " (Scale)";
		}
		Bone.Name = AddUniqueName(Name.empty() ? std::string("Node") : Name, Names);
		// As animations have them, which replace these.
		Bone.Rest.Position = ToVec3(Node->local_transform.translation);
		Bone.Rest.Rotation = ToQuat(Node->local_transform.rotation);
		Bone.Rest.Scale = ToVec3(Node->local_transform.scale);
		Indices.emplace(Node, static_cast<int32>(Bones.size()));
		Bones.push_back(std::move(Bone));
	}
	return FSkeleton(std::move(Bones));
}

std::vector<FModelSceneAnimation> GetModelAnimations(const ufbx_scene& Scene)
{
	const bool bHasBones = Scene.skin_deformers.count > 0 || Scene.bones.count > 0;
	const auto Counts = [bHasBones](const ufbx_anim_stack& Stack)
	{
		for (size_t LayerIndex = 0; LayerIndex < Stack.layers.count; ++LayerIndex)
		{
			const ufbx_anim_layer& Layer = *Stack.layers.data[LayerIndex];
			for (size_t Index = 0; Index < Layer.anim_props.count; ++Index)
			{
				const ufbx_anim_prop& Property = Layer.anim_props.data[Index];
				const std::string_view Name(Property.prop_name.data, Property.prop_name.length);
				if (Property.element->type != UFBX_ELEMENT_NODE ||
					(Name != UFBX_Lcl_Translation && Name != UFBX_Lcl_Rotation && Name != UFBX_Lcl_Scaling))
				{
					continue;
				}
				for (const ufbx_anim_curve* Curve : Property.anim_value->curves)
				{
					if (Curve != nullptr && Curve->keyframes.count > 0 &&
						(bHasBones || Curve->min_value != Curve->max_value))
					{
						return true;
					}
				}
			}
		}
		return false;
	};
	std::vector<FModelSceneAnimation> Animations;
	std::unordered_set<std::string> Names;
	for (size_t Index = 0; Index < Scene.anim_stacks.count; ++Index)
	{
		const ufbx_anim_stack& Stack = *Scene.anim_stacks.data[Index];
		if (Counts(Stack))
		{
			const std::string Name = ToString(Stack.name);
			Animations.push_back({AddUniqueName(Name.empty() ? std::string("Animation") : Name, Names), &Stack});
		}
	}
	return Animations;
}

glm::vec3 ToVec3(const ufbx_vec3& Value)
{
	return glm::vec3(static_cast<float>(Value.x), static_cast<float>(Value.y), static_cast<float>(Value.z));
}

glm::quat ToQuat(const ufbx_quat& Value)
{
	return glm::normalize(glm::quat(static_cast<float>(Value.w),
									static_cast<float>(Value.x),
									static_cast<float>(Value.y),
									static_cast<float>(Value.z)));
}

glm::mat4 ToMat4(const ufbx_matrix& Value)
{
	glm::mat4 Result(1.0f);
	for (int32 Column = 0; Column < 4; ++Column)
	{
		Result[Column] = glm::vec4(ToVec3(Value.cols[Column]), Column == 3 ? 1.0f : 0.0f);
	}
	return Result;
}

std::string ToString(const ufbx_string& Text)
{
	return std::string(Text.data, Text.length);
}

std::string AddUniqueName(const std::string& Name, std::unordered_set<std::string>& Names)
{
	std::string Unique = Name;
	for (int32 Repeat = 2; !Names.insert(Unique).second; ++Repeat)
	{
		Unique = Name + " (" + std::to_string(Repeat) + ")";
	}
	return Unique;
}
