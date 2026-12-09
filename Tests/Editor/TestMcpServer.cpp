#include "Editor/McpServer.h"

#include "AgentFixture.h"

#include <doctest/doctest.h>

#include <sstream>

namespace
{
FJson Request(int32 Id, const char* Method, FJson Params = FJson::object())
{
	return FJson{{"jsonrpc", "2.0"}, {"id", Id}, {"method", Method}, {"params", std::move(Params)}};
}

/** The tool result's JSON text, parsed (the agent API's response). */
FJson ToolText(const FJson& Response)
{
	const std::optional<FJson> Parsed = ParseJson(Response["result"]["content"][0]["text"].get<std::string>());
	REQUIRE(Parsed.has_value());
	return *Parsed;
}
} // namespace

TEST_CASE("Base64 encodes as RFC 4648 says")
{
	CHECK(FMcpServer::EncodeBase64("").empty());
	CHECK(FMcpServer::EncodeBase64("f") == "Zg==");
	CHECK(FMcpServer::EncodeBase64("fo") == "Zm8=");
	CHECK(FMcpServer::EncodeBase64("foo") == "Zm9v");
	CHECK(FMcpServer::EncodeBase64("foobar") == "Zm9vYmFy");
	CHECK(FMcpServer::EncodeBase64(std::string("\xff\x00\x80", 3)) == "/wCA");
}

TEST_CASE("The MCP server negotiates the protocol and lists every agent command as a tool")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FMcpServer Server(*Fixture.Api, "9.9");

	const std::optional<FJson> Initialized =
		Server.Handle(Request(1, "initialize", {{"protocolVersion", "2025-06-18"}, {"capabilities", FJson::object()}}));
	REQUIRE(Initialized.has_value());
	CHECK((*Initialized)["id"] == 1);
	CHECK((*Initialized)["result"]["protocolVersion"] == "2025-06-18");
	CHECK((*Initialized)["result"]["capabilities"].contains("tools"));
	CHECK((*Initialized)["result"]["serverInfo"]["version"] == "9.9");
	CHECK_FALSE((*Initialized)["result"]["instructions"].get<std::string>().empty());
	// A version this server does not know gets its newest.
	CHECK(
		(*Server.Handle(Request(2, "initialize", {{"protocolVersion", "1999-01-01"}})))["result"]["protocolVersion"] ==
		FMcpServer::ProtocolVersions[0]);

	// Notifications and responses get no answer.
	CHECK_FALSE(Server.Handle(FJson{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}).has_value());
	CHECK_FALSE(Server.Handle(FJson{{"jsonrpc", "2.0"}, {"id", 5}, {"result", FJson::object()}}).has_value());
	CHECK((*Server.Handle(Request(3, "ping")))["result"] == FJson::object());

	const FJson Tools = (*Server.Handle(Request(4, "tools/list")))["result"]["tools"];
	REQUIRE(Tools.size() == Fixture.Api->GetCommands().size());
	for (const FJson& Tool : Tools)
	{
		CHECK(Tool["inputSchema"]["type"] == "object");
		CHECK_FALSE(Tool["description"].get<std::string>().empty());
	}
}

TEST_CASE("MCP tool calls run agent commands, return pictures, and report failures")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FMcpServer Server(*Fixture.Api);

	const FJson Created = *Server.Handle(Request(
		1,
		"tools/call",
		{{"name", "CreateEntity"}, {"arguments", {{"Name", "Box"}, {"Components", {{"Bogus", FJson::object()}}}}}}));
	CHECK(Created["result"]["isError"] == false);
	const FJson CreatedText = ToolText(Created);
	CHECK(CreatedText["Ok"] == true);
	CHECK(CreatedText["Result"]["Path"] == "Box");
	CHECK(CreatedText["Warnings"].size() == 1);

	const FJson Failed =
		*Server.Handle(Request(2, "tools/call", {{"name", "GetEntity"}, {"arguments", {{"Entity", "Nobody"}}}}));
	CHECK(Failed["result"]["isError"] == true);
	CHECK(ToolText(Failed)["Ok"] == false);
	// Arguments may be left out.
	CHECK((*Server.Handle(Request(3, "tools/call", {{"name", "GetScene"}})))["result"]["isError"] == false);

	const FJson Shot = *Server.Handle(
		Request(4,
				"tools/call",
				{{"name", "Screenshot"}, {"arguments", {{"Path", "Shot.png"}, {"Width", 16}, {"Height", 16}}}}));
	REQUIRE(Shot["result"]["content"].size() == 2);
	const FJson Image = Shot["result"]["content"][1];
	CHECK(Image["type"] == "image");
	CHECK(Image["mimeType"] == "image/png");
	// The PNG signature, base64 encoded.
	CHECK(Image["data"].get<std::string>().rfind("iVBORw0KGgo", 0) == 0);

	CHECK((*Server.Handle(Request(5, "tools/call", {{"name", "Fly"}})))["error"]["code"] == -32602);
	CHECK((*Server.Handle(Request(6, "tools/call")))["error"]["code"] == -32602);
	CHECK((*Server.Handle(Request(7, "tools/call", {{"name", "GetScene"}, {"arguments", 3}})))["error"]["code"] ==
		  -32602);
	CHECK((*Server.Handle(Request(8, "resources/list")))["error"]["code"] == -32601);
	CHECK(Fixture.Device->GetErrorCount() == 0);
}

TEST_CASE("The MCP server rejects what is not JSON-RPC 2.0, answers batches, and serves lines")
{
	FAgentFixture Fixture;
	REQUIRE_AGENT_FIXTURE(Fixture);
	FMcpServer Server(*Fixture.Api);

	CHECK((*Server.Handle(FJson("hello")))["error"]["code"] == -32600);
	CHECK((*Server.Handle(FJson{{"id", 1}, {"method", "ping"}}))["error"]["code"] == -32600);
	CHECK((*Server.Handle(FJson{{"jsonrpc", "2.0"}, {"id", 1}}))["error"]["code"] == -32600);
	CHECK((*Server.Handle(FJson{{"jsonrpc", "2.0"}, {"id", 1}, {"method", 5}}))["error"]["code"] == -32600);
	CHECK((*Server.Handle(FJson::array()))["error"]["code"] == -32600);
	const std::optional<FJson> Batch = Server.Handle(FJson{
		Request(1, "ping"), FJson{{"jsonrpc", "2.0"}, {"method", "notifications/initialized"}}, Request(2, "ping")});
	REQUIRE(Batch.has_value());
	CHECK(Batch->size() == 2);

	std::istringstream In(
		"{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"initialize\",\"params\":{\"protocolVersion\":\"2024-11-05\"}}\r\n"
		"{\"jsonrpc\":\"2.0\",\"method\":\"notifications/initialized\"}\n"
		"\n"
		"{broken\n"
		"{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"tools/list\"}\n");
	std::ostringstream Out;
	Server.Serve(In, Out);
	std::istringstream Lines(Out.str());
	std::vector<FJson> Answers;
	for (std::string Line; std::getline(Lines, Line);)
	{
		Answers.push_back(*ParseJson(Line));
	}
	REQUIRE(Answers.size() == 3);
	CHECK(Answers[0]["result"]["protocolVersion"] == "2024-11-05");
	CHECK(Answers[1]["error"]["code"] == -32700);
	CHECK(Answers[1]["id"].is_null());
	CHECK(Answers[2]["id"] == 2);
}
