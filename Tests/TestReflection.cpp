#include <doctest/doctest.h>

#include "Core/Components.h"
#include "Core/EngineTypes.h"
#include "Core/Reflection.h"
#include "Core/Scene.h"

#include <set>

namespace
{
enum class EReflectMode : int16
{
	Below = -5,
	Zero = 0,
	Above = 300,
};

/** Covers every property type. */
struct FReflectTestComponent
{
	bool bFlag = false;
	int32 Count = -3;
	uint32 Mask = 7;
	float Speed = 1.5f;
	glm::vec2 Size{1.0f, 2.0f};
	glm::vec3 Tint{0.5f};
	glm::vec4 Rect{0.0f};
	glm::quat Spin{1.0f, 0.0f, 0.0f, 0.0f};
	std::string Label = "Default";
	EReflectMode Mode = EReflectMode::Zero;
	FEntity Target = NullEntity;
	uint32 MeshId = InvalidMeshId;
};

struct FUnregisteredComponent
{
	int32 Value = 0;
};

void RegisterTestTypes(FTypeRegistry& Types)
{
	Types.RegisterEnum<EReflectMode>("ReflectMode",
									 {
										 {"Below", EReflectMode::Below},
										 {"Zero", EReflectMode::Zero},
										 {"Above", EReflectMode::Above},
									 });
	Types.RegisterComponent<FReflectTestComponent>("ReflectTest", "Every property type")
		.Property<&FReflectTestComponent::bFlag>("Flag", "A switch")
		.Property<&FReflectTestComponent::Count>("Count")
		.Property<&FReflectTestComponent::Mask>("Mask")
		.Property<&FReflectTestComponent::Speed>("Speed")
		.Property<&FReflectTestComponent::Size>("Size")
		.Property<&FReflectTestComponent::Tint>("Tint", "", EPropertyFlags::Color)
		.Property<&FReflectTestComponent::Rect>("Rect", "", EPropertyFlags::Transient)
		.Property<&FReflectTestComponent::Spin>("Spin")
		.Property<&FReflectTestComponent::Label>("Label")
		.Property<&FReflectTestComponent::Mode>("Mode")
		.Property<&FReflectTestComponent::Target>("Target")
		.AssetProperty<&FReflectTestComponent::MeshId>("Mesh", EAssetType::Mesh, "What to draw");
}
} // namespace

TEST_CASE("Reflection describes every property type of a registered component in declaration order")
{
	FTypeRegistry Types;
	RegisterTestTypes(Types);

	const FComponentTypeInfo* Info = Types.FindComponentType("ReflectTest");
	REQUIRE(Info != nullptr);
	CHECK(Info == Types.FindComponentType<FReflectTestComponent>());
	CHECK(Info == Types.FindComponentTypeById(GetComponentTypeId<FReflectTestComponent>()));
	CHECK(Info->Description == "Every property type");

	const std::vector<std::pair<std::string, EPropertyType>> Expected = {
		{"Flag", EPropertyType::Bool},
		{"Count", EPropertyType::Int32},
		{"Mask", EPropertyType::UInt32},
		{"Speed", EPropertyType::Float},
		{"Size", EPropertyType::Vec2},
		{"Tint", EPropertyType::Vec3},
		{"Rect", EPropertyType::Vec4},
		{"Spin", EPropertyType::Quat},
		{"Label", EPropertyType::String},
		{"Mode", EPropertyType::Enum},
		{"Target", EPropertyType::Entity},
		{"Mesh", EPropertyType::Asset},
	};
	REQUIRE(Info->Properties.size() == Expected.size());
	for (size_t Index = 0; Index < Expected.size(); ++Index)
	{
		CAPTURE(Index);
		CHECK(Info->Properties[Index].Name == Expected[Index].first);
		CHECK(Info->Properties[Index].Type == Expected[Index].second);
	}

	CHECK(Info->FindProperty("Flag")->Description == "A switch");
	CHECK(Info->FindProperty("Tint")->HasFlag(EPropertyFlags::Color));
	CHECK_FALSE(Info->FindProperty("Tint")->HasFlag(EPropertyFlags::Transient));
	CHECK(Info->FindProperty("Rect")->HasFlag(EPropertyFlags::Transient));
	CHECK(Info->FindProperty("Mesh")->AssetType == EAssetType::Mesh);
	CHECK(Info->FindProperty("Mode")->Enum == Types.FindEnum<EReflectMode>());
	CHECK(Info->FindProperty("Mode")->EnumSize == 2);
	CHECK(Info->FindProperty("Mode")->bEnumSigned);
	CHECK(Info->FindProperty("Missing") == nullptr);
	CHECK(Types.FindComponentType("Missing") == nullptr);
	CHECK(Types.FindComponentType<FUnregisteredComponent>() == nullptr);
}

