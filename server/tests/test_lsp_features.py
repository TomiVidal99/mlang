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
    def test_diagnostics_definition_and_hover(self):
        proc = subprocess.Popen(
            [SERVER_BIN],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
            init_resp = read_rpc(proc)
            self.assertIn("capabilities", init_resp["result"])

            uri = "file:///tmp/demo.m"
            code = (
                "function y = gain(x, k)\n"
                "  y = x * k;\n"
                "  unused = 5;\n"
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

            diag_msg = read_rpc(proc)
            self.assertEqual(diag_msg["method"], "textDocument/publishDiagnostics")
            diags = diag_msg["params"]["diagnostics"]
            self.assertEqual(len(diags), 1)
            self.assertIn("unused", diags[0]["message"])

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 2,
                    "method": "textDocument/definition",
                    "params": {"textDocument": {"uri": uri}, "position": {"line": 1, "character": 10}},
                },
            )
            def_resp = read_rpc(proc)
            self.assertEqual(def_resp["result"]["range"]["start"], {"line": 0, "character": 21})

            send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "id": 3,
                    "method": "textDocument/hover",
                    "params": {"textDocument": {"uri": uri}, "position": {"line": 0, "character": 14}},
                },
            )
            hover_resp = read_rpc(proc)
            self.assertIn("function y = gain(x, k)", hover_resp["result"]["contents"]["value"])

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
