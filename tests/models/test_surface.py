"""Synthetic, independent observations at the five MCU boundaries."""

import json
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]


def run(*args, data=b""):
    return subprocess.run(
        [ROOT / "surface", *args], input=data, capture_output=True, check=False
    )


def test_show():
    result = run("--json")
    assert result.returncode == 0, result.stderr
    frames = json.loads(result.stdout)["frames"]
    live = frames[0]
    assert live["ok"] == [1] * 5 and live["state"] == "running"
    assert live["decks"][0]["rgb"][0] == [255, 0, 0, 0]
    assert live["decks"][1]["rgb"][4] == [0, 0, 255, 1]
    assert live["jogs"][0] == [3, 2, 5] and live["jogs"][1] == [4, 1, 3]
    assert live["panel"]["cue"] == 17 and live["panel"]["bars"][0] == 0x407
    assert live["panel"]["duty"] == 21
    dim = frames[1]
    assert dim["panel"]["duty"] == 11
    fault = frames[2]
    assert fault["bad"] == [1] * 5
    for key in ("decks", "jogs", "panel"):
        assert fault[key] == dim[key]
    assert frames[-1]["dsp"] == "reset"
    assert frames[-1]["state"] == "standby-done"
    assert frames[-1]["jogs"] == [[0, 0, 0]] * 2
    assert frames[-1]["panel"]["bars"] == [0] * 6


def test_wires_only():
    record = {"erp": "00" * 116, "panel": "00" * 20}
    result = run("--frames", "--json", data=json.dumps(record).encode())
    assert result.returncode == 0, result.stderr
    snap = json.loads(result.stdout)["frames"][0]
    assert snap["bad"] == [1, 1, 0, 0, 0] and snap["panel"] is None
    assert snap["decks"] is None


def test_invalid_streams():
    for data in [b"", b'{"panel":"11"}', b'{"led":"00"}', b"{}\n" * 601]:
        assert run("--frames", "--json", data=data).returncode != 0


def test_internal_panel_and_gpio():
    lamps = bytearray(24)
    lamps[:2] = b"\xf8\x05"
    lamps[17] = 0xFF
    lamps[21] = 64
    record = {"lamps": lamps.hex(), "gpio": "0801"}
    result = run("--frames", "--json", data=json.dumps(record).encode() + b"\n{}")
    first, held = json.loads(result.stdout)["frames"]
    assert first == held
    assert first["panel"]["bars"] == [5, 0, 0, 0, 0, 0]
    assert first["panel"]["cue"] == 31 and first["panel"]["duty"] == 11
    assert first["gpio"] == 2049 and first["ok"] == [0] * 5
    assert first["dsp"] == "unobserved"


def test_page():
    result = run()
    assert result.returncode == 0
    assert b"__DATA__" not in result.stdout and b"Mock lamps" in result.stdout


def test_five_streams():
    import runpy
    import socket
    import tempfile
    from contextlib import ExitStack

    model = runpy.run_path(str(ROOT / "surface"))
    sample = next(model["demo"]())
    with ExitStack() as stack:
        tmp_path = Path(stack.enter_context(tempfile.TemporaryDirectory(dir="/tmp")))
        servers = {}
        for name in ("erp", "panel", "mixer", "jog-l", "jog-r"):
            sock = stack.enter_context(socket.socket(socket.AF_UNIX))
            sock.bind(str(tmp_path / name))
            sock.listen()
            servers[name] = sock
        rows = model["observe"](tmp_path, 3)
        next(rows)
        peers = {}
        for name, sock in servers.items():
            peer = stack.enter_context(sock.accept()[0])
            peers[name] = peer
            peer.sendall(b"\xff" + sample[name][:4])
        assert next(rows) == {}
        for name, peer in peers.items():
            peer.sendall(sample[name][4:])
        result = next(rows)
        rows.close()
        assert result == {k: sample[k] for k in servers}
        for peer in peers.values():
            assert peer.recv(1) == b""


def test_unwritten_stream():
    import runpy

    model = runpy.run_path(str(ROOT / "surface"))
    scan = model["last_checked"]
    pending = bytearray(4096)
    assert scan(pending, 148) is None
    assert len(pending) == 147
    frame = next(model["demo"]())["jog-l"]
    pending.extend(frame)
    assert scan(pending, 148) == frame
    assert not pending


def test_erp_deadline_without_another_frame():
    import runpy

    model = runpy.run_path(str(ROOT / "surface"))
    erp = bytearray(116)
    erp[111] = 0x53
    row = json.dumps({"erp": model["checked"](erp).hex()}).encode()
    result = run("--frames", "--json", data=row + b"\n{}" * 7)
    frames = json.loads(result.stdout)["frames"]
    assert [f["wake"] for f in frames] == [0] * 7 + [1]


def test_inventory():
    model = json.loads(run("--json").stdout)["components"]
    assert model["dsp"]["part"] == "D810"
    assert model["adc"]["mode"] == "stub"
    assert model["panel"]["parent"] == "soc"
    assert [model[k]["bus"] for k in ("erp", "panel", "mixer", "jog-l", "jog-r")] == [
        "ECSPI4 CS0",
        "ECSPI4 CS1",
        "ECSPI5",
        "ECSPI3",
        "ECSPI2",
    ]
    for node in model.values():
        assert node["parent"] is None or node["parent"] in model
