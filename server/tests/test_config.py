import json
import os
import subprocess
import tempfile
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


def start_server():
    return subprocess.Popen(
            [SERVER_BIN],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            )


def shutdown_server(proc):
    try:
        send_rpc(proc, {"jsonrpc": "2.0", "id": 999, "method": "shutdown", "params": None})
        read_rpc(proc)
        send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
        return proc.wait(timeout=2)
    finally:
        if proc.poll() is None:
            proc.kill()
        proc.stdin.close()
        proc.stdout.close()
        proc.stderr.close()


class TestConfig(unittest.TestCase):
    def test_default_path_fallback_resolves_definition(self):
        with tempfile.TemporaryDirectory() as lib_dir, tempfile.TemporaryDirectory() as work_dir:
            helper_path = os.path.join(lib_dir, "lib_scale.m")
            with open(helper_path, "w", encoding="utf-8") as f:
                f.write("function y = lib_scale(x)\n    y = x * 2;\nend\n")

            main_path = os.path.join(work_dir, "main.m")
            main_code = "res = lib_scale(5);\ndisp(res);\n"
            main_uri = f"file://{main_path}"
            helper_uri = f"file://{helper_path}"

            proc = start_server()
            try:
                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "id": 1,
                            "method": "initialize",
                            "params": {
                                "initializationOptions": {
                                    "dialect": "octave",
                                    "defaultPath": lib_dir,
                                    }
                                },
                            },
                        )
                init_resp = read_rpc(proc)
                self.assertIn("capabilities", init_resp["result"])

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "method": "textDocument/didOpen",
                            "params": {
                                "textDocument": {
                                    "uri": main_uri,
                                    "languageId": "octave",
                                    "version": 1,
                                    "text": main_code,
                                    }
                                },
                            },
                        )
                read_rpc(proc)  # publishDiagnostics

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "id": 2,
                            "method": "textDocument/definition",
                            "params": {
                                "textDocument": {"uri": main_uri},
                                "position": {"line": 0, "character": 8},
                                },
                            },
                        )
                def_resp = read_rpc(proc)
                self.assertIsNotNone(def_resp["result"])
                self.assertEqual(def_resp["result"]["uri"], helper_uri)
                self.assertEqual(def_resp["result"]["range"]["start"]["line"], 0)

                self.assertEqual(shutdown_server(proc), 0)
            except Exception:
                if proc.poll() is None:
                    proc.kill()
                raise

    def test_root_uri_takes_precedence_over_default_path(self):
        with tempfile.TemporaryDirectory() as default_dir, tempfile.TemporaryDirectory() as root_dir:
            with open(os.path.join(default_dir, "shared_fn.m"), "w", encoding="utf-8") as f:
                f.write("function y = shared_fn(x)\n    y = x + 1;\nend\n")

            root_helper_path = os.path.join(root_dir, "shared_fn.m")
            with open(root_helper_path, "w", encoding="utf-8") as f:
                f.write("function y = shared_fn(x)\n    y = x + 100;\nend\n")

            main_path = os.path.join(root_dir, "caller.m")
            main_uri = f"file://{main_path}"
            root_helper_uri = f"file://{root_helper_path}"

            proc = start_server()
            try:
                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "id": 1,
                            "method": "initialize",
                            "params": {
                                "rootUri": f"file://{root_dir}",
                                "initializationOptions": {
                                    "dialect": "matlab",
                                    "defaultPath": default_dir,
                                    },
                                },
                            },
                        )
                read_rpc(proc)

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "method": "textDocument/didOpen",
                            "params": {
                                "textDocument": {
                                    "uri": main_uri,
                                    "languageId": "matlab",
                                    "version": 1,
                                    "text": "out = shared_fn(3);\ndisp(out);\n",
                                    }
                                },
                            },
                        )
                read_rpc(proc)  # publishDiagnostics

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "id": 2,
                            "method": "textDocument/definition",
                            "params": {
                                "textDocument": {"uri": main_uri},
                                "position": {"line": 0, "character": 8},
                                },
                            },
                        )
                def_resp = read_rpc(proc)
                self.assertIsNotNone(def_resp["result"])
                self.assertEqual(def_resp["result"]["uri"], root_helper_uri)

                self.assertEqual(shutdown_server(proc), 0)
            except Exception:
                if proc.poll() is None:
                    proc.kill()
                raise

    def test_did_change_configuration_updates_options(self):
        with tempfile.TemporaryDirectory() as lib_dir, tempfile.TemporaryDirectory() as work_dir:
            helper_path = os.path.join(lib_dir, "cfg_helper.m")
            with open(helper_path, "w", encoding="utf-8") as f:
                f.write("function y = cfg_helper(x)\n    y = x;\nend\n")

            main_path = os.path.join(work_dir, "main.m")
            main_uri = f"file://{main_path}"
            helper_uri = f"file://{helper_path}"

            proc = start_server()
            try:
                send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
                read_rpc(proc)

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "method": "workspace/didChangeConfiguration",
                            "params": {
                                "settings": {
                                    "mlang": {
                                        "dialect": "matlab",
                                        "defaultPath": lib_dir,
                                        }
                                    }
                                },
                            },
                        )

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "method": "textDocument/didOpen",
                            "params": {
                                "textDocument": {
                                    "uri": main_uri,
                                    "languageId": "matlab",
                                    "version": 1,
                                    "text": "v = cfg_helper(1);\ndisp(v);\n",
                                    }
                                },
                            },
                        )
                read_rpc(proc)  # publishDiagnostics

                send_rpc(
                        proc,
                        {
                            "jsonrpc": "2.0",
                            "id": 2,
                            "method": "textDocument/definition",
                            "params": {
                                "textDocument": {"uri": main_uri},
                                "position": {"line": 0, "character": 6},
                                },
                            },
                        )
                def_resp = read_rpc(proc)
                self.assertIsNotNone(def_resp["result"])
                self.assertEqual(def_resp["result"]["uri"], helper_uri)

                self.assertEqual(shutdown_server(proc), 0)
            except Exception:
                if proc.poll() is None:
                    proc.kill()
                raise


if __name__ == "__main__":
    unittest.main()
