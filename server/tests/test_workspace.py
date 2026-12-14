import subprocess
import unittest


class TestWorkspace(unittest.TestCase):
    def test_c_workspace_suite(self):
        res = subprocess.run(
            ["./build/test_workspace"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(res.returncode, 0, msg=res.stderr)


if __name__ == "__main__":
    unittest.main()