TEST_CASE("Reflected properties read and write the component they belong to")
{
	FTypeRegistry Types;
	RegisterTestTypes(Types);
	const FComponentTypeInfo& Info = *Types.FindComponentType<FReflectTestComponent>();

	FReflectTestComponent Component;
	Info.FindProperty("Flag")->GetRef<bool>(&Component) = true;
	Info.FindProperty("Count")->GetRef<int32>(&Component) = 42;
	Info.FindProperty("Speed")->GetRef<float>(&Component) = 9.0f;
	Info.FindProperty("Spin")->GetRef<glm::quat>(&Component) = glm::quat(0.0f, 1.0f, 0.0f, 0.0f);
	Info.FindProperty("Label")->GetRef<std::string>(&Component) = "Changed";
	Info.FindProperty("Mesh")->GetRef<uint32>(&Component) = 12;
	CHECK(Component.bFlag);
	CHECK(Component.Count == 42);
	CHECK(Component.Speed == 9.0f);
	CHECK(Component.Spin.x == 1.0f);
	CHECK(Component.Label == "Changed");
	CHECK(Component.MeshId == 12);

	const FReflectTestComponent& ConstComponent = Component;
	CHECK(Info.FindProperty("Mask")->GetRef<uint32>(&ConstComponent) == 7);
	CHECK(Info.FindProperty("Size")->GetRef<glm::vec2>(&ConstComponent).y == 2.0f);

	// The wrong storage type is a programming error.
	CHECK_THROWS([&] { (void)Info.FindProperty("Speed")->GetRef<int32>(&Component); }());
	CHECK_THROWS([&] { (void)Info.FindProperty("Count")->GetRef<uint32>(&Component); }());
}

TEST_CASE("Reflected enums convert to and from their signed and unsigned integer values")
{
	FTypeRegistry Types;
	RegisterTestTypes(Types);
	RegisterEngineTypes(Types);

	const FEnumInfo* Mode = Types.FindEnum("ReflectMode");
	REQUIRE(Mode != nullptr);
	CHECK(Mode == Types.FindEnum<EReflectMode>());
	CHECK(Mode->FindByName("Below")->Value == -5);
	CHECK(Mode->FindByValue(300)->Name == "Above");
	CHECK(Mode->FindByName("Sideways") == nullptr);
	CHECK(Mode->FindByValue(1) == nullptr);

	const FPropertyInfo& ModeProperty = *Types.FindComponentType("ReflectTest")->FindProperty("Mode");
	FReflectTestComponent Component;
	CHECK(ModeProperty.GetEnumValue(&Component) == 0);
	ModeProperty.SetEnumValue(&Component, -5);
	CHECK(Component.Mode == EReflectMode::Below);
	CHECK(ModeProperty.GetEnumValue(&Component) == -5);
	ModeProperty.SetEnumValue(&Component, 300);
	CHECK(Component.Mode == EReflectMode::Above);
	CHECK_THROWS([&] { ModeProperty.SetEnumValue(&Component, 7); }());
	CHECK_THROWS([&]
				 { (void)Types.FindComponentType("ReflectTest")->FindProperty("Count")->GetEnumValue(&Component); }());

	const FPropertyInfo& BodyType = *Types.FindComponentType("RigidBody")->FindProperty("Type");
	FRigidBodyComponent Body;
	CHECK(BodyType.GetEnumValue(&Body) == static_cast<int64>(EBodyType::Dynamic));
	BodyType.SetEnumValue(&Body, static_cast<int64>(EBodyType::Kinematic));
	CHECK(Body.Type == EBodyType::Kinematic);
	CHECK_FALSE(BodyType.bEnumSigned);
	CHECK(BodyType.EnumSize == 1);
}

