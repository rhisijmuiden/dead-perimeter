"""Preview of the baked soldier clips without Blender or the game: skins the dumped soldier mesh with
the bone animation texture like the soldier shader (same bone rule, quaternion + translation per
bone, linear blend of two bones; no aim pitch / lean, i.e. a level aim) and draws flat-shaded frames
with PIL. The muzzle the renderer computes from the rifle bone (tracers, flashes) is drawn as a red
dot with a short line along the barrel: it must sit on the muzzle in every frame.

    python tools/blender/soldier_preview.py --rig rifle --clip aim [--frames 12] --out /tmp/aim.png [--gif /tmp/aim.gif]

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

# Region colours: 0 skin, 1 camo, 2 gear, 3 metal, 4 boots / gloves, 5 helmet, 6 ghillie, 7 polymer.
REGION_COL = {0: (190, 150, 120), 1: (96, 102, 70), 2: (120, 112, 80), 3: (45, 45, 48), 4: (40, 34, 28), 5: (88, 95, 64), 6: (78, 86, 56), 7: (55, 52, 48)}
MUZZLE = {"rifle": (0.13, 1.45, -0.88), "sniper": (0.13, 1.45, -1.2)}


def bones_for(mesh, names):
	"""Per vertex (bone a, bone b, weight b): soldier_anim.py vertex_bones / the shader's rule."""
	idx = {n: i for i, n in enumerate(names)}
	v = np.array(mesh["vertex"], dtype=np.float64).reshape(-1, 3)
	uv = np.array(mesh["uv"]).reshape(-1, 2)
	uv2 = np.array(mesh["uv2"]).reshape(-1, 2)
	n = len(v)
	A = np.zeros(n, int)
	B = np.zeros(n, int)
	W = np.zeros(n)
	cl = lambda x: min(max(x, 0.0), 1.0)
	for i in range(n):
		part, w = uv[i]
		region, along = uv2[i]
		y = v[i, 1]
		if part < 0.5:
			if w <= 0.0:
				a, b, wb = ("pelvis", "spine", cl((y - 0.95) / 0.2)) if y < 1.15 else ("spine", "chest", cl((y - 1.15) / 0.23))
			elif w < 0.99:
				a, b, wb = "chest", "neck", cl(w / 0.7)
			else:
				a, b, wb = "head", "head", 0.0
		elif part < 2.5:
			s = "L" if part < 1.5 else "R"
			if 3.5 < region < 4.5:
				a, b, wb = "shin_" + s, "foot_" + s, cl((0.15 - y) / 0.08)
			else:
				a, b, wb = "thigh_" + s, "shin_" + s, w
		elif part < 4.5:
			s = "L" if part < 3.5 else "R"
			if 3.5 < region < 4.5:
				a, b, wb = "hand_" + s, "hand_" + s, 0.0
			elif w > 0.0:
				a, b, wb = "upperarm_" + s, "forearm_" + s, w
			else:
				a, b, wb = "chest", "upperarm_" + s, 0.35 + 0.65 * along
		else:
			a, b, wb = "rifle", "rifle", 0.0
		A[i], B[i], W[i] = idx[a], idx[b], wb
	return v, A, B, W


def qrot(q, v):
	u = q[..., :3]
	return v + 2.0 * np.cross(u, np.cross(u, v) + q[..., 3:4] * v)


def pose(tex, row, v, A, B, W):
	qa, ta = tex[row, A * 2], tex[row, A * 2 + 1, :3]
	qb, tb = tex[row, B * 2], tex[row, B * 2 + 1, :3]
	return (qrot(qa, v) + ta) * (1 - W)[:, None] + (qrot(qb, v) + tb) * W[:, None]


def muzzle(tex, row, rb, rig):
	q, t = tex[row, rb * 2], tex[row, rb * 2 + 1, :3]
	m = qrot(q, np.array(MUZZLE[rig])) + t
	d = qrot(q, np.array([0.0, 0.0, -1.0]))
	return m, d


def project(p, yaw, size, scale, cy):
	c, s = math.cos(yaw), math.sin(yaw)
	x = -p[..., 2] * c + p[..., 0] * s
	d = p[..., 0] * c + p[..., 2] * s
	gy = size[1] - 12
	return size[0] / 2 + x * scale, gy - (p[..., 1] - cy) * scale, d


