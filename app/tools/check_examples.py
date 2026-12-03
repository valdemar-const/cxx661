#!/usr/bin/env python3
"""Checks that every example of README.md and of hello runs against the running editor.

Extracts the Lua blocks (```lua ... ```) and the `source` strings of the curl
examples from README.md and runs each of them twice through eval_script: on
sampleFiles/ARINC_WidgetSet1.xml and on an empty df.new{}. A snippet that opens
or creates a DF itself is run as it is. Then it asks hello on each of the two DFs
and runs the first calls of `data.start` one after another, as an agent would.
Standard library only.

    python3 tools/check_examples.py [--port 8661] [--url URL]

Exit status 1 when an example fails; the lines tell which one and why.
"""
from __future__ import annotations

import argparse
import json
import os
import re
import sys
import urllib.error
import urllib.request

SAMPLE = "sampleFiles/ARINC_WidgetSet1.xml"


class Editor:
    def __init__(self, url: str) -> None:
        self.url = url
        self.next_id = 1

    def call(self, method: str, params: dict | None = None) -> dict:
        request = {"jsonrpc": "2.0", "id": self.next_id, "method": method, "params": params or {}}
        self.next_id += 1
        body = json.dumps(request, ensure_ascii=False).encode("utf-8")
        http_request = urllib.request.Request(self.url, data=body, headers={"Content-Type": "application/json"}, method="POST")
        try:
            with urllib.request.urlopen(http_request, timeout=40) as response:
                answer = json.loads(response.read().decode("utf-8"))
        except urllib.error.URLError as error:
            return {"ok": False, "code": "UNAVAILABLE", "message": f"the editor does not answer at {self.url}: {error.reason}"}
        if "error" in answer:
            return {"ok": False, "code": "JSONRPC", "message": answer["error"].get("message", "error")}
        return answer.get("result", {"ok": True})


def lua_blocks(text: str) -> list[tuple[int, str]]:
    """(line number, source) of every ```lua block."""
    out: list[tuple[int, str]] = []
    for match in re.finditer(r"```lua\n(.*?)```", text, re.S):
        line = text.count("\n", 0, match.start()) + 1
        out.append((line, match.group(1)))
    return out


def curl_sources(text: str) -> list[tuple[int, str]]:
    """(line number, source) of every `"source":"..."` inside a curl example."""
    out: list[tuple[int, str]] = []
    for match in re.finditer(r'"source":"((?:[^"\\]|\\.)*)"', text):
        line = text.count("\n", 0, match.start()) + 1
        try:
            source = json.loads('"' + match.group(1) + '"')
        except json.JSONDecodeError:
            continue
        out.append((line, source))
    return out


def run(editor: Editor, source: str) -> dict:
    return editor.call("eval_script", {"source": source, "keep_changes": False})


def main() -> int:
    parser = argparse.ArgumentParser(description="check the examples of README.md against the running editor")
    parser.add_argument("--url", default=os.environ.get("CXX661_RPC_URL", ""))
    parser.add_argument("--port", default=os.environ.get("CXX661_PORT", ""))
    parser.add_argument("--readme", default=os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "README.md"))
    args = parser.parse_args()
    url = args.url or (f"http://127.0.0.1:{args.port}" if args.port else "http://127.0.0.1:8661")
    editor = Editor(url)
    text = open(args.readme, encoding="utf-8").read()
    examples = lua_blocks(text) + curl_sources(text)
    print(f"{len(examples)} examples in {os.path.normpath(args.readme)}")
    failures = 0
    for line, source in examples:
        opens_itself = "df.open" in source or "df.new" in source
        for where in ("sample", "new DF"):
            if opens_itself and where == "new DF":
                continue
            editor.call("eval_script", {"source": f'df.open{{path="{SAMPLE}"}}' if where == "sample" else "df.new{}"})
            result = run(editor, source)
            if not result.get("ok"):
                failures += 1
                print(f"FAILED README.md:{line} on {where}: {result.get('message', '')[:300]}")
                print(f"       hint: {result.get('hint', '')[:300]}")
            else:
                print(f"ok     README.md:{line} on {where}: {result.get('message', '')[:100]}")
    # the first calls of hello: the welcome is built for the open DF, so it is asked again per DF
    for where in ("sample", "new DF"):
        editor.call("eval_script", {"source": f'df.open{{path="{SAMPLE}"}}' if where == "sample" else "df.new{}"})
        hello = editor.call("hello")
        starts = [item.get("call", "") for item in (hello.get("data") or {}).get("start", [])]
        if not starts:
            failures += 1
            print(f"FAILED hello on {where}: no first calls: {hello.get('message', '')[:300]}")
        for number, call in enumerate(starts, 1):
            result = run(editor, call)
            if not result.get("ok"):
                failures += 1
                print(f"FAILED hello start #{number} on {where}: {call[:120]}")
                print(f"       hint: {result.get('hint', '')[:300]}")
            else:
                print(f"ok     hello start #{number} on {where}: {call[:100]!r}")
    print("examples ok" if failures == 0 else f"{failures} example run(s) FAILED")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