TEST_CASE("Component type infos add, find and remove components without knowing their C++ type")
{
	FTypeRegistry Types;
	RegisterTestTypes(Types);
	const FComponentTypeInfo& Info = *Types.FindComponentType<FReflectTestComponent>();

	FScene Scene;
	FRegistry& Registry = Scene.GetRegistry();
	const FEntity Entity = Scene.CreateEntity("Thing");
	CHECK_FALSE(Info.Has(Registry, Entity));
	CHECK(Info.Find(Registry, Entity) == nullptr);

	void* Added = Info.FindOrAdd(Registry, Entity);
	REQUIRE(Added != nullptr);
	CHECK(Info.Has(Registry, Entity));
	CHECK(Added == &Registry.GetComponent<FReflectTestComponent>(Entity));
	CHECK(static_cast<FReflectTestComponent*>(Added)->Label == "Default");
	CHECK(Info.FindOrAdd(Registry, Entity) == Added);

	const FRegistry& ConstRegistry = Registry;
	CHECK(Info.Find(ConstRegistry, Entity) == Added);

	Info.Remove(Registry, Entity);
	CHECK_FALSE(Info.Has(Registry, Entity));
	Info.Remove(Registry, Entity);

	CHECK_THROWS([&] { (void)Info.FindOrAdd(Registry, NullEntity); }());
}

TEST_CASE("Type registration rejects duplicates and invalid descriptions")
{
	FTypeRegistry Types;
	RegisterTestTypes(Types);

	CHECK_THROWS([&] { Types.RegisterComponent<FReflectTestComponent>("Again"); }());
	CHECK_THROWS([&] { Types.RegisterComponent<FUnregisteredComponent>("ReflectTest"); }());
	CHECK_THROWS([&] { Types.RegisterEnum<EReflectMode>("Other", {{"Zero", EReflectMode::Zero}}); }());

	FTypeRegistry Fresh;
	CHECK_THROWS([&] { Fresh.RegisterComponent<FUnregisteredComponent>(""); }());
	CHECK_THROWS([&] { Fresh.RegisterEnum<EReflectMode>("Empty", {}); }());
	CHECK_THROWS(
		[&] { Fresh.RegisterEnum<EReflectMode>("Twice", {{"A", EReflectMode::Zero}, {"A", EReflectMode::Above}}); }());
	CHECK_THROWS([&] { Fresh.RegisterEnum<EColliderShape>("", {{"Box", EColliderShape::Box}}); }());

	FTypeRegistry Properties;
	auto Builder = Properties.RegisterComponent<FReflectTestComponent>("ReflectTest");
	Builder.Property<&FReflectTestComponent::Count>("Count");
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Mask>("Count"); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Mask>(""); }());
	// The enum must be registered before a property can use it.
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Mode>("Mode"); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Speed>("Speed", "", EPropertyFlags::Color); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Size>("Size", "", EPropertyFlags::Bits); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Size>("Lines", "", EPropertyFlags::MultiLine); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Size>("Hand", "", EPropertyFlags::Bone); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Size>("Rules", "", EPropertyFlags::GameMode); }());
	CHECK_THROWS([&] { Builder.Property<&FReflectTestComponent::Size>("Next", "", EPropertyFlags::SceneFile); }());
}

