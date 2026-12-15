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


class TestSnippets(unittest.TestCase):
    def test_snippet_completions(self):
        proc = subprocess.Popen(
            [SERVER_BIN],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
            read_rpc(proc)

            uri = "file:///tmp/snip_test.m"
            code = "for\n"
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
                    "params": {"textDocument": {"uri": uri}, "position": {"line": 0, "character": 3}},
                },
            )
            resp = read_rpc(proc)
            snippets = [item for item in resp["result"] if item.get("kind") == 15]
            by_label = {item["label"]: item for item in snippets}

            self.assertIn("for", by_label)
            self.assertEqual(by_label["for"]["insertTextFormat"], 2)
            self.assertIn("${1:i}", by_label["for"]["insertText"])
            self.assertNotIn("while", by_label)

            send_rpc(proc, {"jsonrpc": "2.0", "id": 3, "method": "shutdown", "params": None})
            read_rpc(proc)
            send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
            self.assertEqual(proc.wait(timeout=2), 0)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.stdin.close()
            proc.stdout.close()
            proc.stderr.close()

    def test_snippets_disabled_when_client_lacks_support(self):
        proc = subprocess.Popen(
            [SERVER_BIN],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 1,
                    "method": "initialize",
                    "params": {
                        "capabilities": {
                            "textDocument": {
                                "completion": {
                                    "completionItem": {"snippetSupport": False}
                                }
                            }
                        }
                    },
                },
            )
            read_rpc(proc)

            uri = "file:///tmp/snip_disabled.m"
            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "method": "textDocument/didOpen",
                    "params": {"textDocument": {"uri": uri, "languageId": "matlab", "version": 1, "text": "x = 1;\n"}},
                },
            )
            read_rpc(proc)

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 2,
                    "method": "textDocument/completion",
                    "params": {"textDocument": {"uri": uri}, "position": {"line": 0, "character": 0}},
                },
            )
            resp = read_rpc(proc)
            snippets = [item for item in resp["result"] if item.get("kind") == 15]
            self.assertEqual(len(snippets), 0)

            send_rpc(proc, {"jsonrpc": "2.0", "id": 3, "method": "shutdown", "params": None})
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
