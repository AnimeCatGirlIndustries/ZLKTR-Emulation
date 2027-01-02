"""Original schematic top view. Layout reference DRI1625-B p. 29.

All positions are drawing units. A data-led is a snapshot path with an
optional bit index. Keep geometry independent of the frame and clock.
"""

from xml.etree.ElementTree import Element, SubElement, tostring

CYAN = "#5ddfff"
GOLD = "#ffbc54"
GREEN = "#52edaf"
RED = "#ff655e"
INK = "#0b1016"


def faceplate():
    svg = Element(
        "svg",
        {
            "id": "faceplate",
            "xmlns": "http://www.w3.org/2000/svg",
            "viewBox": "0 0 2095 1120",
            "role": "img",
            "aria-label": "XDJ-XZ top view and replay lamps",
        },
    )
    parent = svg

    def shape(tag, **attrs):
        return SubElement(
            parent, tag, {k.replace("_", "-"): str(v) for k, v in attrs.items()}
        )

    def rect(x, y, w, h, r=5, **attrs):
        return shape(
            "rect", x=x - w // 2, y=y - h // 2, width=w, height=h, rx=r, **attrs
        )

    def circle(x, y, r, **attrs):
        return shape("circle", cx=x, cy=y, r=r, **attrs)

    def text(x, y, name, size=13, color="#ced7df"):
        shape(
            "text", x=x, y=y + size * 0.34, font_size=size, fill=color, stroke="none"
        ).text = name

    def led(node, path, name, color=GOLD):
        node.attrib.update({"data-led": path, "data-color": color})
        SubElement(node, "title").text = name + " · " + path

    def key(x, y, name, path, w=48, h=23, color=GOLD):
        led(rect(x, y, w, h, 4, stroke_width=3), path, name, color)
        text(x, y, name, min(13, (w - 4) // len(name) * 1.5))

    def button(x, y, name, path, r=15, color=GOLD):
        circle(x, y, r + 5, stroke="#47505b")
        led(circle(x, y, r, stroke_width=5), path, name, color)
        if r >= 22:
            text(x, y, name, 15)
        else:
            text(x, y - r - 12, name, 12)

    def knob(x, y, r=17):
        circle(x, y, r + 4, fill="#0b1014", stroke="#596573", stroke_dasharray="2 5")
        circle(x, y, r, fill="url(#cap)", stroke="#7a8490")
        rect(x, y - r // 2, 3, r, 1, fill="#c6d1de", stroke="none")

    def meter(index, x, y, vertical):
        for bit in range(11):
            node = (
                rect(x, y - bit * 15, 8, 11, 1)
                if vertical
                else rect(x + bit * 16, y, 12, 7, 1)
            )
            led(
                node,
                f"panel.bars.{index}:{bit}",
                f"Meter word {index} · bit {bit}",
                RED if bit >= 9 else GOLD if bit >= 6 else GREEN,
            )

    defs = SubElement(svg, "defs")
    for name, first, last in [
        ("cap", "#414954", "#15191f"),
        ("platter", "#303740", "#10141a"),
        ("chassis", "#20272f", "#13191f"),
    ]:
        grad = SubElement(defs, "linearGradient", id=name, x2="0", y2="1")
        SubElement(grad, "stop", {"stop-color": first})
        SubElement(grad, "stop", {"offset": "1", "stop-color": last})
    rect(
        1047,
        581,
        2080,
        1056,
        24,
        fill="url(#chassis)",
        stroke="#637180",
        stroke_width=3,
    )
    rect(1047, 164, 676, 314, 16, fill="#1a2028")
    text(94, 140, "XDJ-XZ", 29)
    text(94, 174, "Z L K T R", 15, "#80a3b9")
    rect(94, 75, 52, 16)
    # The two decks have the same handedness, including pitch and transport.
    for d in range(2):
        parent = SubElement(svg, "g", transform=f"translate({1371 * d} 0)")
        deck = f"decks.{d}."
        jog = f"jogs.{d}."
        x, y = 360, 596
        circle(x, y, 258, fill=INK, stroke="#606b78", stroke_width=4)
        led(circle(x, y, 248, stroke_width=6), jog + "1", "Jog ring", CYAN)
        for angle in range(0, 360, 15):
            shape(
                "ellipse",
                cx=x,
                cy=y - 225,
                rx=20,
                ry=13,
                transform=f"rotate({angle} {x} {y})",
                fill="#171c23",
                stroke="#434f5b",
            )
        circle(x, y, 201, fill="url(#platter)", stroke="#737e89", stroke_width=3)
        for radius in (196, 188, 178, 111, 103):
            circle(x, y, radius, fill="none", stroke="#39434e")
        circle(x, y, 186, fill="none", stroke="#8896a4", stroke_dasharray="1 15")
        led(circle(x, y, 94, stroke_width=3), jog + "2", "LCD backlight", CYAN)
        shape(
            "line",
            x1=x,
            y1=y - 90,
            x2=x,
            y2=y - 63,
            stroke=GOLD,
            stroke_width=7,
            data_needle=d,
            data_pivot=y,
            visibility="hidden",
        )
        text(x, y - 22, f"DECK 0{d + 1}", 22)
        text(x, y + 15, "LCD", 14, "#8899aa")
        text(x, y + 42, "—", 18)
        parent[-1].set("data-lcd", str(d))
        button(94, 1036, "PLAY", jog + "0:0", 37, GREEN)
        button(94, 927, "CUE", jog + "0:1", 37)
        button(63, 304, "IN", jog + "0:2", 16)
        button(125, 304, "OUT", jog + "0:3", 16)
        for bit, (a, b, name) in enumerate(
            [
                (196, 304, "RELOOP"),
                (63, 446, "SLIP"),
                (63, 546, "REV"),
                (661, 375, "VINYL"),
                (680, 540, "MASTER"),
                (644, 540, "SYNC"),
                (654, 733, "M.TEMPO"),
                (574, 921, "RESET"),
            ]
        ):
            path = deck + f"keys:{bit}"
            if bit in (2, 3):
                key(a, b, name, path, 46, 27)
            elif bit in (4, 5):
                key(a, b, name, path, 32, 24)
            else:
                button(a, b, name, path, 12)
        for a in (426, 476, 532, 579):
            circle(a, 304, 11)
        text(500, 278, "CALL     /     DELETE     /     MEMORY")
        knob(661, 304)
        knob(608, 436)
        circle(63, 375, 11)
        text(109, 375, "4 / 8 BEAT")
        rect(63, 714, 52, 30)
        text(63, 714, "SHIFT")
        for b in (783, 839):
            rect(94, b, 82, 33, 16)
            text(94, b, "◀      ▶")
        text(654, 660, "TEMPO")
        circle(654, 680, 10)
        rect(654, 920, 54, 302)
        for tick in range(25):
            rect(654, 800 + tick * 10, 34 if tick % 4 == 0 else 22, 1, 0)
        rect(654, 920, 6, 264)
        rect(654, 920, 42, 42, 4, fill="url(#cap)")
        rect(654, 920, 40, 3, 0, fill="#ccc", stroke="none")
        for i, name in enumerate(("HOT CUE", "BEAT LOOP", "SLIP LOOP", "BEAT JUMP")):
            a = 246 + i * 76
            key(a, 892, name, deck + f"rgb.{i}", 64, 19)
            for row in range(2):
                pad = i + row * 4
                led(
                    rect(a, 961 + row * 76, 63, 63, 7),
                    deck + f"rgb.{4 + pad}",
                    f"Pad {pad + 1}",
                )
    parent = svg
    # Browser and GPIO. GPIO 114's physical assignment is provisional.
    rect(1046, 195, 390, 218, 6, fill="#05090d")
    text(1046, 175, "MAIN DISPLAY", 21, "#688194")
    text(1046, 207, "IPU1   /   NO SCANOUT", 14, "#688194")
    for i, name in enumerate(("rekordbox", "LINK", "USB 1", "USB 2")):
        key(780, 93 + i * 37, name, f"gpio:{4 - i}", 54, 21, CYAN)
    for i, name in enumerate(("BROWSE", "TAG LIST", "INFO", "MENU")):
        key(919 + 84 * i, 61, name, f"gpio:{5 + i}", 70, 21, CYAN)
    button(780, 292, "QUANTIZE", "gpio:0", 9, RED)
    knob(1311, 160, 43)
    key(1311, 224, "114 ?", "gpio:9", 51, 22, CYAN)
    for i in range(2):
        key(1283 + 55 * i, 282, f"LOAD {i + 1}", f"gpio:{10 + i}", 44, 21, CYAN)
        a = 1847 + 103 * i
        text(a, 101, f"USB {i + 1}")
        rect(a, 142, 49, 46)
        rect(a, 142, 31, 12)
        led(rect(a, 177, 32, 5, 2), f"decks.{i}.usb", f"USB {i + 1} STOP", RED)
        circle(a, 210, 10)
    button(2033, 142, "REC", "wake", 10, RED)
    text(2033, 173, "WAKE")
    circle(2033, 210, 10)
    # MIC and MASTER are islands of mixer controls above the decks.
    for i in range(2):
        b = 128 + 82 * i
        key(211, b, f"MIC {i + 1}", f"panel.mic.{i}:0", 45, 22, GREEN)
        for bit, color in [(1, RED), (2, GREEN)]:
            led(
                rect(293, b + bit * 12 - 18, 23, 5, 2),
                f"panel.mic.{i}:{bit}",
                "Clip" if bit == 1 else "Signal",
                color,
            )
        for a in (338, 409, 481, 551):
            knob(a, b)
    button(260, 169, "TALK", "panel.mic.0:3", 10)
    key(635, 210, "ON", "panel.fx:6", 45, 22)
    text(635, 110, "FEEDBACK")
    rect(635, 158, 42, 18)
    knob(1456, 135)
    key(1456, 210, "CUE", "panel.cue:4")
    for a in (1528, 1599, 1670, 1753):
        knob(a, 210)
    for i in range(2):
        text(1497, 121 + i * 28, "LR"[i])
        meter(4 + i, 1515, 121 + i * 28, False)
    led(circle(1700, 135, 5), "panel.fx:7", "Master clip", RED)
    for slot, ch in enumerate((3, 1, 2, 4)):
        a = 893 + 102 * slot
        rect(a, 651, 98, 86, 4, fill="#242c34", data_channel=ch)
        for b in (367, 436, 505, 574, 654):
            knob(a, b, 21 if b == 654 else 17)
        meter(ch - 1, a - 43, 583, True)
        key(a, 714, "CUE", f"panel.cue:{ch - 1}")
        text(a, 750, str(ch), 23)
        for tick in range(11):
            rect(a, 784 + tick * 10, 55, 1, 0)
        rect(a, 837, 6, 121)
        rect(a, 886, 49, 21, 2, fill="url(#cap)")
        rect(a, 886, 47, 2, 0, fill="#ddd", stroke="none")
        rect(a, 959, 49, 24)
        rect(a, 959, 15, 16, 2, fill="url(#cap)")
    text(1046, 995, "CROSSFADER ASSIGN")
    rect(1046, 1049, 154, 7)
    rect(1046, 1049, 27, 48, 3, fill="url(#cap)")
    rect(1046, 1049, 3, 43, 0, fill="#ddd", stroke="none")
    text(779, 416, "AUX")
    text(779, 806, "PHONES")
    for b in (540, 749, 860, 943):
        knob(779, b)
    for b in (368, 469):
        rect(779, b, 43, 19)
    rect(1311, 367, 44, 19)
    text(779, 655, "COLOR FX")
    for i, name in enumerate(("FILTER", "CRUSH", "NOISE", "SWEEP", "DUB", "SPACE")):
        key(
            819 - 40 * (i % 3),
            679 - 48 * (i // 3),
            name,
            f"panel.color:{i}",
            35,
            21,
            CYAN,
        )
    text(1313, 408, "BEAT FX")
    rect(1313, 471, 114, 76)
    for i in range(3):
        led(rect(1277 + i * 36, 470, 30, 7, 2), f"panel.xpad:{i}", "X-PAD", CYAN)
    text(1313, 492, "X-PAD")
    text(1313, 539, "◀    BEAT    ▶")
    for i, name in enumerate(("LOW", "MID", "HI")):
        key(1272 + 41 * i, 655, name, f"panel.fx:{i}", 32, 22, CYAN)
    button(1313, 1036, "FX", "panel.fx:3", 24, CYAN)
    button(1313, 586, "TAP", "panel.fx:4", 17, CYAN)
    button(1354, 593, "Q", "panel.fx:5", 8, RED)
    for b in (714, 784, 860, 943):
        knob(1313, b)
    text(1313, 908, "LEVEL")
    # Section edges follow control groups, not PCB boundaries.
    parent = SubElement(svg, "g", id="zones")
    for name, label, x, y, w, h, color in [
        ("Deck 1", "ERP 01  /  JOG L", 14, 259, 684, 838, CYAN),
        ("Deck 2", "ERP 02  /  JOG R", 1385, 259, 684, 838, CYAN),
        ("Mixer", "MIXER  /  PNL", 718, 319, 666, 778, GOLD),
        ("Display", "DISPLAY  /  GPIO", 720, 35, 660, 277, "#b29bff"),
        ("Mic", "MIC", 176, 63, 510, 181, GOLD),
        ("Master", "MASTER", 1399, 63, 398, 181, GOLD),
        ("USB", "USB  /  REC", 1806, 63, 268, 181, GREEN),
    ]:
        shape(
            "rect",
            x=x,
            y=y,
            width=w,
            height=h,
            rx=10,
            stroke=color,
            stroke_width=2,
            fill=color,
            fill_opacity=".025",
            data_zone=name,
        )
        width = len(label) * 10 + 26
        rect(x + w // 2, y + h - 3, width, 25, 6, stroke=color, fill=INK)
        text(x + w // 2, y + h - 3, label, 16, color)
    return tostring(svg, encoding="unicode")
