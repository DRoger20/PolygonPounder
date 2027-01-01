#include "Core/AnimationEvents.h"

#include "Core/Log.h"
#include "Core/PathUtf8.h"

#include <cmath>
#include <system_error>
#include <utility>

namespace
{
constexpr const char* FormatName = "PolygonPounder.AnimationEvents";
constexpr int32 FormatVersion = 1;
} // namespace

bool ReadAnimationEvent(const FJson& Json, FAnimationEvent& OutEvent, std::string& OutError)
{
	if (!Json.is_object())
	{
		OutError = "an event is an object with a Time and a Name";
		return false;
	}
	const auto Name = Json.find("Name");
	if (Name == Json.end() || !Name->is_string() || Name->get<std::string>().empty())
	{
		OutError = "an event needs a Name";
		return false;
	}
	OutEvent.Name = Name->get<std::string>();
	const auto Time = Json.find("Time");
	if (Time == Json.end() || !Time->is_number() || !std::isfinite(Time->get<float>()) || Time->get<float>() < 0.0f)
	{
		OutError = "the event '" + OutEvent.Name + "' needs a Time, in seconds from the animation's beginning";
		return false;
	}
	OutEvent.Time = Time->get<float>();
	return true;
}
std::filesystem::path GetAnimationEventsFile(const std::filesystem::path& ModelFile)
{
	std::filesystem::path File = ModelFile;
	File += ".events.json";
	return File;
}

std::optional<FAnimationEvents> LoadAnimationEvents(const std::filesystem::path& ModelFile)
{
	FAnimationEvents Events;
	const std::filesystem::path File = GetAnimationEventsFile(ModelFile);
	std::error_code Ignored;
	if (!std::filesystem::exists(File, Ignored))
	{
		return Events;
	}
	const std::string FileName = PathToUtf8(File.filename());
	const auto Warn = [&FileName](const std::string& Problem)
	{ PP_LOG(Assets, Warning, "%s: %s", FileName.c_str(), Problem.c_str()); };

	std::string Error;
	const std::optional<FJson> Document = LoadJsonFile(File, &Error);
	if (!Document)
	{
		Warn(Error);
		return std::nullopt;
	}
	const auto Format = Document->is_object() ? Document->find("Format") : Document->end();
	const auto Version = Document->is_object() ? Document->find("Version") : Document->end();
	if (!Document->is_object() || Format == Document->end() || *Format != FormatName || Version == Document->end() ||
		!Version->is_number_integer() || Version->get<int64>() != FormatVersion)
	{
		Warn(std::string("not \"Format\": \"") + FormatName + "\" of \"Version\": " + std::to_string(FormatVersion));
		return std::nullopt;
	}
	const auto Animations = Document->find("Animations");
	if (Animations == Document->end() || !Animations->is_object())
	{
		Warn("\"Animations\" is not an object with a list of events for each animation");
		return std::nullopt;
	}
	for (const auto& [Animation, List] : Animations->items())
	{
		if (!List.is_array())
		{
			Warn("the events of '" + Animation + "' are not a list");
			continue;
		}
		for (const FJson& Json : List)
		{
			FAnimationEvent Event;
			if (ReadAnimationEvent(Json, Event, Error))
			{
				Events[Animation].push_back(std::move(Event));
			}
			else
			{
				Warn("'" + Animation + "': " + Error);
			}
		}
	}
	return Events;
}

bool SaveAnimationEvents(const std::filesystem::path& ModelFile, const FAnimationEvents& Events, std::string& OutError)
{
	const std::filesystem::path File = GetAnimationEventsFile(ModelFile);
	FJson Animations = FJson::object();
	for (const auto& [Animation, List] : Events)
	{
		FJson Json = FJson::array();
		for (const FAnimationEvent& Event : List)
		{
			Json.push_back({{"Time", Event.Time}, {"Name", Event.Name}});
		}
		if (!Json.empty())
		{
			Animations[Animation] = std::move(Json);
		}
	}
	if (Animations.empty())
	{
		std::error_code Error;
		std::filesystem::remove(File, Error);
		if (Error)
		{
			OutError = "Cannot remove " + PathToUtf8(File) + ": " + Error.message();
			return false;
		}
		return true;
	}
	if (!SaveJsonFile(File,
					  {{"Format", FormatName}, {"Version", FormatVersion}, {"Animations", std::move(Animations)}}))
	{
		OutError = "Cannot write " + PathToUtf8(File);
		return false;
	}
	return true;
}
