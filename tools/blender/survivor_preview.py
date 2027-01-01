"""Preview of the baked survivor and body clips without Blender or the game: skins the dumped walker
mesh with survivor_anim.bin / body_anim.bin like the shaders do (walker_preview.py's skinning and
flat-shaded drawing) and writes a contact sheet (side, front, three-quarter view per frame) and
optionally a GIF.

    python tools/blender/survivor_preview.py --set survivor --clip walk [--mirror] [--frames 12] --out /tmp/walk.png [--gif /tmp/walk.gif]
    python tools/blender/survivor_preview.py --set body --clip fall_fwd --out /tmp/fall.png

Needs numpy and pillow.
"""

import argparse
import json
import math
import os
import sys

import numpy as np
from PIL import Image

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import walker_preview as WP  # noqa: E402

HERE = WP.HERE
ROOT = WP.ROOT


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--set", default="survivor", choices=["survivor", "body"])
	ap.add_argument("--clip", default="walk")
	ap.add_argument("--mirror", action="store_true")
	ap.add_argument("--frames", type=int, default=12)
	ap.add_argument("--anim", default=os.path.join(ROOT, "game", "assets", "anim"))
	ap.add_argument("--mesh", default=os.path.join(HERE, "walker_mesh_lod0.json"))
	ap.add_argument("--out", default="/tmp/survivor_preview.png")
	ap.add_argument("--gif", default="")
	a = ap.parse_args()
	name = a.set + "_anim"
	meta = json.load(open(os.path.join(a.anim, name + ".json")))
	raw = np.fromfile(os.path.join(a.anim, name + ".bin"), dtype="<f4")
	tex = raw.reshape(meta["height"], meta["width"], 4).astype(np.float64)
	mesh = json.load(open(a.mesh))
	v, A, B, W = WP.bones_for(mesh, meta["bones"], a.mirror)
	faces = np.array(mesh["index"]).reshape(-1, 3)
	regions = np.array(mesh["uv2"]).reshape(-1, 2)[:, 0]
	cl = meta["clips"][a.clip]
	views = [0.0, math.pi / 2, math.pi * 0.25]
	body = a.set == "body"
	cell = (420, 260) if body else (230, 300)
	scale = 120.0 if body else 150.0
	n = a.frames
	last = cl["frames"] - 1
	sheet = Image.new("RGB", (cell[0] * n, cell[1] * len(views)), (255, 255, 255))
	for i in range(n):
		# One-shots: frame 0 .. the last frame; loops: evenly over the loop.
		f = round(i * last / max(n - 1, 1)) if not cl["loop"] else int(i * cl["frames"] / n)
		p = WP.pose(tex, cl["row"] + f, v, A, B, W, a.mirror)
		for j, yaw in enumerate(views):
			sheet.paste(WP.draw(p, faces, regions, yaw, cell, scale), (i * cell[0], j * cell[1]))
	sheet.save(a.out)
	if a.gif:
		frames = []
		for f in range(cl["frames"]):
			p = WP.pose(tex, cl["row"] + f, v, A, B, W, a.mirror)
			fr = Image.new("RGB", (cell[0] * 3, cell[1]))
			for j, yaw in enumerate(views):
				fr.paste(WP.draw(p, faces, regions, yaw, cell, scale), (j * cell[0], 0))
			frames.append(fr)
		if body:
			frames += [frames[-1]] * 20  # hold the lying pose
		dur = int(cl["seconds"] * 1000 / cl["frames"]) if "seconds" in cl else 33
		frames[0].save(a.gif, save_all=True, append_images=frames[1:], duration=dur, loop=0)
	print("wrote", a.out, a.gif)


if __name__ == "__main__":
	main()
