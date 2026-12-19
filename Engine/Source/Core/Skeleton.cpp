#include "Core/Skeleton.h"

#include "Core/Assert.h"

#include <utility>

FSkeleton::FSkeleton(std::vector<FSkeletonBone> InBones) : Bones(std::move(InBones))
{
	IndexByName.reserve(Bones.size());
	for (size_t Index = 0; Index < Bones.size(); ++Index)
	{
		PP_CHECKF(Bones[Index].Parent < static_cast<int32>(Index), "Bones come after the one they hang from");
		IndexByName.try_emplace(Bones[Index].Name, static_cast<int32>(Index));
	}
}

int32 FSkeleton::FindBone(std::string_view Name) const
{
	const auto Found = IndexByName.find(Name);
	return Found != IndexByName.end() ? Found->second : -1;
}
