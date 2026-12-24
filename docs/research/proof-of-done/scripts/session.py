"""One Infinite with no window, talked to over its own local port. The SDK is for agents: it cuts long answers and joins any
session that is already open, and an experiment that runs four at once needs neither."""
import json, os, pathlib, socket, subprocess, sys


class Refused(RuntimeError):
    pass


class Session:
    def __init__(self, env=None):
        self.proc = subprocess.Popen([os.environ["INFINITE_BIN"], "--edit", "--serve", "--idle", "1440"], stdin=subprocess.DEVNULL,
                                     stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True, env={**os.environ, **(env or {})})
        for line in self.proc.stdout:
            if line.startswith("{") and "\"session\"" in line:
                hello = json.loads(line)
                break
        else:
            raise Refused("the session did not start")
        support = pathlib.Path.home() / "Library/Application Support" if sys.platform == "darwin" else pathlib.Path(os.environ.get("XDG_CONFIG_HOME") or pathlib.Path.home() / ".config")
        home = support / "Infinite"
        self.token = json.loads((home / "instances" / f"{hello['session']}.json").read_text())["token"]
        self.sock = socket.create_connection(("127.0.0.1", hello["port"]))
        self.file = self.sock.makefile("r", encoding="utf-8")

    def call(self, name, /, **params):
        self.sock.sendall((json.dumps({"jsonrpc": "2.0", "id": 1, "method": name, "params": params, "token": self.token}) + "\n").encode())
        line = self.file.readline()
        if not line:
            raise ConnectionError(f"the app ended during {name}")
        answer = json.loads(line)
        if "error" in answer:
            raise Refused(answer["error"]["message"])
        return answer["result"]

    def close(self):
        try:
            self.sock.sendall((json.dumps({"id": 1, "method": "quit", "params": {}, "token": self.token}) + "\n").encode())
            self.proc.wait(20)
        except (OSError, subprocess.TimeoutExpired):
            self.proc.kill()

    def __enter__(self):
        return self

    def __exit__(self, *_):
        self.close()
