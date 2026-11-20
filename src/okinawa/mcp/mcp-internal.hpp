// src/okinawa/mcp/mcp-internal.hpp
#ifndef OK_MCP_INTERNAL_HPP
#define OK_MCP_INTERNAL_HPP

// Engine-internal. The built-in tools predate the public registry and
// read and write nlohmann::json directly; this lets them join it without
// being rewritten. Never include this from a public header.

#include "mcp-tools.hpp"

#include <functional>
#include <nlohmann/json.hpp>
#include <string>

typedef std::function<nlohmann::json(const nlohmann::json &)> OkMcpRawHandler;

// The MCP result object of a result, built without going through text.
nlohmann::json okMcpResultToJson(const OkMcpResult &result);

// Same rules as OkMcp::registerTool; the handler returns the MCP result
// object ({"content": [...], "isError": bool}).
bool okMcpRegisterRawTool(const std::string     &name,
                          const std::string     &description,
                          const nlohmann::json  &inputSchema,
                          const OkMcpRawHandler &handler, OkMcpThread thread);

// How many calls wait in the loop queue (tests).
size_t okMcpLoopPending();
// How many threads wait in OkMcp::waitFrames (tests).
int okMcpFrameWaiters();

#endif  // OK_MCP_INTERNAL_HPP
