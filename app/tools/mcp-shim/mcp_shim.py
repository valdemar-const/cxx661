#!/usr/bin/env python3
"""MCP shim of the cxx661 editor: speaks MCP over stdio and forwards every tool
call to the local management server of the editor (JSON-RPC 2.0 over HTTP on
127.0.0.1). Standard library only.

Tools: eval_script, help, describe, screenshot. The `initialize` answer carries
the welcome of the editor (hello) in its `instructions`, so an agent knows the
API without a manual: the hints in every answer ("did you mean", "call next")
come from the editor itself.

Address: --port N (host 127.0.0.1), --url http://host:port, or the environment
CXX661_RPC_URL / CXX661_PORT; default http://127.0.0.1:8661. Token: --token or
CXX661_TOKEN (the [rpc] token of the editor settings; empty by default).

Protocol: JSON-RPC 2.0 messages, one per line (the stdio transport of MCP).
"""
from __future__ import annotations

import argparse
import base64
import json
import os
import sys
import urllib.error
import urllib.request

DEFAULT_URL = "http://127.0.0.1:8661"
SUPPORTED_PROTOCOLS = ("2025-06-18", "2025-03-26", "2024-11-05")

TOOLS = [
    {
        "name": "eval_script",
        "description": ("Run a Lua 5.4 script inside the cxx661 editor over the opened Definition File. Every command of the "
                        "API is a Lua function with the same name: df.open{path=\"sampleFiles/ARINC_WidgetSet1.xml\"}, df.new{}, "
                        "layers.list{}, widgets.tree{}, widget.add{type=\"A661_PUSH_BUTTON\"} (no layer: the shown layer is taken), "
                        "param.set{widget=<id>, name=\"LabelString\", value=\"Hi\"}, param.set{widget=<id>, name=\"ColorIndex\", "
                        "value=\"red\"} (colours by name or index), undo(), redo(), history.list(), help(\"api\"), "
                        "describe(\"widget.add\"), describe(\"colors\"). One run = one entry of the history. A failed run "
                        "takes its changes back (rolled_back: true, undone: [...]) unless keep_changes is true. The answer "
                        "explains every error: code, message, hint, suggest ('did you mean'), next; warnings list arguments "
                        "that did not apply and keys read from a table that has them not. print() and errors go to `log`; "
                        "the values the chunk returns are in `returns`; instructions is the exact VM instruction count."),
        "inputSchema": {
            "type": "object",
            "properties": {
                "source": {"type": "string", "description": "Lua source text"},
                "name": {"type": "string", "description": "chunk name for the messages (default: script)"},
                "keep_changes": {"type": "boolean", "description": "keep the changes of a failed run (default: false: they are rolled back; "
                                                                   "the answer then names the history entry and undo() takes them back)"},
            },
            "required": ["source"],
        },
    },
    {
        "name": "help",
        "description": ("Reference of the API by section: df, layers, widgets, params, history, help, screenshot, start, api. "
                        "Without a topic: the table of contents."),
        "inputSchema": {
            "type": "object",
            "properties": {"topic": {"type": "string", "description": "section name (optional)"}},
        },
    },
    {
        "name": "describe",
        "description": ("Describe a command (\"widget.add\": signature, parameters, the keys of `data` with their types, example), "
                        "a section (\"widgets\"), a widget type (\"A661_PUSH_BUTTON\"), a parameter (\"A661_PUSH_BUTTON.Visible\") or a "
                        "graphics table (\"colors\", \"fonts\", \"line_styles\", \"colors.red\"). Without a name: an overview of everything. "
                        "A typo gets suggestions."),
        "inputSchema": {
            "type": "object",
            "properties": {"name": {"type": "string", "description": "command, section, widget type or parameter (optional)"}},
        },
    },
    {
        "name": "screenshot",
        "description": ("PNG picture of a layer drawn off screen. rect = [x, y, width, height] in layer units (1/100 mm), "
                        "scale = pixels per layer unit: the picture is exactly width*scale x height*scale pixels and shows "
                        "that rectangle (default: the whole layer at the canvas size). Returns the image and its size."),
        "inputSchema": {
            "type": "object",
            "properties": {
                "layer": {"type": "integer", "description": "layer identifier (default: the shown layer)"},
                "rect": {"type": "array", "items": {"type": "integer"},
                         "description": "[x, y, width, height] in layer units (1/100 mm); default: the whole layer"},
                "scale": {"type": "number", "description": "pixels per layer unit (default: the canvas size)"},
            },
        },
    },
]

