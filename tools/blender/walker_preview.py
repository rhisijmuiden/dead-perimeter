"""Preview of the baked walker clips without Blender or the game: skins the dumped walker mesh with
the bone animation texture exactly like the walker shader (same bone rule, quaternion + translation
per bone, linear blend of two bones) and draws flat-shaded frames with PIL.

    python tools/blender/walker_preview.py --clip walk_a [--mirror] [--frames 16] --out /tmp/walk_a.png [--gif /tmp/walk_a.gif]

Needs numpy and pillow. A contact sheet shows side, front and three-quarter views per frame.
"""

import argparse
import json
import math
import os

import numpy as np
from PIL import Image, ImageDraw

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
BONE_NAMES = None

REGION_COL = {0: (170, 160, 140), 1: (95, 100, 90), 2: (95, 100, 90), 3: (60, 70, 95), 4: (40, 35, 30), 5: (170, 160, 140), 6: (50, 40, 30)}


def smoothstep(e0, e1, x):
	t = np.clip((x - e0) / (e1 - e0), 0.0, 1.0)
	return t * t * (3.0 - 2.0 * t)


def bones_for(mesh, names, mirror):
	"""Per vertex (bone a, bone b, weight b); mirrors swap the sides (the shader does the same)."""
	idx = {n: i for i, n in enumerate(names)}
	v = np.array(mesh["vertex"], dtype=np.float64).reshape(-1, 3)
	uv = np.array(mesh["uv"]).reshape(-1, 2)
	uv2 = np.array(mesh["uv2"]).reshape(-1, 2)
	n = len(v)
	A = np.zeros(n, int)
	B = np.zeros(n, int)
	W = np.zeros(n)
	for i in range(n):
		part, w = uv[i]
		region, along = uv2[i]
		y = v[i, 1]
		if mirror and part > 0.5:
			part = {1: 2, 2: 1, 3: 4, 4: 3}[int(round(part))]
		if part < 0.5:
			if abs(region - 1.0) < 0.5:
				if y < 1.15:
					a, b, wb = "pelvis", "spine", np.clip((y - 0.95) / 0.2, 0, 1)
				else:
					a, b, wb = "spine", "chest", np.clip((y - 1.15) / 0.23, 0, 1)
			else:
				a, b, wb = "chest", "head", np.clip(w / 0.7, 0, 1)
		elif part < 2.5:
			s = "L" if part < 1.5 else "R"
			if 3.5 < region < 4.5:
				a, b, wb = "foot_" + s, "foot_" + s, 0.0
			else:
				a, b, wb = "thigh_" + s, "shin_" + s, w
		else:
			s = "L" if part < 3.5 else "R"
			if region < 0.5:
				a, b, wb = "hand_" + s, "hand_" + s, 0.0
			elif w > 0.0:
				a, b, wb = "upperarm_" + s, "forearm_" + s, w
			else:
				a, b, wb = "chest", "upperarm_" + s, 0.35 + 0.65 * smoothstep(0.0, 0.28, along)
		A[i], B[i], W[i] = idx[a], idx[b], wb
	return v, A, B, W


def qrot(q, v):
	u = q[:, :3]
	return v + 2.0 * np.cross(u, np.cross(u, v) + q[:, 3:4] * v)


def pose(tex, row, v, A, B, W, mirror):
	if mirror:
		v = v * np.array([-1.0, 1.0, 1.0])
	qa, ta = tex[row, A * 2], tex[row, A * 2 + 1, :3]
	qb, tb = tex[row, B * 2], tex[row, B * 2 + 1, :3]
	p = (qrot(qa, v) + ta) * (1 - W)[:, None] + (qrot(qb, v) + tb) * W[:, None]
	if mirror:
		p = p * np.array([-1.0, 1.0, 1.0])
	return p


def draw(p, faces, regions, yaw, size, scale=150.0):
	c, s = math.cos(yaw), math.sin(yaw)
	# Camera looks along -depth; yaw 0 = from the walker's right side (+X), front to the right.
	x = -p[:, 2] * c + p[:, 0] * s
	d = p[:, 0] * c + p[:, 2] * s
	img = Image.new("RGB", size, (205, 205, 200))
	dr = ImageDraw.Draw(img)
	gy = size[1] - 12
	dr.line([(0, gy), (size[0], gy)], fill=(120, 110, 95), width=2)
	sx = size[0] / 2 + x * scale
	sy = gy - p[:, 1] * scale
	tri = p[faces]
	nrm = np.cross(tri[:, 2] - tri[:, 0], tri[:, 1] - tri[:, 0])
	nrm /= np.linalg.norm(nrm, axis=1, keepdims=True) + 1e-12
	light = np.array([0.4, 0.8, -0.45])
	light /= np.linalg.norm(light)
	lit = 0.35 + 0.65 * np.clip(nrm @ light, 0, 1)
	depth = d[faces].mean(axis=1)
	for k in np.argsort(depth):  # far to near (smaller d = farther from camera at +d)
		f = faces[k]
		col = REGION_COL.get(int(round(regions[f[0]])), (128, 128, 128))
		dr.polygon([(sx[i], sy[i]) for i in f], fill=tuple(int(cc * lit[k]) for cc in col))
	return img


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--clip", default="walk_a")
	ap.add_argument("--mirror", action="store_true")
	ap.add_argument("--frames", type=int, default=16)
	ap.add_argument("--anim", default=os.path.join(ROOT, "game", "assets", "anim"))
	ap.add_argument("--mesh", default=os.path.join(HERE, "walker_mesh_lod0.json"))
	ap.add_argument("--out", default="/tmp/walker_preview.png")
	ap.add_argument("--gif", default="")
	a = ap.parse_args()
	meta = json.load(open(os.path.join(a.anim, "walker_anim.json")))
	raw = np.fromfile(os.path.join(a.anim, "walker_anim.bin"), dtype="<f4")
	tex = raw.reshape(meta["height"], meta["width"], 4).astype(np.float64)
	mesh = json.load(open(a.mesh))
	v, A, B, W = bones_for(mesh, meta["bones"], a.mirror)
	faces = np.array(mesh["index"]).reshape(-1, 3)
	regions = np.array(mesh["uv2"]).reshape(-1, 2)[:, 0]
	cl = meta["clips"][a.clip]
	views = [0.0, math.pi / 2, math.pi * 0.25]
	cell = (230, 300)
	n = a.frames
	sheet = Image.new("RGB", (cell[0] * n, cell[1] * len(views)), (255, 255, 255))
	gif = []
	for i in range(n):
		row = cl["row"] + int(i * cl["frames"] / n)
		p = pose(tex, row, v, A, B, W, a.mirror)
		for j, yaw in enumerate(views):
			im = draw(p, faces, regions, yaw, cell)
			sheet.paste(im, (i * cell[0], j * cell[1]))
	sheet.save(a.out)
	if a.gif:
		for f in range(cl["frames"]):
			p = pose(tex, cl["row"] + f, v, A, B, W, a.mirror)
			fr = Image.new("RGB", (cell[0] * 3, cell[1]))
			for j, yaw in enumerate(views):
				fr.paste(draw(p, faces, regions, yaw, cell), (j * cell[0], 0))
			gif.append(fr)
		dur = int(1000 / meta["fps"]) if "seconds" in cl else 33
		if "seconds" in cl:
			dur = int(cl["seconds"] * 1000 / cl["frames"])
		gif[0].save(a.gif, save_all=True, append_images=gif[1:], duration=dur, loop=0)
	print("wrote", a.out, a.gif)


if __name__ == "__main__":
	main()
