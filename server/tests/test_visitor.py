import subprocess
import unittest


class TestVisitor(unittest.TestCase):
    def test_c_visitor_suite(self):
        res = subprocess.run(
            ["./build/test_visitor"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(res.returncode, 0, msg=res.stderr)


if __name__ == "__main__":
    unittest.main()
