#include "Editor/McpServer.h"

#include "Editor/AgentApi.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <istream>
#include <iterator>
#include <ostream>

namespace
{
// JSON-RPC 2.0 error codes.
constexpr int32 ParseError = -32700;
constexpr int32 InvalidRequest = -32600;
constexpr int32 MethodNotFound = -32601;
constexpr int32 InvalidParams = -32602;

FJson MakeError(const FJson& Id, int32 Code, std::string Message)
{
	return FJson{{"jsonrpc", "2.0"}, {"id", Id}, {"error", {{"code", Code}, {"message", std::move(Message)}}}};
}

FJson MakeResult(const FJson& Id, FJson Result)
{
	return FJson{{"jsonrpc", "2.0"}, {"id", Id}, {"result", std::move(Result)}};
}

constexpr const char* Instructions =
	"Drives the Polygon Pounder game engine's editor: build and edit scenes, run them, and look at them. Start with "
	"ListComponentTypes (every component and property) and GetScene. Entities are named by a path of names from a "
	"root (\"Board/Ball\") or by the \"#index.generation\" handles results give. Component values use the scene file "
	"format; read each result's Warnings, which name anything skipped. Every editing tool is one Undo step. Play, Step "
	"and Stop run the game (Stop restores the scene); SetInput holds keys for it; Screenshot returns a picture.";
} // namespace

FMcpServer::FMcpServer(FAgentApi& InApi, std::string InVersion) : Api(InApi), Version(std::move(InVersion)) {}

std::optional<FJson> FMcpServer::Handle(const FJson& Message)
{
	if (Message.is_array())
	{
		if (Message.empty())
		{
			return MakeError(nullptr, InvalidRequest, "An empty batch");
		}
		FJson Responses = FJson::array();
		for (const FJson& Item : Message)
		{
			if (std::optional<FJson> Response = Handle(Item))
			{
				Responses.push_back(std::move(*Response));
			}
		}
		if (Responses.empty())
		{
			return std::nullopt;
		}
		return Responses;
	}
	if (!Message.is_object())
	{
		return MakeError(nullptr, InvalidRequest, "A message must be a JSON object");
	}
	const auto Id = Message.find("id");
	const FJson IdValue = Id != Message.end() ? *Id : FJson(nullptr);
	const auto JsonRpc = Message.find("jsonrpc");
	if (JsonRpc == Message.end() || *JsonRpc != "2.0")
	{
		return MakeError(IdValue, InvalidRequest, "Only JSON-RPC 2.0 messages (\"jsonrpc\": \"2.0\") are understood");
	}
	const auto Method = Message.find("method");
	if (Method == Message.end())
	{
		// A response to a request; this server sends none, so there is nothing to do.
		if (Message.contains("result") || Message.contains("error"))
		{
			return std::nullopt;
		}
		return MakeError(IdValue, InvalidRequest, "A request needs a \"method\"");
	}
	if (!Method->is_string())
	{
		return MakeError(IdValue, InvalidRequest, "\"method\" must be a string");
	}
	if (Id == Message.end())
	{
		// Notifications (notifications/initialized, cancellations...) are not answered.
		return std::nullopt;
	}
	static const FJson NoParams = FJson::object();
	const auto Params = Message.find("params");
	return HandleRequest(
		Method->get<std::string>(), Params != Message.end() && Params->is_object() ? *Params : NoParams, IdValue);
}

FJson FMcpServer::HandleRequest(const std::string& Method, const FJson& Params, const FJson& Id)
{
	if (Method == "initialize")
	{
		// The client's version when this server speaks it, otherwise the newest this server knows.
		std::string Agreed = ProtocolVersions[0];
		const auto Requested = Params.find("protocolVersion");
		if (Requested != Params.end() && Requested->is_string())
		{
			for (const char* Known : ProtocolVersions)
			{
				if (*Requested == Known)
				{
					Agreed = Known;
				}
			}
		}
		return MakeResult(Id,
						  FJson{{"protocolVersion", Agreed},
								{"capabilities", {{"tools", {{"listChanged", false}}}}},
								{"serverInfo", {{"name", "polygon-pounder-editor"}, {"version", Version}}},
								{"instructions", Instructions}});
	}
	if (Method == "ping")
	{
		return MakeResult(Id, FJson::object());
	}
	if (Method == "tools/list")
	{
		FJson Tools = FJson::array();
		for (const FAgentApi::FCommand& Command : Api.GetCommands())
		{
			Tools.push_back(FJson{
				{"name", Command.Name}, {"description", Command.Description}, {"inputSchema", Command.Arguments}});
		}
		return MakeResult(Id, FJson{{"tools", std::move(Tools)}});
	}
	if (Method == "tools/call")
	{
		return CallTool(Params, Id);
	}
	return MakeError(Id, MethodNotFound, "Unknown method \"" + Method + "\"");
}

