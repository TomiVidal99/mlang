import json
from pathlib import Path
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

    def test_cross_file_workspace_definition_and_references(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            ws = Path(tmpdir).resolve()
            (ws / "helper.m").write_text(
                "function y = helper(x)\n"
                "  y = x * 2;\n"
                "end\n",
                encoding="utf-8",
            )
            (ws / "other.m").write_text(
                "function z = other(a)\n"
                "  z = helper(a) + 1;\n"
                "end\n",
                encoding="utf-8",
            )
            (ws / "shadow.m").write_text(
                "function z = shadow(helper)\n"
                "  z = helper + 1;\n"
                "end\n",
                encoding="utf-8",
            )
            hidden_dir = ws / "hidden_sub"
            hidden_dir.mkdir()
            (hidden_dir / "hidden_fn.m").write_text(
                "function y = hidden_fn(x)\n"
                "  y = x;\n"
                "end\n",
                encoding="utf-8",
            )

            main_path = ws / "main.m"
            main_code = (
                "function out = main(v)\n"
                "  out = helper(v) + hidden_fn(v);\n"
                "end\n"
            )
            main_path.write_text(main_code, encoding="utf-8")

            proc = subprocess.Popen(
                [SERVER_BIN],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            try:
                send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
                read_rpc(proc)

                main_uri = main_path.as_uri()
                helper_uri = (ws / "helper.m").as_uri()
                other_uri = (ws / "other.m").as_uri()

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
                                "text": main_code,
                            }
                        },
                    },
                )
                read_rpc(proc)

                # Definition of helper across workspace files
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 2,
                        "method": "textDocument/definition",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 1, "character": 10}},
                    },
                )
                def_resp = read_rpc(proc)
                self.assertEqual(def_resp["result"]["uri"], helper_uri)
                self.assertEqual(def_resp["result"]["range"]["start"], {"line": 0, "character": 13})

                # Hover over external workspace function
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 3,
                        "method": "textDocument/hover",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 1, "character": 10}},
                    },
                )
                hover_resp = read_rpc(proc)
                self.assertIn("function y = helper(x)", hover_resp["result"]["contents"]["value"])

                # Unadded subdirectory function should not resolve
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 4,
                        "method": "textDocument/definition",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 1, "character": 22}},
                    },
                )
                hidden_def = read_rpc(proc)
                self.assertIsNone(hidden_def["result"])

                # Cross-file references (includeDeclaration = True)
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 5,
                        "method": "textDocument/references",
                        "params": {
                            "textDocument": {"uri": main_uri},
                            "position": {"line": 1, "character": 10},
                            "context": {"includeDeclaration": True},
                        },
                    },
                )
                refs_all = read_rpc(proc)["result"]
                self.assertEqual(
                    [(r["uri"], r["range"]["start"]) for r in refs_all],
                    sorted([
                        (helper_uri, {"line": 0, "character": 13}),
                        (main_uri, {"line": 1, "character": 8}),
                        (other_uri, {"line": 1, "character": 6}),
                    ], key=lambda x: (x[0], x[1]["line"], x[1]["character"])),
                )

                # Cross-file references (includeDeclaration = False)
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 6,
                        "method": "textDocument/references",
                        "params": {
                            "textDocument": {"uri": main_uri},
                            "position": {"line": 1, "character": 10},
                            "context": {"includeDeclaration": False},
                        },
                    },
                )
                refs_usage = read_rpc(proc)["result"]
                self.assertEqual(
                    [(r["uri"], r["range"]["start"]) for r in refs_usage],
                    sorted([
                        (main_uri, {"line": 1, "character": 8}),
                        (other_uri, {"line": 1, "character": 6}),
                    ], key=lambda x: (x[0], x[1]["line"], x[1]["character"])),
                )

                send_rpc(proc, {"jsonrpc": "2.0", "id": 7, "method": "shutdown", "params": None})
                read_rpc(proc)
                send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
                self.assertEqual(proc.wait(timeout=2), 0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                proc.stdin.close()
                proc.stdout.close()
                proc.stderr.close()

    def test_addpath_subdirectories_and_root_uri(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            ws = Path(tmpdir).resolve()
            utils_dir = ws / "utils"
            lib_nested_dir = ws / "lib" / "nested"
            unadded_dir = ws / "unadded"
            utils_dir.mkdir(parents=True)
            lib_nested_dir.mkdir(parents=True)
            unadded_dir.mkdir(parents=True)

            util_path = utils_dir / "util_fn.m"
            util_code = "function y = util_fn(x)\n  y = x + 10;\nend\n"
            util_path.write_text(util_code, encoding="utf-8")

            deep_path = lib_nested_dir / "deep_fn.m"
            deep_path.write_text("function y = deep_fn(x)\n  y = x * 3;\nend\n", encoding="utf-8")

            secret_path = unadded_dir / "secret_fn.m"
            secret_path.write_text("function y = secret_fn(x)\n  y = x - 1;\nend\n", encoding="utf-8")

            extra_path = ws / "extra.m"
            extra_path.write_text("function out = extra(a)\n  out = util_fn(a);\nend\n", encoding="utf-8")

            main_path = ws / "main.m"
            main_code = (
                "addpath('utils');\n"
                "addpath(genpath('lib'));\n"
                "a = util_fn(1);\n"
                "b = deep_fn(2);\n"
                "c = secret_fn(3);\n"
            )
            main_path.write_text(main_code, encoding="utf-8")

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
                        "params": {"rootUri": ws.as_uri()},
                    },
                )
                read_rpc(proc)

                main_uri = main_path.as_uri()
                util_uri = util_path.as_uri()
                deep_uri = deep_path.as_uri()
                secret_uri = secret_path.as_uri()
                extra_uri = extra_path.as_uri()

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
                                "text": main_code,
                            }
                        },
                    },
                )
                read_rpc(proc)

                # Definition via addpath('utils')
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 2,
                        "method": "textDocument/definition",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 2, "character": 5}},
                    },
                )
                self.assertEqual(read_rpc(proc)["result"]["uri"], util_uri)

                # Definition via addpath(genpath('lib'))
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 3,
                        "method": "textDocument/definition",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 3, "character": 5}},
                    },
                )
                self.assertEqual(read_rpc(proc)["result"]["uri"], deep_uri)

                # Unadded dir not resolved yet
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 4,
                        "method": "textDocument/definition",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 5}},
                    },
                )
                self.assertIsNone(read_rpc(proc)["result"])

                # Open util_fn.m in subdirectory and find references back in workspace root files
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "method": "textDocument/didOpen",
                        "params": {
                            "textDocument": {
                                "uri": util_uri,
                                "languageId": "matlab",
                                "version": 1,
                                "text": util_code,
                            }
                        },
                    },
                )
                read_rpc(proc)

                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 5,
                        "method": "textDocument/references",
                        "params": {
                            "textDocument": {"uri": util_uri},
                            "position": {"line": 0, "character": 14},
                            "context": {"includeDeclaration": True},
                        },
                    },
                )
                util_refs = read_rpc(proc)["result"]
                self.assertEqual(
                    [(r["uri"], r["range"]["start"]) for r in util_refs],
                    sorted([
                        (util_uri, {"line": 0, "character": 13}),
                        (main_uri, {"line": 2, "character": 4}),
                        (extra_uri, {"line": 1, "character": 8}),
                    ], key=lambda x: (x[0], x[1]["line"], x[1]["character"])),
                )

                # didChange adding addpath('unadded') resolves secret_fn dynamically
                updated_main = "addpath('unadded');\n" + main_code
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "method": "textDocument/didChange",
                        "params": {
                            "textDocument": {"uri": main_uri, "version": 2},
                            "contentChanges": [{"text": updated_main}],
                        },
                    },
                )
                read_rpc(proc)

                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 6,
                        "method": "textDocument/definition",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 5, "character": 5}},
                    },
                )
                self.assertEqual(read_rpc(proc)["result"]["uri"], secret_uri)

                send_rpc(proc, {"jsonrpc": "2.0", "id": 7, "method": "shutdown", "params": None})
                read_rpc(proc)
                send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
                self.assertEqual(proc.wait(timeout=2), 0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                proc.stdin.close()
                proc.stdout.close()
                proc.stderr.close()

    def test_cross_file_workspace_completions(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            ws = Path(tmpdir).resolve()
            utils_dir = ws / "utils"
            lib_nested_dir = ws / "lib" / "nested"
            ignored_dir = ws / "ignored"
            utils_dir.mkdir(parents=True)
            lib_nested_dir.mkdir(parents=True)
            ignored_dir.mkdir(parents=True)

            helper_path = ws / "helper_scale.m"
            helper_path.write_text(
                "function y = helper_scale(x)\n"
                "  tmp_factor = 2;\n"
                "  y = x * tmp_factor;\n"
                "end\n",
                encoding="utf-8",
            )
            (utils_dir / "sub_tool.m").write_text(
                "function out = sub_tool(a)\n"
                "  out = a + 1;\n"
                "end\n",
                encoding="utf-8",
            )
            (lib_nested_dir / "deep_tool.m").write_text(
                "function out = deep_tool(a)\n"
                "  out = a * 3;\n"
                "end\n",
                encoding="utf-8",
            )
            (ignored_dir / "secret_tool.m").write_text(
                "function out = secret_tool(a)\n"
                "  out = a;\n"
                "end\n",
                encoding="utf-8",
            )

            main_path = ws / "main.m"
            main_code = (
                "addpath('utils');\n"
                "addpath(genpath('lib'));\n"
                "function res = main(v)\n"
                "  a = helper_\n"
                "  b = sub_\n"
                "  c = \n"
                "end\n"
            )
            main_path.write_text(main_code, encoding="utf-8")

            proc = subprocess.Popen(
                [SERVER_BIN],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            try:
                send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
                read_rpc(proc)

                main_uri = main_path.as_uri()
                helper_uri = helper_path.as_uri()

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
                                "text": main_code,
                            }
                        },
                    },
                )
                read_rpc(proc)

                # Prefix completion for sibling file function
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 2,
                        "method": "textDocument/completion",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 3, "character": 13}},
                    },
                )
                hel_items = {item["label"]: item for item in read_rpc(proc)["result"]}
                self.assertIn("helper_scale", hel_items)
                self.assertEqual(hel_items["helper_scale"]["kind"], 3)
                self.assertEqual(hel_items["helper_scale"]["detail"], "function y = helper_scale(x)")
                self.assertIn("function y = helper_scale(x)", hel_items["helper_scale"]["documentation"]["value"])
                self.assertNotIn("sub_tool", hel_items)

                # Prefix completion for addpath subdirectory function
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 3,
                        "method": "textDocument/completion",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 10}},
                    },
                )
                sub_items = {item["label"]: item for item in read_rpc(proc)["result"]}
                self.assertIn("sub_tool", sub_items)
                self.assertEqual(sub_items["sub_tool"]["detail"], "function out = sub_tool(a)")

                # Empty-prefix completion includes workspace + addpath/genpath functions, excludes locals & unadded dirs
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 4,
                        "method": "textDocument/completion",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 5, "character": 6}},
                    },
                )
                all_labels = [item["label"] for item in read_rpc(proc)["result"]]
                self.assertIn("helper_scale", all_labels)
                self.assertIn("sub_tool", all_labels)
                self.assertIn("deep_tool", all_labels)
                self.assertNotIn("tmp_factor", all_labels)
                self.assertNotIn("secret_tool", all_labels)

                # In-memory edit in helper_scale.m updates completion signature/functions immediately
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "method": "textDocument/didOpen",
                        "params": {
                            "textDocument": {
                                "uri": helper_uri,
                                "languageId": "matlab",
                                "version": 1,
                                "text": "function y = helper_extra(a, b)\n  y = a + b;\nend\n",
                            }
                        },
                    },
                )
                read_rpc(proc)

                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 5,
                        "method": "textDocument/completion",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 3, "character": 13}},
                    },
                )
                updated_items = {item["label"]: item for item in read_rpc(proc)["result"]}
                self.assertIn("helper_extra", updated_items)
                self.assertNotIn("helper_scale", updated_items)
                self.assertEqual(updated_items["helper_extra"]["detail"], "function y = helper_extra(a, b)")

                send_rpc(proc, {"jsonrpc": "2.0", "id": 6, "method": "shutdown", "params": None})
                read_rpc(proc)
                send_rpc(proc, {"jsonrpc": "2.0", "method": "exit", "params": None})
                self.assertEqual(proc.wait(timeout=2), 0)
            finally:
                if proc.poll() is None:
                    proc.kill()
                proc.stdin.close()
                proc.stdout.close()
                proc.stderr.close()

    def test_function_comment_descriptions_on_hover_and_completion(self):
        with tempfile.TemporaryDirectory() as tmpdir:
            ws = Path(tmpdir).resolve()
            utils_dir = ws / "utils"
            utils_dir.mkdir()

            ext_path = utils_dir / "ext_norm.m"
            ext_path.write_text(
                "%{\n"
                "  Compute Euclidean norm.\n"
                "  Works on vectors.\n"
                "%}\n"
                "function n = ext_norm(v)\n"
                "  n = sqrt(sum(v .* v));\n"
                "end\n",
                encoding="utf-8",
            )

            main_path = ws / "main.m"
            main_code = (
                "% Detached file comment\n"
                "\n"
                "addpath('utils');\n"
                "% Top comment for local_fn.\n"
                "function y = local_fn(x)\n"
                "% Below comment for local_fn.\n"
                "  y = x + 1;\n"
                "end\n"
                "\n"
                "function out = caller(a)\n"
                "  b = local_fn(a);\n"
                "  out = ext_norm(b);\n"
                "  c = loc\n"
                "  d = ext_\n"
                "end\n"
            )
            main_path.write_text(main_code, encoding="utf-8")

            proc = subprocess.Popen(
                [SERVER_BIN],
                stdin=subprocess.PIPE,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
            )
            try:
                send_rpc(proc, {"jsonrpc": "2.0", "id": 1, "method": "initialize", "params": {}})
                read_rpc(proc)

                main_uri = main_path.as_uri()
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
                                "text": main_code,
                            }
                        },
                    },
                )
                read_rpc(proc)

                # Hover on function definition (line 4: function y = local_fn(x))
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 2,
                        "method": "textDocument/hover",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 4, "character": 14}},
                    },
                )
                def_hover = read_rpc(proc)["result"]["contents"]["value"]
                self.assertIn("function y = local_fn(x)", def_hover)
                self.assertIn("Top comment for local_fn.", def_hover)
                self.assertIn("Below comment for local_fn.", def_hover)
                self.assertNotIn("Detached file comment", def_hover)

                # Hover on same-file function reference (line 10: b = local_fn(a);)
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 3,
                        "method": "textDocument/hover",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 10, "character": 8}},
                    },
                )
                ref_hover = read_rpc(proc)["result"]["contents"]["value"]
                self.assertIn("Top comment for local_fn.", ref_hover)
                self.assertIn("Below comment for local_fn.", ref_hover)

                # Hover on cross-file function reference (line 11: out = ext_norm(b);)
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 4,
                        "method": "textDocument/hover",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 11, "character": 10}},
                    },
                )
                ext_hover = read_rpc(proc)["result"]["contents"]["value"]
                self.assertIn("function n = ext_norm(v)", ext_hover)
                self.assertIn("Compute Euclidean norm.\nWorks on vectors.", ext_hover)

                # Completion on local function includes comment description
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 5,
                        "method": "textDocument/completion",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 12, "character": 9}},
                    },
                )
                loc_items = {item["label"]: item for item in read_rpc(proc)["result"]}
                self.assertIn("local_fn", loc_items)
                self.assertIn("Top comment for local_fn.", loc_items["local_fn"]["documentation"]["value"])
                self.assertIn("Below comment for local_fn.", loc_items["local_fn"]["documentation"]["value"])

                # Completion on cross-file function includes block comment description
                send_rpc(
                    proc,
                    {
                        "jsonrpc": "2.0",
                        "id": 6,
                        "method": "textDocument/completion",
                        "params": {"textDocument": {"uri": main_uri}, "position": {"line": 13, "character": 10}},
                    },
                )
                ext_items = {item["label"]: item for item in read_rpc(proc)["result"]}
                self.assertIn("ext_norm", ext_items)
                self.assertIn("Compute Euclidean norm.", ext_items["ext_norm"]["documentation"]["value"])

                send_rpc(proc, {"jsonrpc": "2.0", "id": 7, "method": "shutdown", "params": None})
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
