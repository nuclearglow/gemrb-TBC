# Draw the tabs of the windows Settings and Assign Keys with photocraft-cli and write TBTAB.BAM.
# Usage: python3 -I draw_tabs.py OUT_DIR. The drawing uses no picture of the game.
import json, os, struct, subprocess, sys, zlib

OUT = sys.argv[1]
W, H = 150, 28
FRAMES = ("normal", "pressed", "selected")


def tab(kind):
    lit = kind == "selected"
    down = 1 if kind == "pressed" else 0
    rim = [[0, "#b9a271"], [0.35, "#7d6a45"], [1, "#4b3e29"]]
    stone = {"normal": [[0, "#0c0a08"], [0.45, "#2c241c"], [1, "#4b4034"]],
             "pressed": [[0, "#080706"], [0.45, "#1f1a14"], [1, "#3a3128"]],
             "selected": [[0, "#120c07"], [0.45, "#3a2c1a"], [1, "#665034"]]}[kind]
    steps = [
        ("shape.create", dict(kind="roundedRect", rect=[0, 0, W, H + 12], radii=[10, 10, 0, 0], name="rim",
                              fill=dict(gradient=dict(stops=rim, angle=-90)))),
        ("shape.create", dict(kind="roundedRect", rect=[1, 1, W - 2, H + 12], radii=[9, 9, 0, 0], name="gap", fill="#090705")),
        ("shape.create", dict(kind="roundedRect", rect=[3, 3 + down, W - 6, H + 12], radii=[7, 7, 0, 0], name="face", fill="#2a221a")),
        ("layer.new.layer", dict(name="stone")),
        ("filter.render.clouds", dict(seed=11, foreground="#ffffff", background="#000000")),
        ("filter.noise.addNoise", dict(amount=14, distribution="gaussian", monochromatic=True, seed=5)),
        ("filter.pixelate.crystallize", dict(cellSize=3, seed=3)),
        ("filter.noise.addNoise", dict(amount=8, distribution="gaussian", monochromatic=True, seed=9)),
        ("image.adjustments.gradientMap", dict(stops=stone)),
        ("layer.setProps", dict(clipped=True)),
    ]
    # the light comes from above: a pale edge below the rim, a dark foot
    steps += [
        ("shape.create", dict(kind="rect", rect=[0, 0, W, H], name="shade",
                              fill=dict(gradient=dict(stops=[[0, "#000000"], [1, "#000000"]], opacityStops=[[0, 0.0], [0.5, 0.05], [1, 0.0 if lit else 0.6]], angle=-90)))),
        ("layer.setProps", dict(clipped=True)),
    ]
    if lit:
        # the glow of the selected section button, open at the foot
        steps += [
            ("shape.create", dict(kind="roundedRect", rect=[2, 2, W - 4, H + 12], radii=[8, 8, 0, 0], name="glow", fill=None,
                                  stroke=dict(width=1.4, align="inside", color=dict(gradient=dict(
                                      stops=[[0, "#ff9a1e"], [0.18, "#ffc23a"], [0.4, "#f07c12"], [0.62, "#ffb52c"], [0.8, "#e9760f"], [1, "#ffa726"]], angle=0))))),
            ("layer.layerStyle.outerGlow", dict(color="#ff7a10", opacity=55, size=5)),
        ]
    return steps


def png_rows(path):
    raw = subprocess.run(["magick", path, "-depth", "8", "rgba:-"], capture_output=True, check=True).stdout
    assert len(raw) == W * H * 4, len(raw)
    return [tuple(raw[i:i + 4]) for i in range(0, len(raw), 4)]


def draw(kind):
    name = os.path.join(OUT, "tab-" + kind)
    args = ["photocraft-cli", "run", "--new", json.dumps(dict(width=W, height=H, background="transparent"))]
    for command, params in tab(kind):
        args += ["--cmd", command, "--params", json.dumps(params)]
    subprocess.run(args + ["--out", name + ".pcraft"], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(["photocraft-cli", "convert", name + ".pcraft", name + ".png"], check=True, stdout=subprocess.DEVNULL)
    # the title band is black: a half transparent edge becomes dark
    pixels = []
    for r, g, b, a in png_rows(name + ".png"):
        pixels.append(None if a < 64 else tuple(c * a // 255 for c in (r, g, b)))
    return pixels


def bam(frames):
    """A BAM V1 with one cycle. Color 0 is transparent."""
    colors = sorted({p for f in frames for p in f if p})
    # fewer colors: drop the low bits until the palette has room
    bits = 0
    cut = lambda p, bits: tuple((c >> bits << bits) + (1 << bits >> 1) for c in p)
    while len({cut(p, bits) for p in colors}) > 255:
        bits += 1
    groups = {}
    for p in (p for f in frames for p in f if p):
        groups.setdefault(cut(p, bits), []).append(p)
    names = {key: i + 1 for i, key in enumerate(sorted(groups))}
    palette = [(0, 255, 0)] + [tuple(sum(c) // len(c) for c in zip(*groups[key])) for key in sorted(groups)]
    palette += [(0, 0, 0)] * (256 - len(palette))
    head = 0x18
    table = head + 12 * len(frames) + 4
    lookup = table + 1024
    data = lookup + 2 * len(frames)
    entries = body = b""
    for f in frames:
        entries += struct.pack("<HHhhI", W, H, 0, 0, (data + len(body)) | 0x80000000)
        body += bytes(names[cut(p, bits)] if p else 0 for p in f)
    out = struct.pack("<4s4sHBBIII", b"BAM ", b"V1  ", len(frames), 1, 0, head, table, lookup)
    out += entries + struct.pack("<HH", len(frames), 0)
    out += b"".join(bytes((b, g, r, 0)) for r, g, b in palette)
    out += struct.pack("<%dH" % len(frames), *range(len(frames))) + body
    print("colors", len(groups), "bits", bits, "bytes", len(out))
    return out


os.makedirs(OUT, exist_ok=True)
with open(os.path.join(OUT, "TBTAB.BAM"), "wb") as f:
    f.write(bam([draw(kind) for kind in FRAMES]))
