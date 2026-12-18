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


def run_diagnostics(dialect, code):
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
                    "params": {"initializationOptions": {"dialect": dialect}},
                    },
                )
        read_rpc(proc)

        uri = f"file:///tmp/dialect_{dialect}.m"
        send_rpc(
                proc,
                {
                    "jsonrpc": "2.0",
                    "method": "textDocument/didOpen",
                    "params": {
                        "textDocument": {
                            "uri": uri,
                            "languageId": dialect,
                            "version": 1,
                            "text": code,
                            }
                        },
                    },
                )
        notif = read_rpc(proc)
        diags = notif["params"]["diagnostics"]

        send_rpc(proc, {"jsonrpc": "2.0", "id": 2, "method": "shutdown", "params": None})
        read_rpc(proc)
        send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
        proc.wait(timeout=2)
        return diags
    finally:
        if proc.poll() is None:
            proc.kill()
        proc.stdin.close()
        proc.stdout.close()
        proc.stderr.close()


class TestDialectDiagnostics(unittest.TestCase):
    def test_octave_flags_local_function_called_before_definition(self):
        code = (
                "res = format_summary(1);\n"
                "disp(res);\n"
                "function msg = format_summary(x)\n"
                "    msg = sprintf('%d', x);\n"
                "end\n"
                )
        diags = run_diagnostics("octave", code)
        errors = [d for d in diags if d["severity"] == 1 and "format_summary" in d["message"]]
        self.assertEqual(len(errors), 1)
        self.assertIn("Octave requires local functions", errors[0]["message"])

    def test_matlab_allows_local_function_at_end_of_script(self):
        code = (
                "res = format_summary(1);\n"
                "disp(res);\n"
                "function msg = format_summary(x)\n"
                "    msg = sprintf('%d', x);\n"
                "end\n"
                )
        diags = run_diagnostics("matlab", code)
        errors = [d for d in diags if d["severity"] == 1 and "format_summary" in d["message"]]
        self.assertEqual(len(errors), 0)


if __name__ == "__main__":
    unittest.main()
