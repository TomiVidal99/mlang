import subprocess
import unittest


class TestParser(unittest.TestCase):
    def test_c_parser_suite(self):
        res = subprocess.run(
            ["./build/test_parser"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(res.returncode, 0, msg=res.stderr)


if __name__ == "__main__":
    unittest.main()
