#pragma once

#include "Core/CoreTypes.h"
#include "Core/Json.h"
#include "Editor/AgentApi.h"

#include <string>
#include <utility>
#include <vector>

/**
 * How the commands of the agent API describe and read their arguments. Reading gives false, with the call's error set,
 * if an argument is there and wrong, or is not there and required; one that is not there leaves Out as it was.
 */
namespace AgentArguments
{
/** The argument, or null when it is absent or null. */
const FJson* FindArgument(const FJson& Args, const char* Name);

bool ReadString(FAgentCall& Call, const char* Name, std::string& Out, bool bRequired);
bool ReadBool(FAgentCall& Call, const char* Name, bool& Out);
bool ReadInteger(FAgentCall& Call, const char* Name, int64 Min, int64 Max, int64& Out);
bool ReadNumber(FAgentCall& Call, const char* Name, double Min, double Max, double& Out);

/** The JSON schema of an argument of a type of JSON's, such as "string". */
FJson Property(const char* Type, const char* Description);
FJson PlaceProperty(const char* Description);
FJson EntityProperty(const char* Description);
FJson ComponentsProperty(const char* Description);

/** An object schema with the given properties, of which those in Required must be given. */
FJson Arguments(std::vector<std::pair<const char*, FJson>> Properties = {}, std::vector<const char*> Required = {});
} // namespace AgentArguments