def draw(p, faces, regions, yaw, size, mz, scale=150.0, cy=0.0):
	img = Image.new("RGB", size, (205, 205, 200))
	dr = ImageDraw.Draw(img)
	gy = size[1] - 12
	dr.line([(0, gy + cy * scale), (size[0], gy + cy * scale)], fill=(120, 110, 95), width=2)
	sx, sy, d = project(p, yaw, size, scale, cy)
	tri = p[faces]
	nrm = np.cross(tri[:, 2] - tri[:, 0], tri[:, 1] - tri[:, 0])
	nrm /= np.linalg.norm(nrm, axis=1, keepdims=True) + 1e-12
	light = np.array([0.4, 0.8, -0.45])
	light /= np.linalg.norm(light)
	lit = 0.35 + 0.65 * np.clip(nrm @ light, 0, 1)
	depth = d[faces].mean(axis=1)
	for k in np.argsort(depth):
		f = faces[k]
		col = REGION_COL.get(int(round(regions[f[0]])), (128, 128, 128))
		dr.polygon([(sx[i], sy[i]) for i in f], fill=tuple(int(cc * lit[k]) for cc in col))
	m, dv = mz
	a = project(m, yaw, size, scale, cy)
	b = project(m + dv * 0.5, yaw, size, scale, cy)
	dr.line([(a[0], a[1]), (b[0], b[1])], fill=(230, 40, 30), width=1)
	dr.ellipse([a[0] - 2, a[1] - 2, a[0] + 2, a[1] + 2], fill=(230, 40, 30))
	return img


def main():
	ap = argparse.ArgumentParser()
	ap.add_argument("--rig", default="rifle")
	ap.add_argument("--clip", default="patrol")
	ap.add_argument("--frames", type=int, default=12)
	ap.add_argument("--anim", default=os.path.join(ROOT, "game", "assets", "anim"))
	ap.add_argument("--mesh-dir", default=HERE)
	ap.add_argument("--scale", type=float, default=150.0)
	ap.add_argument("--out", default="/tmp/soldier_preview.png")
	ap.add_argument("--gif", default="")
	a = ap.parse_args()
	meta = json.load(open(os.path.join(a.anim, "soldier_anim.json")))
	raw = np.fromfile(os.path.join(a.anim, "soldier_anim.bin"), dtype="<f4")
	tex = raw.reshape(meta["height"], meta["width"], 4).astype(np.float64)
	mesh = json.load(open(os.path.join(a.mesh_dir, "soldier_mesh_%s.json" % a.rig)))
	v, A, B, W = bones_for(mesh, meta["bones"])
	faces = np.array(mesh["index"]).reshape(-1, 3)
	regions = np.array(mesh["uv2"]).reshape(-1, 2)[:, 0]
	cl = meta["rigs"][a.rig][a.clip]
	rb = meta["rifle_bone"]
	views = [0.0, math.pi / 2, math.pi * 0.25]
	cell = (int(1.5 * a.scale), int(2.0 * a.scale))
	n = a.frames
	sheet = Image.new("RGB", (cell[0] * n, cell[1] * len(views)), (255, 255, 255))
	span = cl["frames"] if cl["loop"] else cl["frames"] - 1
	for i in range(n):
		row = cl["row"] + int(round(i * span / (n if cl["loop"] else max(n - 1, 1))))
		p = pose(tex, row, v, A, B, W)
		for j, yaw in enumerate(views):
			sheet.paste(draw(p, faces, regions, yaw, cell, muzzle(tex, row, rb, a.rig), a.scale), (i * cell[0], j * cell[1]))
	sheet.save(a.out)
	if a.gif:
		gif = []
		for f in range(cl["frames"]):
			row = cl["row"] + f
			p = pose(tex, row, v, A, B, W)
			fr = Image.new("RGB", (cell[0] * 3, cell[1]))
			for j, yaw in enumerate(views):
				fr.paste(draw(p, faces, regions, yaw, cell, muzzle(tex, row, rb, a.rig), a.scale), (j * cell[0], 0))
			gif.append(fr)
		secs = cl.get("seconds") or (cl.get("stride_m", 1.2) / 1.0)
		gif[0].save(a.gif, save_all=True, append_images=gif[1:], duration=max(20, int(secs * 1000 / cl["frames"])), loop=0)
	print("wrote", a.out, a.gif)


if __name__ == "__main__":
	main()
