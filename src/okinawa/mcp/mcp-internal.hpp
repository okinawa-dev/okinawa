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

// A whole number of `least` or more, read without overflow: larger than
// an int is clamped, which no image is big enough to hold anyway. False
// for anything else: not a number, a fraction, too small.
bool okMcpReadIntAtLeast(const nlohmann::json &value, int least, int &out);

// Reads a capture's region {x, y, width, height}: a corner of whole
// numbers from 0 (it may sit on the edge), sides of whole numbers from 1.
// "" when it fits, otherwise the tool's error, the same for every capture
// tool: "<tool>: region needs a positive integer width".
std::string okMcpReadRegion(const std::string    &tool,
                            const nlohmann::json &region, int &x, int &y,
                            int &width, int &height);

// How many calls wait in the loop queue (tests).
size_t okMcpLoopPending();
// How many threads wait in OkMcp::waitFrames (tests).
int okMcpFrameWaiters();

#endif  // OK_MCP_INTERNAL_HPP
