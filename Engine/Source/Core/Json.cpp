#include "Core/Json.h"

#include <cmath>
#include <fstream>
#include <iterator>
#include <utility>

namespace
{
/**
 * Builds a document from SAX events so parse errors come back as messages instead of exceptions. Values are only
 * ever added to the innermost open container, so the pointers on the stack stay valid.
 */
class FJsonDomBuilder final : public nlohmann::json_sax<FJson>
{
public:
	bool null() override { return Insert(FJson(nullptr)) != nullptr; }

	bool boolean(bool Value) override { return Insert(FJson(Value)) != nullptr; }

	bool number_integer(number_integer_t Value) override { return Insert(FJson(Value)) != nullptr; }

	bool number_unsigned(number_unsigned_t Value) override { return Insert(FJson(Value)) != nullptr; }

	bool number_float(number_float_t Value, const string_t& Text) override
	{
		if (!std::isfinite(Value))
		{
			Error = "number overflow parsing '" + Text + "'";
			return false;
		}
		return Insert(FJson(Value)) != nullptr;
	}

	bool string(string_t& Value) override { return Insert(FJson(std::move(Value))) != nullptr; }

	bool binary(binary_t& Value) override { return Insert(FJson::binary(std::move(Value))) != nullptr; }

	bool start_object(std::size_t) override { return Open(FJson::object()); }

	bool key(string_t& Key) override
	{
		PendingKey = std::move(Key);
		return true;
	}

	bool end_object() override { return Close(); }

	bool start_array(std::size_t) override { return Open(FJson::array()); }

	bool end_array() override { return Close(); }

	bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception& Exception) override
	{
		// Drop the "[json.exception.parse_error.101] " prefix; the rest names the line and column.
		std::string Message = Exception.what();
		const size_t PrefixEnd = Message.find("] ");
		if (Message.starts_with("[json.exception.") && PrefixEnd != std::string::npos)
		{
			Message.erase(0, PrefixEnd + 2);
		}
		Error = std::move(Message);
		return false;
	}

	FJson Root;
	std::string Error;

private:
	FJson* Insert(FJson&& Value)
	{
		if (Stack.empty())
		{
			Root = std::move(Value);
			return &Root;
		}
		FJson& Parent = *Stack.back();
		if (Parent.is_array())
		{
			Parent.push_back(std::move(Value));
			return &Parent.back();
		}
		FJson& Slot = Parent[PendingKey];
		Slot = std::move(Value);
		return &Slot;
	}

	bool Open(FJson&& Container)
	{
		Stack.push_back(Insert(std::move(Container)));
		return true;
	}

	bool Close()
	{
		Stack.pop_back();
		return true;
	}

	std::vector<FJson*> Stack;
	std::string PendingKey;
};
} // namespace

std::optional<FJson> ParseJson(std::string_view Text, std::string* OutError)
{
	FJsonDomBuilder Builder;
	const bool bParsed = FJson::sax_parse(Text.begin(),
										  Text.end(),
										  &Builder,
										  nlohmann::detail::input_format_t::json,
										  /*strict*/ true,
										  /*ignore_comments*/ true);
	if (!bParsed)
	{
		if (OutError != nullptr)
		{
			*OutError = Builder.Error.empty() ? "invalid JSON" : Builder.Error;
		}
		return std::nullopt;
	}
	return std::move(Builder.Root);
}

std::string WriteJson(const FJson& Value, bool bPretty)
{
	return Value.dump(bPretty ? 1 : -1, '\t', false, FJson::error_handler_t::replace);
}

std::optional<FJson> LoadJsonFile(const std::filesystem::path& Path, std::string* OutError)
{
	std::ifstream File(Path, std::ios::binary);
	if (!File)
	{
		if (OutError != nullptr)
		{
			*OutError = "cannot open file";
		}
		return std::nullopt;
	}
	const std::string Text{std::istreambuf_iterator<char>(File), std::istreambuf_iterator<char>()};
	if (File.bad())
	{
		if (OutError != nullptr)
		{
			*OutError = "cannot read file";
		}
		return std::nullopt;
	}
	return ParseJson(Text, OutError);
}

bool SaveJsonFile(const std::filesystem::path& Path, const FJson& Value)
{
	std::ofstream File(Path, std::ios::binary | std::ios::trunc);
	if (!File)
	{
		return false;
	}
	const std::string Text = WriteJson(Value) + "\n";
	File.write(Text.data(), static_cast<std::streamsize>(Text.size()));
	return static_cast<bool>(File);
}
