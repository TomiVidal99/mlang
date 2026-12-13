import json
import subprocess
import unittest

SERVER_BIN = "./build/mlang"


def send_rpc(proc, payload):
    body = json.dumps(payload).encode("utf-8")
    header = f"Content-Length: {len(body)}\r\n\r\n".encode("ascii")
    proc.stdin.write(header + body)
    proc.stdin.flush()


def read_rpc(proc):
    headers = {}
    while True:
        line = proc.stdout.readline().decode("ascii")
        if not line:
            raise EOFError("Server closed stdout unexpectedly")
        if line in ("\r\n", "\n"):
            break
        key, value = line.split(":", 1)
        headers[key.strip().lower()] = value.strip()

    length = int(headers["content-length"])
    body = proc.stdout.read(length).decode("utf-8")
    return json.loads(body)


class TestLspFeatures(unittest.TestCase):
    def test_diagnostics_definition_hover_completion_and_references(self):
        proc = subprocess.Popen(
            [SERVER_BIN],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
            init_resp = read_rpc(proc)
            self.assertIn("completionProvider", init_resp["result"]["capabilities"])
            self.assertIn("referencesProvider", init_resp["result"]["capabilities"])

            uri = "file:///tmp/demo.m"
            code = (
                "function y = gain(x, k)\n"
                "  local_val = x * k;\n"
                "  y = loc\n"
                "end\n"
                "function z = other()\n"
                "  z = 1;\n"
                "end\n"
            )
            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "method": "textDocument/didOpen",
                    "params": {"textDocument": {"uri": uri, "languageId": "matlab", "version": 1, "text": code}},
                },
            )
            read_rpc(proc)

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 2,
                    "method": "textDocument/completion",
                    "params": {"textDocument": {"uri": uri}, "position": {"line": 2, "character": 9}},
                },
            )
            comp_resp = read_rpc(proc)
            items_by_label = {item["label"]: item for item in comp_resp["result"]}
            self.assertIn("local_val", items_by_label)
            self.assertEqual(items_by_label["local_val"]["detail"], "local_val = x * k")
            self.assertIn("local_val = x * k", items_by_label["local_val"]["documentation"]["value"])
            self.assertNotIn("other", items_by_label)

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 3,
                    "method": "textDocument/completion",
                    "params": {"textDocument": {"uri": uri}, "position": {"line": 5, "character": 6}},
                },
            )
            other_comp = read_rpc(proc)
            other_labels = [item["label"] for item in other_comp["result"]]
            self.assertNotIn("local_val", other_labels)
            self.assertIn("gain", other_labels)
            self.assertIn("zeros", other_labels)

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 5,
                    "method": "textDocument/references",
                    "params": {
                        "textDocument": {"uri": uri},
                        "position": {"line": 0, "character": 21},
                        "context": {"includeDeclaration": True},
                    },
                },
            )
            refs_resp = read_rpc(proc)
            self.assertEqual(len(refs_resp["result"]), 2)
            self.assertEqual(refs_resp["result"][0]["range"]["start"], {"line": 0, "character": 21})
            self.assertEqual(refs_resp["result"][1]["range"]["start"], {"line": 1, "character": 18})

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 6,
                    "method": "textDocument/references",
                    "params": {
                        "textDocument": {"uri": uri},
                        "position": {"line": 0, "character": 21},
                        "context": {"includeDeclaration": False},
                    },
                },
            )
            usage_only = read_rpc(proc)
            self.assertEqual(len(usage_only["result"]), 1)
            self.assertEqual(usage_only["result"][0]["range"]["start"], {"line": 1, "character": 18})

            send_rpc(proc, {"jsonrpc": "2.0", "id": 4, "method": "shutdown", "params": None})
            read_rpc(proc)
            send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
            self.assertEqual(proc.wait(timeout=2), 0)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.stdin.close()
            proc.stdout.close()
            proc.stderr.close()


if __name__ == "__main__":
    unittest.main()
