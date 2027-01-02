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


def timeline(*events, cold=False):
    data = b"\n".join(json.dumps(x).encode() for x in events)
    return run("--timeline", "--json", *(["--cold"] if cold else []), data=data)


def test_board_clock():
    import runpy

    model = runpy.run_path(str(ROOT / "surface"))
    links = {k: v.hex() for k, v in next(model["demo"]()).items()}
    result = timeline(
        {"at_ns": 5999950000, "mixer": links["mixer"], "erp": links["erp"]},
        {"at_ns": 6000000000, **links},
        {"at_ns": 6000000000, "gpio": "0000"},
        {"at_ns": 6000049999},
        {"at_ns": 6000050000},
        {"at_ns": 6999999999},
        {"at_ns": 7000000000},
        cold=True,
    )
    assert result.returncode == 0, result.stderr
    a, b, c, d, e, f, g = json.loads(result.stdout)["frames"]
    assert not a["ready"]["jog-l"]
    assert b["ok"] == [1, 1, 2, 1, 1]
    assert b["gpio"] and not c["gpio"] and c["ok"] == g["ok"]
    assert not any(d["ready"].values()) and all(e["ready"].values())
    assert f["state"] == "waiting" and g["state"] == "running"


def test_mock_inventory():
    nodes = json.loads(run("--json").stdout)["components"]
    mocks = {
        k: i for i, (k, v) in enumerate(nodes.items()) if v["mode"] in ("stub", "reset")
    }
    result = timeline(
        {"at_ns": 0, "mock": mocks},
        {"at_ns": 1},
        {"at_ns": 2, "mock": dict.fromkeys(mocks)},
    )
    a, b, c = json.loads(result.stdout)["frames"]
    assert a["mock"] == b["mock"] == mocks and c["mock"] == {}


def test_bad_times():
    for event in [
        {},
        {"at_ns": 1},
        {"at_ns": True},
        {"at_ns": 2**53},
        {"at_ns": 2, "mock": {"erp": 1}},
        {"at_ns": 2, "mock": {"adc": -1}},
    ]:
        assert timeline({"at_ns": 2}, event).returncode != 0


def test_exchange_and_standby():
    import runpy

    model = runpy.run_path(str(ROOT / "surface"))
    sample = next(model["demo"]())
    sample["erp"][108] = 5
    links = {
        k: model["checked"](sample[k]).hex()
        for k in ("erp", "panel", "mixer", "jog-l", "jog-r")
    }
    sample["mixer"][0] = 128
    off = model["checked"](sample["mixer"]).hex()
    rows = [
        {"at_ns": 0, "cont": True, "inputs": {"jog-l": "0012" + "00" * 18}, **links},
        {"at_ns": 49999, "jog-l": links["jog-l"]},
        {"at_ns": 50000, "cont": False, **links},
        {"at_ns": 100000, "mixer": off, "jog-l": links["jog-l"]},
        *({"at_ns": 100000 + t} for t in (10999999, 11000000, 81999999, 82000000)),
    ]
    result = timeline(*rows)
    assert result.returncode == 0, result.stderr
    assert result.stdout == timeline(*rows).stdout
    a, b, c, d, e, f, g, h = json.loads(result.stdout)["frames"]
    assert a["write"] and not c["write"]
    assert bytes.fromhex(c["reply"]["panel"])[14] == 1
    assert b["gated"] == 8 and not b["reply"]
    assert [bytes.fromhex(s["reply"]["jog-l"])[1] for s in (a, c, d)] == [0, 0, 16]
    assert all(bytes.fromhex(s["reply"]["jog-r"])[1] == 0 for s in (a, c))
    assert e["state"] == "standby-asked" and f["state"] == "standby-prepared"
    assert g["dsp"] == "released" and h["dsp"] == "reset"


def test_history():
    import runpy

    import pytest

    model = runpy.run_path(str(ROOT / "surface"))
    line = "764 42 3 mcu-panel 11 5 " + "00" * 20
    more = "765 42 3 mcu-erp 6 2 aa"
    frames = model["replay"](model["history"](line + "\n" + more))
    assert frames[0]["observed"]["seq"] == 764
    assert frames[0]["observed"]["bad"] == 5 and frames[0]["bad"][1] == 1
    assert frames[1]["at_ns"] == 42 and frames[1]["observed"]["generation"] == 3
    for suffix in (line, more.replace("765", "766"), more.replace("42 3", "42 4")):
        with pytest.raises(ValueError):
            list(model["history"](line + "\n" + suffix))


def test_invalid_inputs_and_large_jump():
    for event in [
        {"cont": 0},
        {"inputs": {"panel": ""}},
        {"inputs": {"erp": "ff"}},
        {"mock": {"adc": 2**32}},
        {"mock": {"touch": True}},
    ]:
        assert timeline({"at_ns": 0, **event}).returncode
    result = timeline({"at_ns": 0}, {"at_ns": 2**53 - 1}, cold=True)
    assert json.loads(result.stdout)["frames"][-1]["state"] == "armed"