TEST_CASE("Type registries are independent of each other")
{
	FTypeRegistry First;
	RegisterTestTypes(First);
	FTypeRegistry Second;
	CHECK(Second.FindComponentType("ReflectTest") == nullptr);
	CHECK(Second.FindComponentType<FReflectTestComponent>() == nullptr);
	CHECK(Second.FindEnum<EReflectMode>() == nullptr);
	RegisterTestTypes(Second);
	CHECK(Second.FindComponentType("ReflectTest") != First.FindComponentType("ReflectTest"));

	// Each registry has its own infos, but they identify the same C++ types, so tools can tell them apart from
	// different types that happen to share a name.
	CHECK(Second.FindComponentType("ReflectTest")->ComponentTypeId ==
		  First.FindComponentType("ReflectTest")->ComponentTypeId);
	CHECK(Second.FindEnum<EReflectMode>()->TypeId == First.FindEnum<EReflectMode>()->TypeId);
	CHECK(First.FindEnum<EReflectMode>()->TypeId == GetReflectedTypeId<EReflectMode>());
	CHECK(First.FindEnum<EReflectMode>() != Second.FindEnum<EReflectMode>());
}

TEST_CASE("Engine types cover every engine component with distinct, reachable properties")
{
	FTypeRegistry Types;
	RegisterEngineTypes(Types);

	std::vector<std::string> Names;
	for (const std::unique_ptr<FComponentTypeInfo>& Info : Types.GetComponentTypes())
	{
		Names.push_back(Info->Name);
	}
	CHECK(Names == std::vector<std::string>{"Transform",
											"Camera",
											"DirectionalLight",
											"PointLight",
											"SpotLight",
											"Environment",
											"Fog",
											"MeshRenderer",
											"Collider",
											"NavMeshBounds",
											"RigidBody",
											"Character",
											"Joint",
											"AnimationPlayer",
											"AnimationLayer",
											"BoneAttachment",
											"ParticleSystem",
											"Trail",
											"AudioSource",
											"ReverbZone",
											"AudioListener",
											"Widget",
											"TextBlock",
											"Image",
											"ProgressBar",
											"Button",
											"Script",
											"Actor",
											"WorldSettings",
											"LevelStreaming"});
	CHECK(Types.GetEnums().size() == 17);
	CHECK(Types.FindComponentType<FNameComponent>() == nullptr);
	CHECK(Types.FindComponentType<FHierarchyComponent>() == nullptr);

	// Every property resolves to its own address inside a real component.
	FScene Scene;
	const FEntity Entity = Scene.CreateEntity("Everything");
	for (const std::unique_ptr<FComponentTypeInfo>& Info : Types.GetComponentTypes())
	{
		CAPTURE(Info->Name);
		CHECK_FALSE(Info->Description.empty());
		void* Component = Info->FindOrAdd(Scene.GetRegistry(), Entity);
		std::set<void*> Addresses;
		for (const FPropertyInfo& Property : Info->Properties)
		{
			CAPTURE(Property.Name);
			void* Address = Property.Access(Component);
			CHECK(Address >= Component);
			CHECK(Addresses.insert(Address).second);
			if (Property.Type == EPropertyType::Enum)
			{
				CHECK(Property.Enum->FindByValue(Property.GetEnumValue(Component)) != nullptr);
			}
		}
	}

	const FComponentTypeInfo& Mesh = *Types.FindComponentType("MeshRenderer");
	CHECK(Mesh.FindProperty("Mesh")->Type == EPropertyType::Asset);
	CHECK(Mesh.FindProperty("Texture")->AssetType == EAssetType::Texture);
	CHECK(Mesh.FindProperty("BaseColor")->HasFlag(EPropertyFlags::Color));
	CHECK(Mesh.FindProperty("EmissiveColor")->HasFlag(EPropertyFlags::Color));
	for (const char* Map :
		 {"NormalTexture", "MetallicTexture", "RoughnessTexture", "OcclusionTexture", "EmissiveTexture"})
	{
		CHECK(Mesh.FindProperty(Map)->AssetType == EAssetType::Texture);
	}
	for (const char* Channel : {"MetallicChannel", "RoughnessChannel", "OcclusionChannel"})
	{
		CHECK(Mesh.FindProperty(Channel)->Enum->Entries.size() == 4);
	}
	CHECK(Types.FindComponentType("AudioSource")->FindProperty("Sound")->AssetType == EAssetType::Sound);
	CHECK(Types.FindComponentType("Environment")->FindProperty("Map")->AssetType == EAssetType::Environment);
	CHECK(Types.FindComponentType("TextBlock")->FindProperty("Text")->HasFlag(EPropertyFlags::MultiLine));
	CHECK(Types.FindComponentType("TextBlock")->FindProperty("Font")->AssetType == EAssetType::Font);
	CHECK(Types.FindComponentType("TextBlock")->FindProperty("Color")->HasFlag(EPropertyFlags::Color));
	CHECK(Types.FindComponentType("TextBlock")->FindProperty("Justification")->Enum->Entries.size() == 3);
	CHECK(Types.FindComponentType("TextBlock")->FindProperty("VerticalAlignment")->Enum->Entries.size() == 3);
	CHECK(Types.FindComponentType("Image")->FindProperty("Texture")->AssetType == EAssetType::Texture);
	CHECK(Types.FindComponentType("Image")->FindProperty("Color")->HasFlag(EPropertyFlags::Color));
	CHECK(Types.FindComponentType("ProgressBar")->FindProperty("FillTexture")->AssetType == EAssetType::Texture);
	CHECK(Types.FindComponentType("ProgressBar")->FindProperty("FillColor")->HasFlag(EPropertyFlags::Color));
	CHECK(Types.FindComponentType("Button")->FindProperty("HoveredColor")->HasFlag(EPropertyFlags::Color));
	CHECK(Types.FindComponentType("Button")->FindProperty("State")->HasFlag(EPropertyFlags::Transient));
	const FComponentTypeInfo& Player = *Types.FindComponentType("AnimationPlayer");
	CHECK(Player.FindProperty("Skeleton")->AssetType == EAssetType::Skeleton);
	CHECK(Player.FindProperty("Animation")->AssetType == EAssetType::Animation);
	CHECK(Player.FindProperty("Finished")->HasFlag(EPropertyFlags::Transient));
	CHECK(Types.FindComponentType("BoneAttachment")->FindProperty("Bone")->HasFlag(EPropertyFlags::Bone));
	CHECK(Types.FindComponentType("WorldSettings")->FindProperty("GameMode")->HasFlag(EPropertyFlags::GameMode));
	const FComponentTypeInfo& Script = *Types.FindComponentType("Script");
	REQUIRE(Script.Properties.size() == 1);
	CHECK(Script.FindProperty("Scripts")->Type == EPropertyType::Scripts);
	CHECK(Types.FindComponentType("Collider")->FindProperty("Shape")->Enum->Entries.size() == 5);
	CHECK(Types.FindComponentType("Collider")->FindProperty("Layers")->HasFlag(EPropertyFlags::Bits));
	CHECK(Types.FindComponentType("Collider")->FindProperty("CollidesWith")->HasFlag(EPropertyFlags::Bits));

	FRigidBodyComponent Body;
	Types.FindComponentType("RigidBody")->FindProperty("Mass")->GetRef<float>(&Body) = 80.0f;
	CHECK(Body.Mass == 80.0f);
}

