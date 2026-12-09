#pragma once

#include "Core/Json.h"

#include <iosfwd>
#include <optional>
#include <string>

class FAgentApi;

/**
 * Serves the agent API as a Model Context Protocol server, so AI agents can connect to the editor and use its
 * commands as tools: JSON-RPC 2.0 messages, one per line (MCP's stdio transport). It answers initialize (negotiating
 * the protocol version), ping, tools/list (every agent command, with its argument schema as the tool's input schema)
 * and tools/call, which runs the command. A tool result holds the agent API's response as JSON text, with isError set
 * when the command failed; a successful Screenshot also returns the picture as PNG image content. Notifications get
 * no answer, unknown methods the JSON-RPC "method not found" error.
 *
 * Standard output must carry nothing but these messages: the editor logs to standard error.
 */
class FMcpServer
{
public:
	/** Protocol versions this server speaks, newest first. */
	static constexpr const char* ProtocolVersions[] = {"2025-11-25", "2025-06-18", "2025-03-26", "2024-11-05"};

	explicit FMcpServer(FAgentApi& InApi, std::string InVersion = "1.0");

	/**
	 * Answers one message (or an array of them): the response to a request, or nothing for a notification and for
	 * responses (this server sends no requests).
	 */
	std::optional<FJson> Handle(const FJson& Message);

	/** Handles one message per line of In until it ends, writing each answer as one line to Out. */
	void Serve(std::istream& In, std::ostream& Out);

	/** Standard base64 (RFC 4648, with padding), as MCP carries binary content. */
	static std::string EncodeBase64(const std::string& Bytes);

private:
	FJson HandleRequest(const std::string& Method, const FJson& Params, const FJson& Id);
	FJson CallTool(const FJson& Params, const FJson& Id);

	FAgentApi& Api;
	std::string Version;
};
