#include "Scripting/ScriptBindingGenerator.h"

#include "Core/EngineTypes.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <set>
#include <string_view>

namespace
{
/** Type names the hand-written C# API (Engine/Managed/PolygonPounder.Scripting) already defines. */
constexpr auto ReservedTypeNames = std::to_array<std::string_view>({
	"Asset",
	"AssetFieldAttribute",
	"Assets",
	"AssetType",
	"Audio",
	"Bindings",
	"ComponentType",
	"Entity",
	"IComponent",
	"Input",
	"Key",
	"Log",
	"MouseButton",
	"Navigation",
	"NavigationPath",
	"Physics",
	"RaycastHit",
	"Scene",
	"Script",
	"Time",
	"Internal",
});

/** Members every generated struct has (or inherits from System.ValueType). */
constexpr auto ReservedMemberNames = std::to_array<std::string_view>({
	"Entity",
	"ComponentType",
	"FromEntity",
	"Equals",
	"GetHashCode",
	"GetType",
	"ToString",
});

/** C# keywords that are valid identifier spellings and therefore need avoiding. */
constexpr auto Keywords = std::to_array<std::string_view>({
	"abstract", "as",	   "base",	  "bool",		"break",	"byte",		"case",		 "catch",	  "char",
	"checked",	"class",   "const",	  "continue",	"decimal",	"default",	"delegate",	 "do",		  "double",
	"else",		"enum",	   "event",	  "explicit",	"extern",	"false",	"finally",	 "fixed",	  "float",
	"for",		"foreach", "goto",	  "if",			"implicit", "in",		"int",		 "interface", "internal",
	"is",		"lock",	   "long",	  "namespace",	"new",		"null",		"object",	 "operator",  "out",
	"override", "params",  "private", "protected",	"public",	"readonly", "ref",		 "return",	  "sbyte",
	"sealed",	"short",   "sizeof",  "stackalloc", "static",	"string",	"struct",	 "switch",	  "this",
	"throw",	"true",	   "try",	  "typeof",		"uint",		"ulong",	"unchecked", "unsafe",	  "ushort",
	"using",	"virtual", "void",	  "volatile",	"while",
});

template <size_t N>
bool Contains(const std::array<std::string_view, N>& Names, std::string_view Name)
{
	return std::find(Names.begin(), Names.end(), Name) != Names.end();
}

bool IsIdentifier(std::string_view Name)
{
	if (Name.empty() || Contains(Keywords, Name))
	{
		return false;
	}
	const auto IsLetter = [](char C) { return (C >= 'A' && C <= 'Z') || (C >= 'a' && C <= 'z') || C == '_'; };
	const auto IsDigit = [](char C) { return C >= '0' && C <= '9'; };
	return IsLetter(Name.front()) &&
		   std::all_of(Name.begin(), Name.end(), [&](char C) { return IsLetter(C) || IsDigit(C); });
}

/** The namespace of the engine's hand-written C# API and of its generated bindings. */
constexpr std::string_view EngineNamespace = "PolygonPounder";

/** A C# namespace name: identifiers separated by dots. */
bool IsNamespace(std::string_view Name)
{
	if (Name.empty())
	{
		return false;
	}
	size_t Start = 0;
	while (true)
	{
		const size_t Dot = Name.find('.', Start);
		if (!IsIdentifier(Name.substr(Start, Dot == std::string_view::npos ? std::string_view::npos : Dot - Start)))
		{
			return false;
		}
		if (Dot == std::string_view::npos)
		{
			return true;
		}
		Start = Dot + 1;
	}
}

std::string EscapeXml(std::string_view Text)
{
	std::string Escaped;
	for (char C : Text)
	{
		switch (C)
		{
			case '&':
				Escaped += "&amp;";
				break;
			case '<':
				Escaped += "&lt;";
				break;
			case '>':
				Escaped += "&gt;";
				break;
			default:
				Escaped += C;
		}
	}
	return Escaped;
}

std::string EscapeString(std::string_view Text)
{
	std::string Escaped;
	for (char C : Text)
	{
		if (C == '"' || C == '\\')
		{
			Escaped += '\\';
		}
		Escaped += C;
	}
	return Escaped;
}

std::string GetPropertyName(const FComponentTypeInfo& Type, const FPropertyInfo& Property)
{
	if (Property.Name == GetScriptComponentName(Type) || Contains(ReservedMemberNames, Property.Name))
	{
		return Property.Name + "Value";
	}
	return Property.Name;
}

/**
 * Script lists get no C# property: scripts edit them through Entity.AddScript and RemoveScript, read their own
 * fields directly, and the saved field values are the editor's business.
 */
bool HasScriptProperty(const FPropertyInfo& Property)
{
	return Property.Type != EPropertyType::Scripts;
}

/** The C# type of a property, plus how its getter and setter read and write it. */
struct FPropertyCode
{
	std::string Type;
	std::string Getter;
	std::string Setter;
};

FPropertyCode GetPropertyCode(const FPropertyInfo& Property, const std::string& Index)
{
	const std::string Args = "Entity, s_ComponentType, " + Index;
	const auto Plain = [&Args](const char* CSharpType) -> FPropertyCode
	{
		return {CSharpType,
				std::string("ComponentAccess.Get<") + CSharpType + ">(" + Args + ")",
				"ComponentAccess.Set(" + Args + ", value)"};
	};
	switch (Property.Type)
	{
		case EPropertyType::Bool:
			return {"bool", "ComponentAccess.GetBool(" + Args + ")", "ComponentAccess.SetBool(" + Args + ", value)"};
		case EPropertyType::Int32:
			return Plain("int");
		case EPropertyType::UInt32:
			return Plain("uint");
		case EPropertyType::Float:
			return Plain("float");
		case EPropertyType::Vec2:
			return Plain("Vector2");
		case EPropertyType::Vec3:
			return Plain("Vector3");
		case EPropertyType::Vec4:
			return Plain("Vector4");
		case EPropertyType::Quat:
			return Plain("Quaternion");
		case EPropertyType::String:
			return {
				"string", "ComponentAccess.GetString(" + Args + ")", "ComponentAccess.SetString(" + Args + ", value)"};
		case EPropertyType::Enum:
			return {Property.Enum->Name,
					"(" + Property.Enum->Name + ")ComponentAccess.Get<long>(" + Args + ")",
					"ComponentAccess.Set(" + Args + ", (long)value)"};
		case EPropertyType::Entity:
			return {
				"Entity", "ComponentAccess.GetEntity(" + Args + ")", "ComponentAccess.SetEntity(" + Args + ", value)"};
		case EPropertyType::Asset:
		{
			const std::string AssetType = std::string("AssetType.") + LexToString(Property.AssetType);
			return {"Asset",
					"ComponentAccess.GetAsset(" + Args + ", " + AssetType + ")",
					"ComponentAccess.SetAsset(" + Args + ", " + AssetType + ", value)"};
		}
		case EPropertyType::Scripts:
			break;
	}
	return Plain("int");
}
} // namespace

