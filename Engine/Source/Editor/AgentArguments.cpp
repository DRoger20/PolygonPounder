#include "Editor/AgentArguments.h"

#include <string>
#include <utility>

namespace AgentArguments
{
const FJson* FindArgument(const FJson& Args, const char* Name)
{
	const auto Found = Args.find(Name);
	return Found == Args.end() || Found->is_null() ? nullptr : &*Found;
}

bool ReadString(FAgentCall& Call, const char* Name, std::string& Out, bool bRequired)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return !bRequired || Call.Fail(std::string("\"") + Name + "\" is required");
	}
	if (!Value->is_string())
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a string");
	}
	Out = Value->get<std::string>();
	return true;
}

bool ReadBool(FAgentCall& Call, const char* Name, bool& Out)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return true;
	}
	if (!Value->is_boolean())
	{
		return Call.Fail(std::string("\"") + Name + "\" must be true or false");
	}
	Out = Value->get<bool>();
	return true;
}

bool ReadInteger(FAgentCall& Call, const char* Name, int64 Min, int64 Max, int64& Out)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return true;
	}
	if (!Value->is_number_integer() || Value->get<int64>() < Min || Value->get<int64>() > Max)
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a whole number from " + std::to_string(Min) + " to " +
						 std::to_string(Max));
	}
	Out = Value->get<int64>();
	return true;
}

bool ReadNumber(FAgentCall& Call, const char* Name, double Min, double Max, double& Out)
{
	const FJson* Value = FindArgument(Call.Args, Name);
	if (Value == nullptr)
	{
		return true;
	}
	const double Number = Value->is_number() ? Value->get<double>() : -1.0;
	if (!Value->is_number() || !(Number >= Min && Number <= Max))
	{
		return Call.Fail(std::string("\"") + Name + "\" must be a number from " + std::to_string(Min) + " to " +
						 std::to_string(Max));
	}
	Out = Number;
	return true;
}

FJson Property(const char* Type, const char* Description)
{
	return FJson{{"type", Type}, {"description", Description}};
}

FJson PlaceProperty(const char* Description)
{
	return FJson{
		{"type", {"array", "string"}},
		{"items", {{"type", "number"}}},
		{"description",
		 std::string(Description) + ": a place in the world, [x, y, z] in metres, or an entity that is there"}};
}

FJson EntityProperty(const char* Description)
{
	return Property("string",
					(std::string(Description) +
					 ". An entity reference: \"#<index>.<generation>\" as responses give it, "
					 "or a path of names from a root such as \"Board/Cell\"")
						.c_str());
}

FJson ComponentsProperty(const char* Description)
{
	return FJson{{"type", "object"},
				 {"description",
				  std::string(Description) +
					  ". Component name to an object of property values, in the scene file format "
					  "(ListComponentTypes lists them); entity values are entity references"}};
}

FJson Arguments(std::vector<std::pair<const char*, FJson>> Properties, std::vector<const char*> Required)
{
	FJson Schema{{"type", "object"}, {"properties", FJson::object()}};
	for (auto& [Name, Value] : Properties)
	{
		Schema["properties"][Name] = std::move(Value);
	}
	if (!Required.empty())
	{
		FJson List = FJson::array();
		for (const char* Name : Required)
		{
			List.push_back(Name);
		}
		Schema["required"] = std::move(List);
	}
	return Schema;
}
} // namespace AgentArguments
