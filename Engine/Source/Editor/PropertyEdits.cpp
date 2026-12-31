#include "Editor/PropertyEdits.h"

#include "Editor/EditorPanels.h"
#include "Gameplay/GameTypes.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <type_traits>

namespace
{
template <typename T>
const T& As(const FPropertyValue& Value)
{
	return std::get<T>(std::get<FDynamicValue>(Value));
}

template <glm::length_t Length>
void ApplyChange(glm::vec<Length, float>& Target,
				 const glm::vec<Length, float>& Before,
				 const glm::vec<Length, float>& After)
{
	for (glm::length_t Index = 0; Index < Length; ++Index)
	{
		if (Before[Index] != After[Index])
		{
			Target[Index] = After[Index];
		}
	}
}

/** True if two angles in degrees point in opposite directions. */
bool AreOpposite(float A, float B)
{
	return std::abs(std::abs(std::remainder(A - B, 360.0f)) - 180.0f) < 1.0f;
}

void ApplyChange(glm::quat& Target, const glm::quat& Before, const glm::quat& After)
{
	const FRotator From(Before);
	const FRotator To(After);
	FRotator Angles(Target);
	constexpr float Tolerance = 1e-3f;
	if (std::abs(From.Pitch - To.Pitch) > Tolerance)
	{
		Angles.Pitch = To.Pitch;
	}
	if (AreOpposite(From.Yaw, To.Yaw) && AreOpposite(From.Roll, To.Roll))
	{
		// The pitch went past straight up or down, which is another pitch, seen from the other side.
		Angles.Yaw += 180.0f;
		Angles.Roll += 180.0f;
	}
	else
	{
		if (std::abs(std::remainder(From.Yaw - To.Yaw, 360.0f)) > Tolerance)
		{
			Angles.Yaw = To.Yaw;
		}
		if (std::abs(std::remainder(From.Roll - To.Roll, 360.0f)) > Tolerance)
		{
			Angles.Roll = To.Roll;
		}
	}
	Target = glm::normalize(Angles.Quaternion());
}

/** The same for a value that is one of these or something that changes as a whole. */
void ApplyChange(FDynamicValue& Target, const FDynamicValue& Before, const FDynamicValue& After)
{
	if (Target.index() != After.index() || Before.index() != After.index())
	{
		Target = After;
		return;
	}
	std::visit(
		[&](auto& Value)
		{
			using T = std::decay_t<decltype(Value)>;
			if constexpr (std::is_same_v<T, glm::vec2> || std::is_same_v<T, glm::vec3> ||
						  std::is_same_v<T, glm::vec4> || std::is_same_v<T, glm::quat>)
			{
				ApplyChange(Value, std::get<T>(Before), std::get<T>(After));
			}
			else
			{
				Value = std::get<T>(After);
			}
		},
		Target);
}

const FScriptField* FindField(const FScriptEntry& Entry, const std::string& Name)
{
	const auto Found = std::find_if(
		Entry.Fields.begin(), Entry.Fields.end(), [&Name](const FScriptField& Field) { return Field.Name == Name; });
	return Found != Entry.Fields.end() ? &*Found : nullptr;
}

void ApplyChange(FScriptEntry& Target, const FScriptEntry& Before, const FScriptEntry& After)
{
	if (Before.ClassName != After.ClassName)
	{
		Target.ClassName = After.ClassName;
	}
	for (const FScriptField& Field : After.Fields)
	{
		const FScriptField* const Old = FindField(Before, Field.Name);
		if (Old != nullptr && Old->Value == Field.Value)
		{
			continue;
		}
		const FScriptField* const Own = FindField(Target, Field.Name);
		FDynamicValue Value = Field.Value;
		if (Old != nullptr && Own != nullptr)
		{
			Value = Own->Value;
			ApplyChange(Value, Old->Value, Field.Value);
		}
		SetScriptFieldValue(Target, Field.Name, Value);
	}
	for (const FScriptField& Field : Before.Fields)
	{
		if (FindField(After, Field.Name) == nullptr)
		{
			ResetScriptField(Target, Field.Name);
		}
	}
}

void ApplyChange(std::vector<FScriptEntry>& Target,
				 const std::vector<FScriptEntry>& Before,
				 const std::vector<FScriptEntry>& After)
{
	if (!HaveSameClasses(Target, Before))
	{
		return;
	}
	if (After.size() < Before.size())
	{
		// The panel removes one at a time: the first that is not where it was.
		const auto Removed = std::mismatch(After.begin(), After.end(), Before.begin()).second - Before.begin();
		Target.erase(Target.begin() + Removed);
		return;
	}
	for (size_t Index = 0; Index < Before.size(); ++Index)
	{
		ApplyChange(Target[Index], Before[Index], After[Index]);
	}
	Target.insert(Target.end(), After.begin() + static_cast<std::ptrdiff_t>(Before.size()), After.end());
}
} // namespace