TEST_CASE("Property and asset types have display names")
{
	CHECK(std::string(LexToString(EPropertyType::Quat)) == "Quat");
	CHECK(std::string(LexToString(EPropertyType::Asset)) == "Asset");
	CHECK(std::string(LexToString(EAssetType::Sound)) == "Sound");
	CHECK(std::string(LexToString(EAssetType::Environment)) == "Environment");
	CHECK(std::string(LexToString(EAssetType::Font)) == "Font");
	CHECK(std::string(LexToString(EAssetType::Skeleton)) == "Skeleton");
	CHECK(std::string(LexToString(EAssetType::Animation)) == "Animation");
	CHECK(std::string(LexToString(EPropertyType::Scripts)) == "Scripts");
}

TEST_CASE("Property and asset type names parse back, and nothing else does")
{
	for (uint8 Index = 0; Index <= static_cast<uint8>(EPropertyType::Scripts); ++Index)
	{
		const EPropertyType Type = static_cast<EPropertyType>(Index);
		EPropertyType Parsed = EPropertyType::Bool;
		CHECK(LexFromString(LexToString(Type), Parsed));
		CHECK(Parsed == Type);
	}
	for (size_t Index = 0; Index < NumAssetTypes; ++Index)
	{
		const EAssetType Type = static_cast<EAssetType>(Index);
		EAssetType Parsed = EAssetType::Mesh;
		CHECK(LexFromString(LexToString(Type), Parsed));
		CHECK(Parsed == Type);
	}

	EPropertyType Property = EPropertyType::Vec3;
	for (const char* Text : {"", "float", "Floats", "Unknown", " Float"})
	{
		CAPTURE(Text);
		CHECK_FALSE(LexFromString(Text, Property));
	}
	CHECK(Property == EPropertyType::Vec3);
	EAssetType Asset = EAssetType::Sound;
	CHECK_FALSE(LexFromString("mesh", Asset));
	CHECK(Asset == EAssetType::Sound);
}

