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


class TestInitialize(unittest.TestCase):
    def test_handshake_and_shutdown(self):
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
                    "params": {"processId": None, "rootUri": None, "capabilities": {}},
                },
            )
            resp = read_rpc(proc)
            self.assertEqual(resp.get("jsonrpc"), "2.0")
            self.assertEqual(resp.get("id"), 1)
            self.assertIn("capabilities", resp.get("result", {}))

            send_rpc(proc, {"jsonrpc": "2.0", "method": "initialized", "params": {}})
            send_rpc(proc, {"jsonrpc": "2.0", "id": 2, "method": "shutdown", "params": None})

            shutdown_resp = read_rpc(proc)
            self.assertEqual(shutdown_resp.get("id"), 2)
            self.assertIsNone(shutdown_resp.get("result"))

            send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
            exit_code = proc.wait(timeout=2)
            self.assertEqual(exit_code, 0)
        finally:
            if proc.poll() is None:
                proc.kill()
            proc.stdin.close()
            proc.stdout.close()
            proc.stderr.close()


if __name__ == "__main__":
    unittest.main()
