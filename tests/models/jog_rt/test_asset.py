import subprocess
import unittest
from pathlib import Path

JOG = Path(__file__).resolve().parents[3] / "jog"


class Commands(unittest.TestCase):
    def test_bad_arguments(self):
        for args in ([], ["demo"], ["fixture", "unexpected"], ["unknown"]):
            result = subprocess.run([JOG, *args], capture_output=True, check=False)
            self.assertEqual(result.returncode, 2)
            self.assertEqual(result.stdout, b"")
