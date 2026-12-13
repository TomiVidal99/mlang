import subprocess
import unittest


class TestTokenizer(unittest.TestCase):
    def test_c_tokenizer_suite(self):
        res = subprocess.run(
            ["./build/test_tokenizer"],
            capture_output=True,
            text=True,
        )
        self.assertEqual(res.returncode, 0, msg=res.stderr)


if __name__ == "__main__":
    unittest.main()