TEST_CASE("Dynamic values report the property type they hold and default to empty values")
{
	CHECK(GetDynamicValueType(FDynamicValue(true)) == EPropertyType::Bool);
	CHECK(GetDynamicValueType(FDynamicValue(int32(-3))) == EPropertyType::Int32);
	CHECK(GetDynamicValueType(FDynamicValue(uint32(3))) == EPropertyType::UInt32);
	CHECK(GetDynamicValueType(FDynamicValue(1.5f)) == EPropertyType::Float);
	CHECK(GetDynamicValueType(FDynamicValue(glm::vec2(1.0f))) == EPropertyType::Vec2);
	CHECK(GetDynamicValueType(FDynamicValue(glm::vec3(1.0f))) == EPropertyType::Vec3);
	CHECK(GetDynamicValueType(FDynamicValue(glm::vec4(1.0f))) == EPropertyType::Vec4);
	CHECK(GetDynamicValueType(FDynamicValue(glm::quat(1.0f, 0.0f, 0.0f, 0.0f))) == EPropertyType::Quat);
	CHECK(GetDynamicValueType(FDynamicValue(std::string("text"))) == EPropertyType::String);
	CHECK(GetDynamicValueType(FDynamicValue(FEntity{4, 2})) == EPropertyType::Entity);
	CHECK(GetDynamicValueType(FDynamicValue(FAssetRef{EAssetType::Sound, 9})) == EPropertyType::Asset);

	for (uint8 Index = 0; Index <= static_cast<uint8>(EPropertyType::Scripts); ++Index)
	{
		const EPropertyType Type = static_cast<EPropertyType>(Index);
		CAPTURE(LexToString(Type));
		const std::optional<FDynamicValue> Value = MakeDynamicValue(Type, EAssetType::Texture);
		if (Type == EPropertyType::Enum || Type == EPropertyType::Scripts)
		{
			CHECK_FALSE(Value.has_value());
			continue;
		}
		REQUIRE(Value.has_value());
		CHECK(GetDynamicValueType(*Value) == Type);
	}
	CHECK(*MakeDynamicValue(EPropertyType::Quat) == FDynamicValue(glm::quat(1.0f, 0.0f, 0.0f, 0.0f)));
	CHECK(*MakeDynamicValue(EPropertyType::Entity) == FDynamicValue(NullEntity));
	CHECK(*MakeDynamicValue(EPropertyType::Asset, EAssetType::Texture) ==
		  FDynamicValue(FAssetRef{EAssetType::Texture, InvalidAssetId}));
	CHECK(*MakeDynamicValue(EPropertyType::String) == FDynamicValue(std::string()));
}