INSTRUCTIONS = (
    "cxx661-editor: the ARINC 661 Definition File editor with one API for people, Lua scripts and agents. "
    "The tools eval_script, help, describe and screenshot forward to the editor's local management server. "
    "Start with describe() (overview) or eval_script('return hello().data.start'); every answer carries "
    "`next` (likely calls) and, on errors, `hint` and `suggest` ('did you mean'); `warnings` tell what did not apply. "
    "Commands are Lua functions with dotted names and a table of named arguments: widget.add{type=\"A661_PUSH_BUTTON\"} "
    "(no layer: the shown layer is taken); the widget command is widget.get, the group widgets holds widgets.list/widgets.tree. "
    "describe('command') lists the keys of data and their types; describe('colors') lists the colour table (colours by name or index). "
    "One script run is one history entry; a failed run is rolled back (rolled_back: true) unless keep_changes is true."
)


def resolve_url(args: argparse.Namespace) -> str:
    if args.url:
        return args.url.rstrip("/")
    if args.port:
        return f"http://127.0.0.1:{args.port}"
    env_url = os.environ.get("CXX661_RPC_URL")
    if env_url:
        return env_url.rstrip("/")
    env_port = os.environ.get("CXX661_PORT")
    if env_port:
        return f"http://127.0.0.1:{env_port}"
    return DEFAULT_URL