std::string GetScriptComponentName(const FComponentTypeInfo& Type)
{
	return Contains(ReservedTypeNames, Type.Name) ? Type.Name + "Component" : Type.Name;
}

bool GenerateScriptBindings(const FTypeRegistry& Types, std::string& OutSource, std::string& OutError)
{
	return GenerateScriptBindings(Types, FScriptBindingOptions{}, OutSource, OutError);
}

bool GenerateScriptBindings(const FTypeRegistry& Types,
							const FScriptBindingOptions& Options,
							std::string& OutSource,
							std::string& OutError)
{
	if (!IsNamespace(Options.Namespace))
	{
		OutError = "Namespace \"" + Options.Namespace + "\" is not a C# namespace name";
		return false;
	}
	const bool bEngine = Options.Namespace == EngineNamespace;
	const FTypeRegistry* const Exclude = Options.Exclude;
	// Excluded types are the same C++ types, not merely the same names: a game type that reuses an engine name is a
	// collision, reported below.
	const auto IsExcludedEnum = [Exclude](const FEnumInfo& Enum)
	{
		const FEnumInfo* Found = Exclude != nullptr ? Exclude->FindEnum(Enum.Name) : nullptr;
		return Found != nullptr && Found->TypeId == Enum.TypeId;
	};
	const auto IsExcludedComponent = [Exclude](const FComponentTypeInfo& Type)
	{ return Exclude != nullptr && Exclude->FindComponentTypeById(Type.ComponentTypeId) != nullptr; };

	std::set<std::string> TypeNames;
	// The excluded types' C# names are taken too: game code sees them through "using PolygonPounder;".
	if (Exclude != nullptr)
	{
		for (const std::unique_ptr<FEnumInfo>& Enum : Exclude->GetEnums())
		{
			TypeNames.insert(Enum->Name);
		}
		for (const std::unique_ptr<FComponentTypeInfo>& Type : Exclude->GetComponentTypes())
		{
			TypeNames.insert(GetScriptComponentName(*Type));
		}
	}
	const auto ClaimTypeName = [&](const std::string& Name, const char* What) -> bool
	{
		if (!IsIdentifier(Name))
		{
			OutError = std::string(What) + " name \"" + Name + "\" is not a C# identifier";
			return false;
		}
		if (Contains(ReservedTypeNames, Name) || !TypeNames.insert(Name).second)
		{
			OutError = std::string(What) + " name \"" + Name + "\" is already used by another C# type";
			return false;
		}
		return true;
	};

	std::string Code;
	Code += "// <auto-generated>\n";
	if (bEngine)
	{
		Code += "// Generated by PolygonPounderBindGen from the engine's reflected types. Do not edit: change the\n";
		Code += "// registration (Engine/Source/Core/EngineTypes.cpp) and rebuild.\n";
	}
	else
	{
		Code += "// Generated from the game's reflected types (RunScriptBindingTool). Do not edit: change the game's\n";
		Code += "// type registration and rebuild.\n";
	}
	Code += "// </auto-generated>\n\n";
	Code += "#nullable enable\n\n";
	Code += "using System.Numerics;\n";
	if (!bEngine)
	{
		Code += "using PolygonPounder;\n";
	}
	Code += "using PolygonPounder.Bindings;\n\n";
	Code += "namespace " + Options.Namespace + ";\n";

	for (const std::unique_ptr<FEnumInfo>& Enum : Types.GetEnums())
	{
		if (IsExcludedEnum(*Enum))
		{
			continue;
		}
		if (!ClaimTypeName(Enum->Name, "Enum"))
		{
			return false;
		}
		Code += "\n/// <summary>" + EscapeXml(Enum->Name) + " values.</summary>\n";
		Code += "public enum " + Enum->Name + " : long\n{\n";
		for (const FEnumEntry& Entry : Enum->Entries)
		{
			if (!IsIdentifier(Entry.Name))
			{
				OutError = "Enum entry \"" + Enum->Name + "." + Entry.Name + "\" is not a C# identifier";
				return false;
			}
			Code += "\t/// <summary>" + EscapeXml(Entry.Name) + "</summary>\n";
			Code += "\t" + Entry.Name + " = " + std::to_string(Entry.Value) + ",\n";
		}
		Code += "}\n";
	}

	for (const std::unique_ptr<FComponentTypeInfo>& Type : Types.GetComponentTypes())
	{
		if (IsExcludedComponent(*Type))
		{
			continue;
		}
		const std::string Name = GetScriptComponentName(*Type);
		if (!ClaimTypeName(Name, "Component"))
		{
			return false;
		}
		const std::string Summary = Type->Description.empty() ? "The " + Type->Name + " component." : Type->Description;
		Code += "\n/// <summary>" + EscapeXml(Summary) + "</summary>\n";
		Code += "public sealed class " + Name + " : IComponent<" + Name + ">\n{\n";
		Code += "\tprivate static readonly ComponentType s_ComponentType = ComponentType.Find(\"" +
				EscapeString(Type->Name) + "\");\n";
		for (size_t Index = 0; Index < Type->Properties.size(); ++Index)
		{
			if (!HasScriptProperty(Type->Properties[Index]))
			{
				continue;
			}
			Code += "\tprivate static readonly int s_Property" + std::to_string(Index) +
					" = s_ComponentType.FindProperty(\"" + EscapeString(Type->Properties[Index].Name) + "\");\n";
		}
		Code += "\n\tprivate " + Name + "(Entity entity)\n\t{\n\t\tEntity = entity;\n\t}\n\n";
		Code += "\t/// <inheritdoc/>\n\tpublic static ComponentType ComponentType => s_ComponentType;\n\n";
		Code += "\t/// <inheritdoc/>\n\tpublic static " + Name + " FromEntity(Entity entity) => new(entity);\n\n";
		Code += "\t/// <inheritdoc/>\n\tpublic Entity Entity { get; }\n\n";
		Code += "\t/// <summary>Views of the same entity's component are equal.</summary>\n";
		Code +=
			"\tpublic override bool Equals(object? obj) => obj is " + Name + " other && other.Entity == Entity;\n\n";
		Code += "\t/// <inheritdoc/>\n\tpublic override int GetHashCode() => Entity.GetHashCode();\n\n";
		Code += "\t/// <inheritdoc/>\n\tpublic override string ToString() => $\"{Entity} " + Type->Name + "\";\n";

		std::set<std::string> MemberNames;
		for (size_t Index = 0; Index < Type->Properties.size(); ++Index)
		{
			const FPropertyInfo& Property = Type->Properties[Index];
			if (!HasScriptProperty(Property))
			{
				continue;
			}
			const std::string PropertyName = GetPropertyName(*Type, Property);
			if (!IsIdentifier(PropertyName) || !MemberNames.insert(PropertyName).second)
			{
				OutError = "Property \"" + Type->Name + "." + Property.Name + "\" cannot be a C# property name";
				return false;
			}
			const FPropertyCode PropertyCode = GetPropertyCode(Property, "s_Property" + std::to_string(Index));
			const std::string Description =
				Property.Description.empty() ? "The " + Property.Name + " property." : Property.Description;
			Code += "\n\t/// <summary>" + EscapeXml(Description) + "</summary>\n";
			Code += "\tpublic " + PropertyCode.Type + " " + PropertyName + "\n\t{\n";
			Code += "\t\tget => " + PropertyCode.Getter + ";\n";
			Code += "\t\tset => " + PropertyCode.Setter + ";\n";
			Code += "\t}\n";
		}
		Code += "}\n";
	}

	OutSource = std::move(Code);
	return true;
}