FJson FMcpServer::CallTool(const FJson& Params, const FJson& Id)
{
	const auto Name = Params.find("name");
	if (Name == Params.end() || !Name->is_string())
	{
		return MakeError(Id, InvalidParams, "tools/call needs the tool's \"name\"");
	}
	const std::string& Tool = Name->get_ref<const std::string&>();
	const auto& Commands = Api.GetCommands();
	if (std::none_of(Commands.begin(),
					 Commands.end(),
					 [&Tool](const FAgentApi::FCommand& Command) { return Command.Name == Tool; }))
	{
		return MakeError(Id, InvalidParams, "Unknown tool \"" + Tool + "\"");
	}
	FJson Request{{"Command", Tool}};
	const auto Arguments = Params.find("arguments");
	if (Arguments != Params.end() && !Arguments->is_null())
	{
		if (!Arguments->is_object())
		{
			return MakeError(Id, InvalidParams, "\"arguments\" must be an object");
		}
		Request["Args"] = *Arguments;
	}
	const FJson Response = Api.Execute(Request);
	const bool bOk = Response.value("Ok", false);

	FJson Content = FJson::array();
	Content.push_back(FJson{{"type", "text"}, {"text", WriteJson(Response, false)}});
	// A picture is worth more to an agent than the name of the file it is in.
	const auto Result = Response.find("Result");
	if (bOk && Tool == "Screenshot" && Result != Response.end())
	{
		const auto File = Result->find("File");
		if (File != Result->end() && File->is_string())
		{
			const std::string& Path = File->get_ref<const std::string&>();
			std::ifstream Stream(std::filesystem::path(std::u8string(Path.begin(), Path.end())), std::ios::binary);
			const std::string Bytes((std::istreambuf_iterator<char>(Stream)), std::istreambuf_iterator<char>());
			if (!Bytes.empty())
			{
				Content.push_back(FJson{{"type", "image"}, {"data", EncodeBase64(Bytes)}, {"mimeType", "image/png"}});
			}
		}
	}
	return MakeResult(Id, FJson{{"content", std::move(Content)}, {"isError", !bOk}});
}

void FMcpServer::Serve(std::istream& In, std::ostream& Out)
{
	std::string Line;
	while (std::getline(In, Line))
	{
		if (!Line.empty() && Line.back() == '\r')
		{
			Line.pop_back();
		}
		if (Line.find_first_not_of(" \t") == std::string::npos)
		{
			continue;
		}
		std::string Error;
		const std::optional<FJson> Message = ParseJson(Line, &Error);
		const std::optional<FJson> Answer =
			Message ? Handle(*Message) : std::optional<FJson>(MakeError(nullptr, ParseError, "Parse error: " + Error));
		if (Answer)
		{
			Out << WriteJson(*Answer, false) << '\n';
			Out.flush();
		}
	}
}

std::string FMcpServer::EncodeBase64(const std::string& Bytes)
{
	static constexpr char Alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	std::string Encoded;
	Encoded.reserve((Bytes.size() + 2) / 3 * 4);
	size_t Index = 0;
	for (; Index + 2 < Bytes.size(); Index += 3)
	{
		const uint32 Triple = (static_cast<uint32>(static_cast<uint8>(Bytes[Index])) << 16) |
							  (static_cast<uint32>(static_cast<uint8>(Bytes[Index + 1])) << 8) |
							  static_cast<uint32>(static_cast<uint8>(Bytes[Index + 2]));
		Encoded += Alphabet[(Triple >> 18) & 63];
		Encoded += Alphabet[(Triple >> 12) & 63];
		Encoded += Alphabet[(Triple >> 6) & 63];
		Encoded += Alphabet[Triple & 63];
	}
	const size_t Left = Bytes.size() - Index;
	if (Left > 0)
	{
		uint32 Triple = static_cast<uint32>(static_cast<uint8>(Bytes[Index])) << 16;
		if (Left == 2)
		{
			Triple |= static_cast<uint32>(static_cast<uint8>(Bytes[Index + 1])) << 8;
		}
		Encoded += Alphabet[(Triple >> 18) & 63];
		Encoded += Alphabet[(Triple >> 12) & 63];
		Encoded += Left == 2 ? Alphabet[(Triple >> 6) & 63] : '=';
		Encoded += '=';
	}
	return Encoded;
}