class EditorClient:
    def __init__(self, url: str, token: str, timeout: float) -> None:
        self.url = url
        self.token = token
        self.timeout = timeout
        self.next_id = 1

    def call(self, method: str, params: dict | None = None) -> dict:
        """One JSON-RPC 2.0 call; returns the `result` object of the command layer (ok, data, message, ...)."""
        request = {"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params or {}}
        self.next_id += 1
        body = json.dumps(request, ensure_ascii=False).encode("utf-8")
        headers = {"Content-Type": "application/json"}
        if self.token:
            headers["Authorization"] = f"Bearer {self.token}"
        http_request = urllib.request.Request(self.url, data=body, headers=headers, method="POST")
        try:
            with urllib.request.urlopen(http_request, timeout=self.timeout) as response:
                answer = json.loads(response.read().decode("utf-8"))
        except urllib.error.HTTPError as error:
            text = error.read().decode("utf-8", errors="replace")
            try:
                answer = json.loads(text)
            except json.JSONDecodeError:
                answer = {"error": {"code": -32000, "message": f"HTTP {error.code}: {text}"}}
        except urllib.error.URLError as error:
            return {"ok": False, "code": "UNAVAILABLE",
                    "message": f"the editor does not answer at {self.url}: {error.reason}",
                    "hint": "start cxx661-editor (its local server opens the port written in the Output pane) or set --url/--port"}
        if "error" in answer:
            err = answer["error"]
            return {"ok": False, "code": "JSONRPC", "message": err.get("message", "error"), "data": err.get("data")}
        return answer.get("result", {"ok": True})


def text_content(result: dict) -> dict:
    return {"type": "text", "text": json.dumps(result, ensure_ascii=False, indent=2)}


def call_tool(client: EditorClient, name: str, arguments: dict) -> dict:
    arguments = arguments or {}
    if name == "screenshot":
        params = {}
        for key in ("layer", "rect", "scale"):
            if key in arguments:
                params[key] = arguments[key]
        result = client.call("screenshot", params)
        content = []
        if result.get("ok"):
            data = result.get("data", {})
            png = data.get("png_base64")
            meta = {k: v for k, v in result.items() if k != "data"}
            meta["data"] = {k: v for k, v in data.items() if k not in ("png_base64", "data_uri")}
            content.append(text_content(meta))
            if png:
                content.append({"type": "image", "data": png, "mimeType": "image/png"})
            return {"content": content, "isError": False}
        return {"content": [text_content(result)], "isError": True}
    if name == "eval_script":
        source = arguments.get("source")
        if not isinstance(source, str) or not source.strip():
            return {"content": [text_content({"ok": False, "code": "BAD_PARAM", "message": "source is required: the Lua text",
                                              "hint": "example: source='print(hello().data.what)'",
                                              "next": [{"call": "describe('widget.add')", "why": "example command"}]})],
                    "isError": True}
        params = {"source": source}
        if isinstance(arguments.get("name"), str):
            params["name"] = arguments["name"]
        if isinstance(arguments.get("keep_changes"), bool):
            params["keep_changes"] = arguments["keep_changes"]
        result = client.call("eval_script", params)
    elif name == "help":
        result = client.call("help", {"topic": arguments["topic"]} if arguments.get("topic") else {})
    elif name == "describe":
        result = client.call("describe", {"name": arguments["name"]} if arguments.get("name") else {})
    else:
        return {"content": [text_content({"ok": False, "code": "UNKNOWN_TOOL", "message": f"no tool {name!r}",
                                          "hint": "tools: " + ", ".join(tool["name"] for tool in TOOLS)})],
                "isError": True}
    return {"content": [text_content(result)], "isError": not bool(result.get("ok"))}


def hello_instructions(client: EditorClient) -> str:
    """The welcome of the running editor (its address, document, first calls); the generic text when it is not running."""
    hello = client.call("hello")
    if not hello.get("ok"):
        return INSTRUCTIONS + f" (the editor does not answer right now: {hello.get('message', '')})"
    data = hello.get("data", {})
    start = "; ".join(step.get("call", "") for step in data.get("start", []))
    return (f"{data.get('what', INSTRUCTIONS)} Address: {data.get('url', client.url)}. "
            f"DF: {data.get('df', '')} First calls: {start}. "
            f"Sections: {', '.join(section.get('name', '') for section in data.get('sections', []))}. "
            "Answers carry `next` (likely calls); errors carry `hint` and `suggest` ('did you mean'); "
            "`warnings` tell arguments that did not apply; a failed script is rolled back unless keep_changes is true.")


def serve(client: EditorClient) -> None:
    out = sys.stdout
    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            message = json.loads(line)
        except json.JSONDecodeError as error:
            out.write(json.dumps({"jsonrpc": "2.0", "id": None, "error": {"code": -32700, "message": f"parse error: {error}"}}) + "\n")
            out.flush()
            continue
        method = message.get("method")
        message_id = message.get("id")
        is_notification = "id" not in message
        if method == "initialize":
            requested = (message.get("params") or {}).get("protocolVersion")
            answer = {
                "protocolVersion": requested if requested in SUPPORTED_PROTOCOLS else SUPPORTED_PROTOCOLS[0],
                "capabilities": {"tools": {"listChanged": False}},
                "serverInfo": {"name": "cxx661-editor", "version": "1.0.0"},
                "instructions": hello_instructions(client),
            }
        elif method == "notifications/initialized" or method == "notifications/cancelled":
            continue  # notifications get no answer
        elif method == "ping":
            answer = {}
        elif method == "tools/list":
            answer = {"tools": TOOLS}
        elif method == "tools/call":
            params = message.get("params") or {}
            answer = call_tool(client, params.get("name", ""), params.get("arguments") or {})
        elif is_notification:
            continue
        else:
            if message_id is None:
                continue
            out.write(json.dumps({"jsonrpc": "2.0", "id": message_id,
                                  "error": {"code": -32601, "message": f"method not found: {method}"}}, ensure_ascii=False) + "\n")
            out.flush()
            continue
        if is_notification:
            continue
        out.write(json.dumps({"jsonrpc": "2.0", "id": message_id, "result": answer}, ensure_ascii=False) + "\n")
        out.flush()


def main() -> int:
    parser = argparse.ArgumentParser(description="MCP shim of the cxx661 editor (stdio -> local management server)")
    parser.add_argument("--url", help=f"address of the editor's server (default: {DEFAULT_URL} or CXX661_RPC_URL)")
    parser.add_argument("--port", type=int, help="port of the editor's server on 127.0.0.1 (or CXX661_PORT)")
    parser.add_argument("--token", default=os.environ.get("CXX661_TOKEN", ""), help="token of [rpc] (or CXX661_TOKEN)")
    parser.add_argument("--timeout", type=float, default=35.0, help="seconds to wait for one call (scripts may run 2 s)")
    parser.add_argument("--hello", action="store_true", help="print the welcome of the editor and exit")
    args = parser.parse_args()
    # MCP speaks UTF-8 over the pipes; on Windows they default to the ANSI
    # code page (cp1251 &c.), and one "→" in an answer would kill the process.
    for stream in (sys.stdin, sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8", errors="replace")
    client = EditorClient(resolve_url(args), args.token, args.timeout)
    if args.hello:
        print(json.dumps(client.call("hello"), ensure_ascii=False, indent=2))
        return 0
    try:
        serve(client)
    except KeyboardInterrupt:
        pass
    return 0


if __name__ == "__main__":
    sys.exit(main())