bool WriteScriptBindingsFile(const std::filesystem::path& Path, const std::string& Source, std::string& OutError)
{
	const auto Fail = [&Path, &OutError](const char* Why)
	{
		const std::u8string Utf8 = Path.u8string();
		OutError = "cannot write " + std::string(Utf8.begin(), Utf8.end()) + Why;
		return false;
	};
	std::error_code StatusError;
	const std::filesystem::file_status Status = std::filesystem::status(Path, StatusError);
	if (std::filesystem::exists(Status) && !std::filesystem::is_regular_file(Status))
	{
		// Some standard libraries open a directory as a stream, and then throw when it is read.
		return Fail(": something other than a file is there");
	}
	if (std::filesystem::is_regular_file(Status))
	{
		std::ifstream Existing(Path, std::ios::binary);
		const std::string Current{std::istreambuf_iterator<char>(Existing), std::istreambuf_iterator<char>()};
		if (Existing.good() || Existing.eof())
		{
			if (Current == Source)
			{
				return true;
			}
		}
	}
	std::error_code CreateError;
	if (Path.has_parent_path())
	{
		std::filesystem::create_directories(Path.parent_path(), CreateError);
	}
	std::ofstream Output(Path, std::ios::binary | std::ios::trunc);
	Output.write(Source.data(), static_cast<std::streamsize>(Source.size()));
	if (!Output)
	{
		return Fail("");
	}
	return true;
}

int RunScriptBindingTool(const FTypeRegistry& Types, int ArgumentCount, char** Arguments)
{
	const char* const Tool = ArgumentCount > 0 ? Arguments[0] : "bindgen";
	FScriptBindingOptions Options;
	FTypeRegistry EngineTypes;
	const bool bGame = ArgumentCount == 4 && std::string_view(Arguments[2]) == "--namespace";
	if (ArgumentCount != 2 && !bGame)
	{
		std::fprintf(stderr, "Usage: %s <output.cs> [--namespace <Name>]\n", Tool);
		return 2;
	}
	if (bGame)
	{
		Options.Namespace = Arguments[3];
		RegisterEngineTypes(EngineTypes);
		Options.Exclude = &EngineTypes;
	}

	std::string Source;
	std::string Error;
	if (!GenerateScriptBindings(Types, Options, Source, Error) ||
		!WriteScriptBindingsFile(std::filesystem::path(Arguments[1]), Source, Error))
	{
		std::fprintf(stderr, "%s: %s\n", Tool, Error.c_str());
		return 1;
	}
	return 0;
}