def test_faceplate():
    from xml.etree import ElementTree

    page = run().stdout.decode()
    svg = ElementTree.fromstring(page[page.index("<svg") : page.index("</svg>") + 6])
    lamps = {e.get("data-led"): e for e in svg.iter() if "data-led" in e.attrib}
    assert len(lamps) == len(svg.findall(".//*[@data-led]")) == 162
    assert [e.get("data-channel") for e in svg.findall(".//*[@data-channel]")] == [
        "3",
        "1",
        "2",
        "4",
    ]
    for slot, channel in enumerate([3, 1, 2, 4]):
        cue = lamps[f"panel.cue:{channel - 1}"]
        assert int(cue.get("x")) == 893 + 102 * slot - 24
        for bit in range(11):
            bar = lamps[f"panel.bars.{channel - 1}:{bit}"]
            assert int(bar.get("x")) == 846 + 102 * slot
            assert int(bar.get("y")) == 578 - 15 * bit
    for deck in range(2):
        assert all(f"decks.{deck}.rgb.{i}" in lamps for i in range(12))
        assert all(f"jogs.{deck}.0:{i}" in lamps for i in range(4))
    assert {e.get("data-zone") for e in svg.findall(".//*[@data-zone]")} == {
        "Deck 1",
        "Deck 2",
        "Mixer",
        "Display",
        "USB",
        "Mic",
        "Master",
    }


def test_system_flanks_controller():
    page = run().stdout.decode()
    assert (
        page.index('<aside id="system"')
        < page.index("<svg")
        < page.index('<aside id="checks"')
    )
    for name in ("event", "links", "play", "seek", "probe", "signals"):
        assert page.count(f'id="{name}"') == 1


def test_lcd_deadlines():
    result = run("--turns", "--lcd-hz", "60", "--json")
    assert result.returncode == 0, result.stderr
    out = json.loads(result.stdout)
    samples = out["lcd"]
    assert len(samples) == 301
    assert samples[60]["at_ns"] == 1_000_000_000
    assert samples[60]["jogs"][0]["ms"] == 27
    assert samples[60]["jogs"][1]["ms"] == 1000
    assert samples[-1]["jogs"][0]["ms"] == 0
    assert samples[-1]["jogs"][1]["ms"] == 5000
    assert max(sample["jogs"][0]["age_ns"] for sample in samples) < 10_000_000
    assert len({s["jogs"][0]["ms"] for s in samples[:61]}) == 28
    assert len({s["jogs"][1]["ms"] for s in samples[:61]}) == 61


def test_lcd_latch():
    import runpy

    model = runpy.run_path(str(ROOT / "surface"))

    def wire(seq, ms, side=1):
        data = bytearray(148)
        data[7:14] = bytes([129, 1, 64, seq >> 8, seq & 255, side << 4, 33])
        data[21] = 222
        data[25:27] = ms.to_bytes(2, "little")
        return model["checked"](data).hex()

    rows = [
        {"at_ns": 0, "jog-l": wire(65535, 99), "jog-r": wire(1, 22, 2)},
        {"at_ns": 1_000_000, "jog-l": wire(65535, 200)},
        {"at_ns": 2_000_000, "jog-l": wire(1, 201, 2)},
        {"at_ns": 3_000_000, "jog-l": "00" * 148},
        {"at_ns": 4_000_000, "jog-l": wire(2, 300)},
        {"at_ns": 16_666_667, "jog-l": wire(0, 101)},
        {"at_ns": 33_333_334},
    ]
    data = b"\n".join(json.dumps(x).encode() for x in rows)
    result = run("--timeline", "--lcd-hz", "60", "--json", data=data)
    a, b, c = json.loads(result.stdout)["lcd"]
    assert a["jogs"][0]["ms"] == b["jogs"][0]["ms"] == 99
    assert c["jogs"][0]["ms"] == 101 and c["jogs"][1]["ms"] == 22
    assert b["jogs"][0]["age_ns"] == 16666666


def test_lcd_limits_and_power():
    import runpy

    model = runpy.run_path(str(ROOT / "surface"))

    def sample(seq, clear=False, standby=False):
        data = bytearray(148)
        data[0] = 128 if standby else 0
        data[7:14] = bytes([129, 1, 64, 0, seq, 16, 33])
        data[21] = 94 if clear else 222
        return model["checked"](data).hex()

    rows = [
        sample(1),
        sample(2, clear=True),
        sample(3),
        sample(4, standby=True),
        sample(5),
    ]
    data = b"\n".join(
        json.dumps({"at_ns": n * 20_000_000, "jog-l": v}).encode()
        for n, v in enumerate(rows)
    )
    out = json.loads(run("--timeline", "--lcd-hz", "50", "--json", data=data).stdout)
    assert [s["jogs"][0] is not None for s in out["lcd"]] == [
        True,
        False,
        True,
        False,
        False,
    ]
    for rate in ("0", "241"):
        assert run("--turns", "--lcd-hz", rate).returncode
    assert run(
        "--timeline", "--lcd-hz", "60", data=b'{"at_ns":0}\n{"at_ns":60000000000}'
    ).returncode
