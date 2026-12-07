import importlib.util
import sys
import unittest
from pathlib import Path
from unittest.mock import Mock, patch


class FrameTest(unittest.TestCase):
    def test_grab_returns_frame_and_detection(self):
        spec = importlib.util.spec_from_file_location(
            "camera_viewer", Path(__file__).with_name("live.py")
        )
        viewer = importlib.util.module_from_spec(spec)
        dependencies = {name: Mock() for name in ("numpy", "cv2", "ultralytics")}
        # Import the viewer without loading a model or starting its camera and HTTP server.
        with (
            patch.dict(sys.modules, dependencies),
            patch("threading.Thread"),
            patch("http.server.ThreadingHTTPServer"),
            patch("builtins.print"),
        ):
            spec.loader.exec_module(viewer)

        packet = b"FRAME 3\nabc\nDET 0.75 0.25 1 12 4\n"
        with (
            patch.object(viewer.os, "read", side_effect=[BlockingIOError, packet]),
            patch.object(viewer.os, "write") as write,
        ):
            frame, detection = viewer.grab(7)

        write.assert_called_once_with(7, b"s")
        self.assertEqual(frame, b"abc")
        self.assertEqual(
            detection,
            {"person": 0.75, "none": 0.25, "is": True, "ms": 12, "count": 4},
        )


if __name__ == "__main__":
    unittest.main()