FPropertyValue GetPropertyValue(const FPropertyInfo& Property, const void* Component)
{
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			return FDynamicValue(Property.GetRef<bool>(Component));
		case EPropertyType::Int32:
			return FDynamicValue(Property.GetRef<int32>(Component));
		case EPropertyType::UInt32:
			return FDynamicValue(Property.GetRef<uint32>(Component));
		case EPropertyType::Float:
			return FDynamicValue(Property.GetRef<float>(Component));
		case EPropertyType::Vec2:
			return FDynamicValue(Property.GetRef<glm::vec2>(Component));
		case EPropertyType::Vec3:
			return FDynamicValue(Property.GetRef<glm::vec3>(Component));
		case EPropertyType::Vec4:
			return FDynamicValue(Property.GetRef<glm::vec4>(Component));
		case EPropertyType::Quat:
			return FDynamicValue(Property.GetRef<glm::quat>(Component));
		case EPropertyType::String:
			return FDynamicValue(Property.GetRef<std::string>(Component));
		case EPropertyType::Entity:
			return FDynamicValue(Property.GetRef<FEntity>(Component));
		case EPropertyType::Asset:
			return FDynamicValue(FAssetRef{Property.AssetType, Property.GetRef<uint32>(Component)});
		case EPropertyType::Enum:
			return Property.GetEnumValue(Component);
		case EPropertyType::Scripts:
			break;
	}
	return *static_cast<const std::vector<FScriptEntry>*>(Property.Access(const_cast<void*>(Component)));
}

void ApplyPropertyChange(const FPropertyInfo& Property,
						 void* Component,
						 const FPropertyValue& Before,
						 const FPropertyValue& After)
{
	if (Before == After)
	{
		return;
	}
	const bool bColor = Property.HasFlag(EPropertyFlags::Color);
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			Property.GetRef<bool>(Component) = As<bool>(After);
			break;
		case EPropertyType::Int32:
			Property.GetRef<int32>(Component) = As<int32>(After);
			break;
		case EPropertyType::UInt32:
		{
			uint32& Target = Property.GetRef<uint32>(Component);
			const uint32 Changed =
				Property.HasFlag(EPropertyFlags::Bits) ? As<uint32>(Before) ^ As<uint32>(After) : 0xFFFFFFFFu;
			Target = (Target & ~Changed) | (As<uint32>(After) & Changed);
			break;
		}
		case EPropertyType::Float:
			Property.GetRef<float>(Component) = As<float>(After);
			break;
		case EPropertyType::Vec2:
			ApplyChange(Property.GetRef<glm::vec2>(Component), As<glm::vec2>(Before), As<glm::vec2>(After));
			break;
		case EPropertyType::Vec3:
			if (bColor)
			{
				Property.GetRef<glm::vec3>(Component) = As<glm::vec3>(After);
				break;
			}
			ApplyChange(Property.GetRef<glm::vec3>(Component), As<glm::vec3>(Before), As<glm::vec3>(After));
			break;
		case EPropertyType::Vec4:
			if (bColor)
			{
				Property.GetRef<glm::vec4>(Component) = As<glm::vec4>(After);
				break;
			}
			ApplyChange(Property.GetRef<glm::vec4>(Component), As<glm::vec4>(Before), As<glm::vec4>(After));
			break;
		case EPropertyType::Quat:
			ApplyChange(Property.GetRef<glm::quat>(Component), As<glm::quat>(Before), As<glm::quat>(After));
			break;
		case EPropertyType::String:
			Property.GetRef<std::string>(Component) = As<std::string>(After);
			break;
		case EPropertyType::Entity:
			Property.GetRef<FEntity>(Component) = As<FEntity>(After);
			break;
		case EPropertyType::Asset:
			Property.GetRef<uint32>(Component) = As<FAssetRef>(After).Id;
			break;
		case EPropertyType::Enum:
			Property.SetEnumValue(Component, std::get<int64>(After));
			break;
		case EPropertyType::Scripts:
			ApplyChange(*static_cast<std::vector<FScriptEntry>*>(Property.Access(Component)),
						std::get<std::vector<FScriptEntry>>(Before),
						std::get<std::vector<FScriptEntry>>(After));
			break;
	}
}

bool HaveSameClasses(const std::vector<FScriptEntry>& A, const std::vector<FScriptEntry>& B)
{
	return std::equal(A.begin(),
					  A.end(),
					  B.begin(),
					  B.end(),
					  [](const FScriptEntry& First, const FScriptEntry& Second)
					  { return First.ClassName == Second.ClassName; });
}
