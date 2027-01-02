import unittest

from motion import Motion


class MotionTests(unittest.TestCase):
    def test_timeout_without_motion_and_restart(self):
        m = Motion()
        self.assertEqual(m.advance(20, 1), (4, 20, False))
        self.assertEqual(m.advance(28933), (4, None, False))
        self.assertEqual(m.advance(1), (4, None, True))
        self.assertEqual(m.advance(1, -1), (0, 28935, False))
        self.assertEqual(m.advance(20, -1), (0xFFFFFFFC, 20, False))

    def test_coincident_and_unsplit_intervals(self):
        m = Motion()
        with self.assertRaises(ValueError):
            m.advance(28935, 1)
        self.assertEqual(m.advance(28934, 1), (4, 28934, True))
