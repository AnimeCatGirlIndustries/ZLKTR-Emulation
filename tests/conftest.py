# SPDX-License-Identifier: MIT
"""No test records a machine in the host's own build store."""
import pytest


@pytest.fixture(autouse=True)
def no_build_store(monkeypatch):
    monkeypatch.delenv("ZLKTR_BUILD_DIR", raising=False)
