"""Load the source checkout's standalone RT scripts for pytest."""
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "machine/jog_rt"))
