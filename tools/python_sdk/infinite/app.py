"""Drive a running Infinite from Python, with every command of the app.

    from infinite.app import App

    with App() as app:                       # the open window, or a session of its own
        ball = app.scene.add(what="Sphere", name="ball")
        app.set(node=ball["index"], key="radius", value=0.4)
        app.see("ball", save="ball.png")

    with App("song.inf") as app: ...         # a patch file, with no window

Nothing here lists the commands: `app.area.command(...)` is sent as it is, and the app answers with the nearest names
when there is no such command. `app.help("scene.add")` gives its arguments, `app.search("bevel edges")` finds one.
For more than a few calls use `with app.step("name") as s:` (one undo step, all or nothing) or `app.run(script)`.
"""

import base64
import json
import subprocess
from typing import Any, Dict, List, Optional


class Refused(RuntimeError):
    """The app said no. The message is the app's own."""


class _Name:
    """A command, or the area it is in: app.mesh.read is the command mesh.read."""

    def __init__(self, send, name: str):
        self._send, self._name = send, name

    def __getattr__(self, part: str) -> "_Name":
        if part.startswith("_"):
            raise AttributeError(part)
        return _Name(self._send, f"{self._name}.{part}")

    def __call__(self, **params: Any) -> Any:
        return self._send(self._name, params)

    def __repr__(self) -> str:
        return f"<infinite command {self._name}>"


class Step:
    """Calls collected and sent as one undo step. A call answers "$n", and `ref(call, "index")` names a field of what
    it will return, for a later call to use."""

    def __init__(self, app: "App", label: str, dry_run: bool):
        self._app, self._label, self._dry, self._calls = app, label, dry_run, []
        self.results: Any = None

    def _add(self, name: str, params: Dict[str, Any]) -> str:
        self._calls.append({"command": name, "params": params})
        return f"${len(self._calls) - 1}"

    @staticmethod
    def ref(call: str, field: str = "index") -> str:
        return f"{call}.{field}"

    def __getattr__(self, name: str) -> _Name:
        if name.startswith("_"):
            raise AttributeError(name)
        return _Name(self._add, name)

    def __enter__(self) -> "Step":
        return self

    def __exit__(self, kind, value, trace) -> None:
        if kind is None and self._calls:
            answer = self._app.tool("infinite_change", calls=self._calls, label=self._label, dry_run=self._dry)
            self.results = answer.get("results", answer) if isinstance(answer, dict) else answer


class App:
    def __init__(self, patch: Optional[str] = None, binary: Optional[str] = None):
        if binary is None:
            from . import find_binary
            binary = find_binary()
        if not binary:
            raise FileNotFoundError("Infinite was not found: install it, or set INFINITE_BIN to its executable")
        self._id = 0
        self._edits: Dict[str, bool] = {}
        self._pipe = subprocess.Popen([binary, "--cli", "mcp"] + ([patch] if patch else []), stdin=subprocess.PIPE,
                                      stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, encoding="utf-8")
        self._ask("initialize", {})

    def _ask(self, method: str, params: Dict[str, Any]) -> Dict[str, Any]:
        self._id += 1
        try:
            self._pipe.stdin.write(json.dumps({"jsonrpc": "2.0", "id": self._id, "method": method, "params": params}) + "\n")
            self._pipe.stdin.flush()
        except (BrokenPipeError, ValueError):
            raise Refused("the session has ended") from None
        for line in self._pipe.stdout:
            try:
                reply = json.loads(line)
            except ValueError:
                continue
            if isinstance(reply, dict) and reply.get("id") == self._id:
                if "error" in reply:
                    raise Refused(reply["error"].get("message", "error"))
                return reply["result"]
        raise Refused("the session ended before it answered")

    def tool(self, name: str, **arguments: Any) -> Any:
        """One of the app's six tools, as an agent calls it. Pictures come back under "png", as bytes."""
        result = self._ask("tools/call", {"name": name, "arguments": arguments})
        text = "\n".join(c["text"] for c in result["content"] if c["type"] == "text")
        if result.get("isError"):
            raise Refused(text)
        try:
            answer = json.loads(text) if text else {}
        except ValueError:
            answer = text
        for c in result["content"]:
            if c["type"] == "image":
                answer = dict(answer if isinstance(answer, dict) else {}, png=base64.b64decode(c["data"]))
        return answer

    def call(self, name: str, params: Optional[Dict[str, Any]] = None) -> Any:
        """Any command by its name. One that edits is its own undo step."""
        params = params or {}
        if name not in self._edits:
            about = self.help(name)
            self._edits[name] = bool(about.get("edits")) or name in _WHOLE
        if not self._edits[name]:
            return self.tool("infinite_read", command=name, params=params)
        answer = self.tool("infinite_change", calls=[{"command": name, "params": params}], label=name)
        results = answer.get("results") if isinstance(answer, dict) else None
        if isinstance(results, list) and len(results) == 1:
            one = results[0]
            return one["result"] if isinstance(one, dict) and "result" in one else one
        return answer

    def __getattr__(self, name: str) -> _Name:
        if name.startswith("_"):
            raise AttributeError(name)
        return _Name(self.call, name)

    def step(self, label: str = "python", dry_run: bool = False) -> Step:
        return Step(self, label, dry_run)

    def run(self, code: str, label: str = "script", seconds: float = 60, dry_run: bool = False) -> Any:
        """JavaScript inside the app: the fastest way to make hundreds of edits. The last line is the answer."""
        return self.tool("infinite_run", code=code, label=label, seconds=seconds, dry_run=dry_run).get("value")

    def see(self, node: Any = None, size: int = 768, save: Optional[str] = None) -> bytes:
        """The picture a node makes now, as PNG bytes."""
        arguments: Dict[str, Any] = {"size": size}
        if node is not None:
            arguments["node"] = node
        png = self.tool("infinite_see", **arguments)["png"]
        if save:
            with open(save, "wb") as f:
                f.write(png)
        return png

    def verify(self, node: Any = None) -> Dict[str, Any]:
        return self.tool("infinite_verify", **({} if node is None else {"node": node}))

    def search(self, words: str) -> Any:
        return self.tool("infinite_discover", query=words)

    def help(self, command: str) -> Dict[str, Any]:
        return self.tool("infinite_discover", command=command)

    def areas(self) -> Any:
        return self.tool("infinite_discover")

    def close(self) -> None:
        if self._pipe.poll() is None:
            self._pipe.stdin.close()
            try:
                self._pipe.wait(20)
            except subprocess.TimeoutExpired:
                self._pipe.terminate()

    def __enter__(self) -> "App":
        return self

    def __exit__(self, *_: Any) -> None:
        self.close()


# These change the patch without being an edit in the undo list, so they go the same way as edits.
_WHOLE: List[str] = ["load_patch", "load_patch_text", "new_patch", "save_patch", "undo", "redo"]
