"""Soldier animation: an 18-bone armature (with the rifle as a prop bone) and hand-keyed clips in
Blender, baked to a bone animation texture that the soldier shader samples per vertex. Same pipeline
as the walkers (walker_anim.py); see docs/ARCHITECTURE.md "Soldier animation (VAT)".

Run headless with the bpy module (pip install bpy, Python 3.13) or with Blender itself:

    python tools/blender/soldier_anim.py [--out game/assets/anim] [--mesh-dir tools/blender]
                                         [--blend tools/blender/soldier.blend]
    blender -b -P tools/blender/soldier_anim.py -- [same options]

Writes <out>/soldier_anim.bin (RGBA32F texels, little endian, row-major), <out>/soldier_anim.json
(bones, clip tables per rig) and the authored scene (both rigs, skinned meshes, one action per clip).

Two rigs share the skeleton and the keys: "rifle" (riflemen) and "sniper" (the long rifle puts the
hands and elbows further forward, so the rest pose differs). Each rig's clips are baked against its
own rest pose; the shader only ever sees absolute texture rows, so one texture holds both.

Arms: IK chains onto hand targets that are children of the rifle bone, so both hands stay on the
rifle whatever it does; the clips key the rifle (in armature space), the trunk, head and feet.

Gameplay contract (the muzzle): in the aim clips the rifle bone's pose is AIM_LIFT (a pure
translation) plus a breathing sway of a few millimetres, and the fire clips start exactly at
AIM_LIFT. The renderer pitches the arms + rifle to the target about the rifle's shoulder pivot
(SHOULDER_PIVOT carried by the rifle bone) and reads the rifle bone's pose from its own copy of the
texture to put tracers and muzzle flashes on the drawn muzzle (dp_people.cpp soldier_rifle_pose).

Coordinates: authored in Blender space, the soldier faces +Y, Z up, +X is its right. Godot's soldier
faces -Z with Y up, so Godot (x, y, z) = Blender (x, z, -y). The bake converts to Godot space.
"""

import argparse
import json
import math
import os
import struct
import sys

import bpy
from mathutils import Matrix, Quaternion, Vector

FPS = 30
ANKLE_H = 0.08

# Rifle pose constants, Godot space: keep in sync with dp_people.cpp (RIFLE_MUZZLE, AIM_LIFT,
# SHOULDER_PIVOT). The bake checks the aim clips against them.
AIM_LIFT = (-0.045, 0.13, 0.03)
SHOULDER_PIVOT = (0.0, 1.42, -0.02)
MUZZLE = {"rifle": (0.13, 1.45, -0.88), "sniper": (0.13, 1.45, -1.2)}
OPTIC = {"rifle": (0.13, 1.522, -0.22), "sniper": (0.13, 1.535, -0.16)}  # rear of the optic (eyepiece)

# ----------------------------------------------------------------------------- skeleton
# Body bones: Godot rest coordinates of the soldier mesh (dp_people.cpp make_soldier_mesh); the arm
# joints come from the rig (rifle / sniper). The order is the texture's bone order: keep it in sync
# with the shader (dp_people.cpp SOLDIER_MAIN_VAT) and soldier_preview.py.
BODY = [
	("pelvis", None, (0.0, 0.93, 0.0), (0.0, 1.0, 0.0)),
	("spine", "pelvis", (0.0, 1.0, 0.0), (0.0, 1.25, 0.0)),
	("chest", "spine", (0.0, 1.25, 0.0), (0.0, 1.5, 0.0)),
	("neck", "chest", (0.0, 1.5, 0.0), (0.0, 1.6, -0.01)),
	("head", "neck", (0.0, 1.6, -0.01), (0.0, 1.8, 0.0)),
	("thigh_L", "pelvis", (-0.1, 0.95, 0.0), (-0.1, 0.5, -0.01)),
	("shin_L", "thigh_L", (-0.1, 0.5, -0.01), (-0.1, 0.08, 0.01)),
	("foot_L", "shin_L", (-0.1, 0.08, 0.01), (-0.1, 0.08, -0.15)),
	("thigh_R", "pelvis", (0.1, 0.95, 0.0), (0.1, 0.5, -0.01)),
	("shin_R", "thigh_R", (0.1, 0.5, -0.01), (0.1, 0.08, 0.01)),
	("foot_R", "shin_R", (0.1, 0.08, 0.01), (0.1, 0.08, -0.15)),
]
ARM_NAMES = ["upperarm_L", "forearm_L", "hand_L", "upperarm_R", "forearm_R", "hand_R", "rifle"]
BONE_NAMES = [b[0] for b in BODY] + ARM_NAMES
RIFLE_BONE = BONE_NAMES.index("rifle")
TEX_W = (len(BONE_NAMES) + 1) * 2  # + one meta "bone": texel 0 = (aim layering weight, 0, 0, 0)

# Arm joints per rig (dp_people.cpp make_soldier_mesh: shoulder, elbow, hand; grip = hand on the
# pistol grip, fore = support hand on the fore-end).
RIGS = {
	"rifle": {
		"rs": (0.215, 1.43, -0.01), "re": (0.25, 1.2, -0.1), "rh": (0.13, 1.37, -0.235),
		"ls": (-0.215, 1.43, -0.01), "le": (-0.13, 1.22, -0.36), "lh": (0.12, 1.395, -0.56),
	},
	"sniper": {
		"rs": (0.215, 1.43, -0.01), "re": (0.25, 1.2, -0.14), "rh": (0.13, 1.37, -0.3),
		"ls": (-0.215, 1.43, -0.01), "le": (-0.13, 1.22, -0.4), "lh": (0.12, 1.395, -0.64),
	},
}


def g2b(p):
	"""Godot point -> Blender point."""
	return Vector((p[0], -p[2], p[1]))


# Blender -> Godot basis change: Godot (x, y, z) = (bx, bz, -by).
C = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))
C_INV = C.inverted()


def vsub(a, b):
	return tuple(x - y for x, y in zip(a, b))


def vadd(a, b):
	return tuple(x + y for x, y in zip(a, b))


def vnorm(a):
	n = math.sqrt(sum(x * x for x in a))
	return tuple(x / n for x in a)


def vscale(a, s):
	return tuple(x * s for x in a)


def rig_bones(rig):
	"""(name, parent, head, tail) for every deforming bone of a rig, Godot coordinates."""
	r = RIGS[rig]
	out = list(BODY)
	for s in ("L", "R"):
		sh, el, ha = r[s.lower() + "s"], r[s.lower() + "e"], r[s.lower() + "h"]
		out.append(("upperarm_" + s, "chest", sh, el))
		out.append(("forearm_" + s, "upperarm_" + s, el, ha))
		out.append(("hand_" + s, "forearm_" + s, ha, vadd(ha, vscale(vnorm(vsub(ha, el)), 0.07))))
	grip = (0.13, 1.40, r["rh"][2])
	out.append(("rifle", None, grip, (0.13, 1.40, r["rh"][2] - 0.3)))
	order = {n: i for i, n in enumerate(BONE_NAMES)}
	out.sort(key=lambda b: order[b[0]])
	return out


# ----------------------------------------------------------------------------- skinning rule
# Bone pair (a, b) and weight of b per vertex, from the mesh channels: UV.x part (0 body, 1/2 legs
# L/R, 3/4 arms L/R, 5 rifle), UV.y child weight (knee, elbow, neck: 0 .. 1), UV2.x region (0 skin,
# 1 camo, 2 gear, 3 metal, 4 boots / gloves, 5 helmet, 6 ghillie, 7 polymer), UV2.y on the arms the
# aim weight (0 at the shoulder .. 1 from ~0.23 m down the arm), rest height. The soldier shader
# (dp_people.cpp SOLDIER_MAIN_VAT) implements the same rule.


def clamp01(x):
	return min(max(x, 0.0), 1.0)


def vertex_bones(part, w, region, along, y):
	if part < 0.5:
		if w <= 0.0:  # trunk, gear, pack, ghillie cape: pelvis -> spine -> chest by height
			if y < 1.15:
				return "pelvis", "spine", clamp01((y - 0.95) / 0.2)
			return "spine", "chest", clamp01((y - 1.15) / 0.23)
		if w < 0.99:  # neck (and the hood's neck ring)
			return "chest", "neck", clamp01(w / 0.7)
		return "head", "head", 0.0  # head, face, helmet, hood
	if part < 2.5:
		s = "L" if part < 1.5 else "R"
		if 3.5 < region < 4.5:  # boot: the shaft on the shin, the foot on the foot
			return "shin_" + s, "foot_" + s, clamp01((0.15 - y) / 0.08)
		return "thigh_" + s, "shin_" + s, w
	if part < 4.5:
		s = "L" if part < 3.5 else "R"
		if 3.5 < region < 4.5:  # glove
			return "hand_" + s, "hand_" + s, 0.0
		if w > 0.0:
			return "upperarm_" + s, "forearm_" + s, w
		# The top of the upper arm follows the chest partly: the arm root stays in the shoulder.
		return "chest", "upperarm_" + s, 0.35 + 0.65 * along
	return "rifle", "rifle", 0.0


# ----------------------------------------------------------------------------- scene


def reset_scene():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	sc = bpy.context.scene
	sc.render.fps = FPS
	return sc


def build_armature(rig):
	bones = rig_bones(rig)
	arm = bpy.data.armatures.new("soldier_" + rig)
	ob = bpy.data.objects.new("soldier_rig_" + rig, arm)
	bpy.context.scene.collection.objects.link(ob)
	for o in bpy.context.view_layer.objects:
		o.select_set(False)
	bpy.context.view_layer.objects.active = ob
	ob.select_set(True)
	bpy.ops.object.mode_set(mode="EDIT")
	eb = {}

	def bone(name, head, tail, parent=None, deform=True):
		b = arm.edit_bones.new(name)
		b.head = g2b(head)
		b.tail = g2b(tail)
		d = (b.tail - b.head).normalized()
		b.align_roll(Vector((0, 0, 1)) if abs(d.z) < 0.5 else Vector((0, 1, 0)))
		b.use_deform = deform
		if parent:
			b.parent = eb[parent]
		eb[name] = b
		return b

	for name, parent, head, tail in bones:
		bone(name, head, tail, parent)
	r = RIGS[rig]
	# Hand targets on the rifle (same rest as the hands), elbow poles that turn with the chest.
	for s in ("L", "R"):
		h = [b for b in bones if b[0] == "hand_" + s][0]
		bone("hand_ik_" + s, h[2], h[3], "rifle", False)
	bone("pole_arm_R", (0.62, 0.95, 0.25), (0.62, 1.05, 0.25), "chest", False)
	bone("pole_arm_L", (-0.45, 0.85, -0.55), (-0.45, 0.95, -0.55), "chest", False)
	# Leg IK targets (ankle, foot orientation) and knee poles: free bones.
	for s, x in (("L", -0.1), ("R", 0.1)):
		bone("ik_" + s, (x, ANKLE_H, 0.01), (x, ANKLE_H, -0.15), None, False)
		bone("pole_" + s, (x, 0.5, -0.6), (x, 0.6, -0.6), None, False)
	bpy.ops.object.mode_set(mode="POSE")
	for s in ("L", "R"):
		ik = ob.pose.bones["shin_" + s].constraints.new("IK")
		ik.target = ob
		ik.subtarget = "ik_" + s
		ik.pole_target = ob
		ik.pole_subtarget = "pole_" + s
		ik.pole_angle = math.pi / 2
		ik.chain_count = 2
		cr = ob.pose.bones["foot_" + s].constraints.new("COPY_ROTATION")
		cr.target = ob
		cr.subtarget = "ik_" + s
		ia = ob.pose.bones["forearm_" + s].constraints.new("IK")
		ia.target = ob
		ia.subtarget = "hand_ik_" + s
		ia.pole_target = ob
		ia.pole_subtarget = "pole_arm_" + s
		ia.chain_count = 2
		ct = ob.pose.bones["hand_" + s].constraints.new("COPY_TRANSFORMS")
		ct.target = ob
		ct.subtarget = "hand_ik_" + s
	for pb in ob.pose.bones:
		pb.rotation_mode = "QUATERNION"
	bpy.ops.object.mode_set(mode="OBJECT")
	# Arm pole angles: the one that keeps the rest pose (elbows where the mesh has them).
	for s in ("L", "R"):
		ia = ob.pose.bones["forearm_" + s].constraints[0]
		best = None
		for k in range(-180, 180, 2):
			ia.pole_angle = math.radians(k)
			bpy.context.view_layer.update()
			e = (ob.pose.bones["forearm_" + s].head - g2b(r[s.lower() + "e"])).length
			if best is None or e < best[0]:
				best = (e, k)
		k0 = best[1]
		for k10 in range(-20, 21):
			ia.pole_angle = math.radians(k0 + k10 * 0.1)
			bpy.context.view_layer.update()
			e = (ob.pose.bones["forearm_" + s].head - g2b(r[s.lower() + "e"])).length
			if e <= best[0]:
				best = (e, k0 + k10 * 0.1)
		ia.pole_angle = math.radians(best[1])
		print("rig %s arm %s pole angle %.1f deg, rest elbow error %.2f mm" % (rig, s, best[1], best[0] * 1000))
	return ob


def load_mesh(path, rig_ob, rig):
	"""The runtime soldier mesh, skinned to the rig with the shader's rule (.blend only)."""
	with open(path) as f:
		d = json.load(f)
	v, uv, uv2, ix = d["vertex"], d["uv"], d["uv2"], d["index"]
	n = len(v) // 3
	verts = [tuple(g2b(v[3 * i:3 * i + 3])) for i in range(n)]
	faces = [(ix[i], ix[i + 2], ix[i + 1]) for i in range(0, len(ix), 3)]
	me = bpy.data.meshes.new("soldier_" + rig)
	me.from_pydata(verts, [], faces)
	me.update()
	ob = bpy.data.objects.new("soldier_" + rig, me)
	bpy.context.scene.collection.objects.link(ob)
	groups = {b: ob.vertex_groups.new(name=b) for b in BONE_NAMES}
	for i in range(n):
		a, b, wb = vertex_bones(uv[2 * i], uv[2 * i + 1], uv2[2 * i], uv2[2 * i + 1], v[3 * i + 1])
		if a == b:
			groups[a].add([i], 1.0, "REPLACE")
		else:
			groups[a].add([i], 1.0 - wb, "ADD")
			groups[b].add([i], wb, "ADD")
	mod = ob.modifiers.new("rig", "ARMATURE")
	mod.object = rig_ob
	ob.parent = rig_ob
	return ob


# ----------------------------------------------------------------------------- keying helpers
# Trunk / head rotations are authored as (fwd, out, turn) about world-aligned axes, applied in the
# order out, fwd, turn:
#   fwd  > 0: leans forward;  out > 0: tilts to the soldier's right;  turn > 0: turns to its left.


def sem_quat(fwd, out, turn):
	return Quaternion((0, 0, 1), turn) @ Quaternion((1, 0, 0), -fwd) @ Quaternion((0, 1, 0), out)


def godot_rot(pitch, yaw, roll):
	"""Rifle rotation in Godot space: pitch > 0 muzzle up, yaw > 0 muzzle to the left, roll > 0 cants
	the top to the left."""
	return Matrix.Rotation(yaw, 4, "Y") @ Matrix.Rotation(pitch, 4, "X") @ Matrix.Rotation(roll, 4, "Z")


def smooth(t):
	return t * t * (3.0 - 2.0 * t)


class Clip:
	"""One action; keys at normalized time t in [0, 1], wrapped for a seamless loop."""

	def __init__(self, rig_ob, rig, name, frames, loop=True, aim=0.0):
		self.rig = rig_ob
		self.kind = rig
		self.name = name
		self.frames = frames
		self.loop = loop
		self.aim = aim  # aim layering weight (meta texel): 1 = the renderer pitches the rifle to the target
		self.action = bpy.data.actions.new(rig + "_" + name)
		self.action.use_fake_user = True
		rig_ob.animation_data_create()
		rig_ob.animation_data.action = self.action
		for pb in rig_ob.pose.bones:
			pb.rotation_quaternion = (1, 0, 0, 0)
			pb.location = (0, 0, 0)

	def _frames_for(self, t):
		f = t * self.frames if self.loop else t * (self.frames - 1)
		if not self.loop:
			return [f]
		return [f - self.frames, f, f + self.frames]

	def rot(self, bone, keys):
		"""keys: [(t, fwd, out, turn)] (out / turn may be left out)."""
		pb = self.rig.pose.bones[bone]
		rest = pb.bone.matrix_local.to_quaternion()
		prev = None
		for k in sorted(keys, key=lambda k: k[0]):
			t, fwd = k[0], k[1]
			out = k[2] if len(k) > 2 else 0.0
			turn = k[3] if len(k) > 3 else 0.0
			q = rest.inverted() @ sem_quat(fwd, out, turn) @ rest
			if prev is not None and prev.dot(q) < 0.0:
				q.negate()
			prev = q
			pb.rotation_quaternion = q
			for f in self._frames_for(t):
				pb.keyframe_insert("rotation_quaternion", frame=f)

	def loc(self, bone, keys):
		"""keys: [(t, x, fwd, up)]: offsets in metres from the rest position (Blender axes)."""
		pb = self.rig.pose.bones[bone]
		rest = pb.bone.matrix_local.to_3x3()
		for t, x, fwd, up in sorted(keys, key=lambda k: k[0]):
			pb.location = rest.inverted() @ Vector((x, fwd, up))
			for f in self._frames_for(t):
				pb.keyframe_insert("location", frame=f)

	def rifle(self, keys):
		"""keys: [(t, (dx, dy, dz), pitch, yaw, roll)]: the rifle's pose as a Godot-space offset and a
		rotation about its shoulder pivot (SHOULDER_PIVOT, rifle-local): posed = R (p - P) + P + d."""
		pb = self.rig.pose.bones["rifle"]
		rest = pb.bone.matrix_local
		P = Vector(SHOULDER_PIVOT)
		prev = None
		for t, d, pitch, yaw, roll in sorted(keys, key=lambda k: k[0]):
			Dg = Matrix.Translation(Vector(d) + P) @ godot_rot(pitch, yaw, roll) @ Matrix.Translation(-P)
			Db = C_INV @ Dg @ C
			basis = rest.inverted() @ Db @ rest
			loc, q, _ = basis.decompose()
			if prev is not None and prev.dot(q) < 0.0:
				q.negate()
			prev = q
			pb.location = loc
			pb.rotation_quaternion = q
			for f in self._frames_for(t):
				pb.keyframe_insert("location", frame=f)
				pb.keyframe_insert("rotation_quaternion", frame=f)

	def hand(self, side, keys):
		"""Hand target keys relative to its grip on the rifle: [(t, (dx, dy, dz) Godot, (pitch, yaw, roll))]."""
		pb = self.rig.pose.bones["hand_ik_" + side]
		rest = pb.bone.matrix_local.to_3x3()
		for t, d, r in sorted(keys, key=lambda k: k[0]):
			pb.location = rest.inverted() @ (C_INV.to_3x3() @ Vector(d))
			qg = godot_rot(*r).to_quaternion()
			qb = (C_INV.to_3x3() @ qg.to_matrix() @ C.to_3x3()).to_quaternion()
			pb.rotation_quaternion = rest.to_quaternion().inverted() @ qb @ rest.to_quaternion()
			for f in self._frames_for(t):
				pb.keyframe_insert("location", frame=f)
				pb.keyframe_insert("rotation_quaternion", frame=f)

	def foot(self, side, keys):
		"""IK target keys [(t, x, fwd, up, pitch[, 'lin'])]: ankle offset from its rest spot (Blender
		axes), foot pitch (> 0 toes up). 'lin': keyed on every frame up to the next key, so a planted
		foot slides back at exactly the ground speed (no skating)."""
		pb = self.rig.pose.bones["ik_" + side]
		rest = pb.bone.matrix_local.to_3x3()
		ks = sorted(keys, key=lambda k: k[0])
		dense = []
		for i, k in enumerate(ks):
			dense.append(k[:5])
			if len(k) > 5 and k[5] == "lin":
				n = ks[(i + 1) % len(ks)]
				t0, t1 = k[0], n[0] + (1.0 if n[0] <= k[0] else 0.0)
				steps = max(int(round((t1 - t0) * self.frames)), 1)
				for j in range(1, steps):
					a = j / steps
					dense.append(tuple([t0 + (t1 - t0) * a] + [k[c] + (n[c] - k[c]) * a for c in range(1, 5)]))
		for t, x, fwd, up, pitch in dense:
			t = t % 1.0 if self.loop else t
			pb.location = rest.inverted() @ Vector((x, fwd, up))
			pb.rotation_quaternion = Quaternion((1, 0, 0), pitch)
			for f in self._frames_for(t):
				pb.keyframe_insert("location", frame=f)
				pb.keyframe_insert("rotation_quaternion", frame=f)

	def pole(self, side, x, up, fwd=0.6):
		pb = self.rig.pose.bones["pole_" + side]
		rest = pb.bone.matrix_local
		p = Vector((x, fwd, up)) - rest.translation
		pb.location = rest.to_3x3().inverted() @ p
		for f in (0, self.frames):
			pb.keyframe_insert("location", frame=f)


def gait(stride, contact, stance, lift, toe_off=-0.4, heel=0.2, x=0.0):
	"""Foot keys for one gait cycle [0, 1): planted at `contact`, sliding back at ground speed for
	`stance` of the cycle, then swinging forward with the ankle `lift` m up; heel strike, toe-off."""
	half = stride * stance * 0.5
	sw = 1.0 - stance
	c = contact
	return [
		(c, x, half, 0.0, heel * 0.4, "lin"),
		(c + stance * 0.12, x, half - 2 * half * 0.12, 0.0, 0.0, "lin"),
		(c + stance * 0.75, x, half - 2 * half * 0.75, 0.0, 0.0, "lin"),
		(c + stance, x, -half, 0.04, toe_off),
		(c + stance + sw * 0.3, x, -half * 0.45, lift, -0.3),
		(c + stance + sw * 0.6, x, half * 0.3, lift * 0.85, 0.08),
		(c + stance + sw * 0.9, x, half * 0.92, lift * 0.25, heel),
	]


# ----------------------------------------------------------------------------- poses
# Rifle carry: the low ready (muzzle ~30 degrees down, stock in the shoulder pocket, ready to come
# up), used on patrol, on the move and standing. Aim: AIM_LIFT exactly (the renderer adds the pitch).

LOW_READY = ((0.0, -0.02, -0.02), -0.55, 0.12, 0.04)  # offset, pitch, yaw (muzzle a little inboard), roll
AIM0 = (AIM_LIFT, 0.0, 0.0, 0.0)


def add(o, d):
	return (o[0] + d[0], o[1] + d[1], o[2] + d[2])


def rifle_carry(c, bob, t_off=0.0, scan=None):
	"""Rifle at the low ready, moving with the pelvis bob keys [(t, dy, dz)] (Godot metres)."""
	base, p, y, r = LOW_READY
	keys = []
	for t, dy, dz in bob:
		keys.append(((t + t_off) % 1.0 if c.loop else t, add(base, (0.0, dy, dz)), p + dy * 0.6, y, r))
	c.rifle(keys)


# Cheek weld (neck, head: fwd, out, turn): the head tilted onto the stock, the right eye on the
# optic's axis (the bake prints the eye's miss for every aim clip).
AIM_NECK = (-0.03, 0.155, -0.065)
AIM_HEAD = (-0.015, 0.07, -0.06)
KNEEL_NECK = (0.0, 0.02, -0.025)
KNEEL_HEAD = (0.0, 0.115, -0.015)


def aim_head(c, kneel=False):
	"""Cheek weld: the head tilted onto the stock, the right eye behind the optic."""
	c.rot("neck", [(0.0,) + (KNEEL_NECK if kneel else AIM_NECK)])
	c.rot("head", [(0.0,) + (KNEEL_HEAD if kneel else AIM_HEAD)])


def aim_body(c, kneel=False, breathe=1.0, keys=None):
	"""Aim trunk: squared up, leaning into the rifle; slow breathing in the chest (4 s loop)."""
	sp = 0.0 if kneel else 0.03
	c.rot("spine", [(0.0, sp, -0.03, -0.06), (0.5, sp + 0.008 * breathe, -0.03, -0.06)])
	b = 0.012 * breathe
	c.rot("chest", [(0.0, 0.02, 0.02, -0.08), (0.25, 0.02 - b, 0.02, -0.08), (0.5, 0.02 + 0.2 * b, 0.02, -0.08), (0.75, 0.02 - b, 0.02, -0.08)])


# ----------------------------------------------------------------------------- clips
PATROL_STRIDE = 1.05  # metres per gait cycle at the patrol pace (0.96 m/s): ~110 steps a minute
MOVE_STRIDE = 1.35  # at the move pace (1.6 m/s): ~140 steps a minute, knees bent (tactical glide)


def stance_feet(c, kneel=False):
	if kneel:
		# Right knee down (shin flat, toes tucked), left foot forward and planted, shin upright.
		c.foot("L", [(0.0, -0.05, 0.36, 0.0, 0.0)])
		c.foot("R", [(0.0, 0.03, -0.42, 0.02, -1.05)])
		c.pole("L", -0.15, 0.6, fwd=1.2)
		c.pole("R", 0.12, 0.2, fwd=0.6)
	else:
		# Feet a little wider than the hips, left half a foot forward, knees soft.
		c.foot("L", [(0.0, -0.04, 0.12, 0.0, 0.0)])
		c.foot("R", [(0.0, 0.05, -0.12, 0.0, 0.0)])
		c.pole("L", -0.2, 0.5)
		c.pole("R", 0.25, 0.5)


def clip_patrol(ob, rig):
	"""Patrol walk on the walkway, rifle at the low ready: measured steps, heel-toe, little bounce,
	the upper body quiet (the rifle moves with the hips), head slowly checking over the wall."""
	c = Clip(ob, rig, "patrol", 36)
	L = gait(PATROL_STRIDE, 0.0, 0.6, 0.09, x=-0.01)
	R = gait(PATROL_STRIDE, 0.5, 0.6, 0.09, x=0.01)
	c.foot("L", L)
	c.foot("R", R)
	c.pole("L", -0.12, 0.5)
	c.pole("R", 0.12, 0.5)
	# Pelvis: lowest at contact, highest over the planted foot; side to side over the stance leg.
	c.loc("pelvis", [(0.0, -0.012, 0.0, -0.062), (0.25, -0.02, 0.0, -0.04), (0.5, 0.012, 0.0, -0.062), (0.75, 0.02, 0.0, -0.04)])
	c.rot("pelvis", [(0.0, 0.03, 0.0, 0.07), (0.25, 0.03, -0.03, 0.0), (0.5, 0.03, 0.0, -0.07), (0.75, 0.03, 0.03, 0.0)])
	c.rot("spine", [(0.05, 0.05, 0.0, -0.05), (0.55, 0.05, 0.0, 0.05)])
	c.rot("chest", [(0.1, 0.04, 0.0, -0.04), (0.6, 0.04, 0.0, 0.04)])
	c.rot("neck", [(0.0, 0.02, 0.0, 0.0)])
	c.rot("head", [(0.0, 0.05, 0.0, -0.12), (0.5, 0.06, 0.0, -0.16)])
	rifle_carry(c, [(0.0, -0.018, 0.0), (0.25, -0.004, 0.0), (0.5, -0.018, 0.0), (0.75, -0.004, 0.0)])
	return c


def clip_move(ob, rig):
	"""Moving to a post (1.6 m/s): a brisk tactical walk, slight forward lean, longer steps, the rifle
	held tighter at the low ready, eyes up."""
	c = Clip(ob, rig, "move", 30)
	L = gait(MOVE_STRIDE, 0.0, 0.56, 0.11, toe_off=-0.5, heel=0.25, x=-0.01)
	R = gait(MOVE_STRIDE, 0.5, 0.56, 0.11, toe_off=-0.5, heel=0.25, x=0.01)
	c.foot("L", L)
	c.foot("R", R)
	c.pole("L", -0.12, 0.5)
	c.pole("R", 0.12, 0.5)
	c.loc("pelvis", [(0.0, -0.012, 0.0, -0.1), (0.25, -0.018, 0.0, -0.075), (0.5, 0.012, 0.0, -0.1), (0.75, 0.018, 0.0, -0.075)])
	c.rot("pelvis", [(0.0, 0.07, 0.0, 0.09), (0.25, 0.07, -0.03, 0.0), (0.5, 0.07, 0.0, -0.09), (0.75, 0.07, 0.03, 0.0)])
	c.rot("spine", [(0.05, 0.08, 0.0, -0.06), (0.55, 0.08, 0.0, 0.06)])
	c.rot("chest", [(0.1, 0.05, 0.0, -0.05), (0.6, 0.05, 0.0, 0.05)])
	c.rot("neck", [(0.0, -0.04, 0.0, 0.0)])
	c.rot("head", [(0.0, -0.06, 0.0, 0.0), (0.5, -0.05, 0.0, 0.0)])
	base, p, y, r = LOW_READY
	c.rifle([(t, add(add(base, (0.0, 0.03, -0.03)), (0.0, dy, 0.0)), p + 0.12 + dy * 0.6, y * 0.6, r)
		for t, dy in [(0.0, -0.022), (0.25, -0.006), (0.5, -0.022), (0.75, -0.006)]])
	return c


def clip_idle(ob, rig):
	"""Standing watch, rifle at the low ready: weight shifts from foot to foot, the head scans the
	treeline left, holds, right, holds, a glance down the wall; the chest follows the look a little.
	8 s loop, time driven."""
	c = Clip(ob, rig, "idle", 96)
	stance_feet(c)
	c.foot("R", [(0.0, 0.05, -0.12, 0.0, 0.0), (0.55, 0.05, -0.12, 0.0, 0.0), (0.6, 0.06, -0.11, 0.02, -0.1), (0.66, 0.07, -0.1, 0.0, 0.0),
		(0.95, 0.07, -0.1, 0.0, 0.0), (0.99, 0.05, -0.12, 0.0, 0.0)])
	# Weight over the right foot, then the left, then settling back.
	c.loc("pelvis", [(0.0, 0.025, 0.0, -0.02), (0.3, 0.025, 0.0, -0.02), (0.42, -0.02, 0.005, -0.022), (0.7, -0.022, 0.005, -0.022),
		(0.82, 0.02, 0.0, -0.02)])
	c.rot("pelvis", [(0.0, 0.02, -0.035, -0.04), (0.3, 0.02, -0.035, -0.04), (0.42, 0.02, 0.03, 0.03), (0.7, 0.02, 0.03, 0.03), (0.82, 0.02, -0.03, -0.04)])
	c.rot("spine", [(0.0, 0.03, 0.03, 0.0), (0.32, 0.03, 0.03, 0.08), (0.45, 0.035, -0.025, 0.0), (0.72, 0.035, -0.02, -0.08), (0.85, 0.03, 0.03, 0.0)])
	c.rot("chest", [(0.0, 0.02, 0.0, 0.0), (0.05, 0.02, 0.0, 0.0), (0.12, 0.025, 0.0, 0.14), (0.3, 0.02, 0.0, 0.14), (0.38, 0.02, 0.0, -0.1),
		(0.62, 0.025, 0.0, -0.12), (0.7, 0.02, 0.0, 0.0), (0.82, 0.06, 0.0, 0.02), (0.92, 0.03, 0.0, 0.0)])
	# Scan: left (turn > 0), hold, sweep right, hold, look down along the wall, back to front.
	c.rot("neck", [(0.0, 0.03, 0.0, 0.0), (0.05, 0.03, 0.0, 0.0), (0.13, 0.0, 0.0, 0.32), (0.29, 0.01, 0.0, 0.34), (0.4, 0.0, 0.0, -0.28),
		(0.6, 0.02, 0.0, -0.32), (0.68, 0.06, 0.0, 0.0), (0.78, 0.2, 0.04, -0.15), (0.86, 0.18, 0.04, -0.12), (0.95, 0.03, 0.0, 0.0)])
	c.rot("head", [(0.0, 0.0, 0.0, 0.0), (0.13, -0.02, 0.0, 0.18), (0.29, 0.0, 0.0, 0.2), (0.4, -0.02, 0.0, -0.16), (0.6, 0.0, 0.0, -0.2),
		(0.68, 0.02, 0.0, 0.0), (0.8, 0.12, 0.0, -0.1), (0.95, 0.0, 0.0, 0.0)])
	base, p, y, r = LOW_READY
	c.rifle([(0.0, base, p, y, r), (0.12, add(base, (0.02, 0.0, 0.0)), p + 0.03, y - 0.1, r), (0.3, add(base, (0.02, 0.0, 0.0)), p + 0.03, y - 0.1, r),
		(0.4, add(base, (-0.015, 0.0, 0.0)), p - 0.02, y + 0.12, r), (0.62, add(base, (-0.015, 0.0, 0.0)), p - 0.02, y + 0.12, r),
		(0.72, base, p, y, r), (0.82, add(base, (0.0, -0.01, -0.01)), p - 0.05, y, r + 0.03), (0.92, base, p, y, r)])
	return c


def clip_aim(ob, rig, kneel=False):
	"""Aim: stock in the shoulder, cheek weld, the right eye behind the optic, both elbows in; slow
	breathing in the chest and a small figure-of-eight sway of the muzzle (a few mm). 4 s loop."""
	c = Clip(ob, rig, "kneel_aim" if kneel else "aim", 60, aim=1.0)
	stance_feet(c, kneel)
	drop = kneel_drop(c, kneel)
	aim_body(c, kneel)
	aim_head(c, kneel)
	sway = [(0.0, 0.0, 0.0, 0.0), (0.125, 0.002, 0.0012, 0.0015), (0.25, 0.0, 0.0022, 0.0), (0.375, -0.002, 0.0012, -0.0015),
		(0.5, 0.0, 0.0, 0.0), (0.625, 0.0015, -0.0012, 0.001), (0.75, 0.0, -0.002, 0.0), (0.875, -0.0015, -0.0012, -0.001)]
	c.rifle([(t, add(AIM_LIFT, (0.0, dy + drop, 0.0)), pt, yw, 0.0) for t, dy, pt, yw in sway])
	return c


def kneel_drop(c, kneel):
	"""Pelvis for the stance; returns how far the rifle drops with it (Godot y)."""
	if not kneel:
		c.loc("pelvis", [(0.0, 0.0, 0.0, -0.025), (0.5, 0.0, 0.0, -0.028)])
		c.rot("pelvis", [(0.0, 0.02, 0.0, -0.05)])
		return 0.0
	c.loc("pelvis", [(0.0, 0.01, -0.06, -0.41), (0.5, 0.01, -0.06, -0.413)])
	c.rot("pelvis", [(0.0, 0.08, 0.0, -0.18)])
	return -0.40


def clip_fire(ob, rig, kneel=False, bolt=False):
	"""One shot: from the exact aim pose the recoil drives the rifle back into the shoulder and the
	muzzle up, the shoulders absorb it, the sights settle back onto the target. Sniper (bolt):
	a heavier kick, then the right hand works the bolt without the head leaving the scope."""
	name = ("kneel_" if kneel else "") + "fire"
	n = 54 if bolt else 15
	c = Clip(ob, rig, name, n, loop=False, aim=1.0)
	stance_feet(c, kneel)
	drop = kneel_drop(c, kneel)
	aim_body(c, kneel, breathe=0.0)
	s = 1.6 if bolt else 1.0
	T = (lambda x: x / 1.8) if bolt else (lambda x: x / 0.5)  # seconds -> clip time
	A = add(AIM_LIFT, (0.0, drop, 0.0))
	keys = [(0.0, A, 0.0, 0.0, 0.0),
		(T(0.04), add(A, (0.004, 0.006 * s, 0.03 * s)), 0.07 * s, -0.012, 0.01),
		(T(0.11), add(A, (0.002, 0.008 * s, 0.018 * s)), 0.05 * s, -0.008, 0.006),
		(T(0.24), add(A, (0.0, 0.002, 0.004)), 0.008 * s, -0.002, 0.0)]
	if bolt:
		keys += [(T(0.5), A, 0.0, 0.0, 0.0), (T(0.62), add(A, (0.0, -0.004, 0.0)), -0.01, 0.0, 0.05), (T(0.9), add(A, (0.0, -0.004, 0.0)), -0.01, 0.0, 0.07),
			(T(1.25), add(A, (0.0, -0.002, 0.0)), -0.005, 0.0, 0.03), (T(1.5), A, 0.0, 0.0, 0.0), (1.0, A, 0.0, 0.0, 0.0)]
		# Right hand off the grip to the bolt handle, lift, back, forward, down, back on the grip.
		g = (0.0, 0.0, 0.0)
		up = (0.035, 0.065, 0.09)
		c.hand("R", [(0.0, g, (0, 0, 0)), (T(0.45), g, (0, 0, 0)), (T(0.6), up, (0.2, 0.0, -0.5)), (T(0.7), add(up, (0.0, 0.03, 0.0)), (0.2, 0.0, -0.9)),
			(T(0.85), add(up, (0.0, 0.03, 0.1)), (0.2, 0.0, -0.9)), (T(1.0), add(up, (0.0, 0.03, 0.0)), (0.2, 0.0, -0.9)), (T(1.1), up, (0.2, 0.0, -0.5)),
			(T(1.3), g, (0, 0, 0)), (1.0, g, (0, 0, 0))])
	else:
		keys += [(T(0.36), A, 0.0, 0.0, 0.0), (1.0, A, 0.0, 0.0, 0.0)]
	c.rifle(keys)
	# Shoulders take the kick: the chest rocks back, the head rides with the stock.
	ch = [(0.0, 0.02, 0.02, -0.08), (T(0.05), 0.02 - 0.05 * s, 0.03, -0.09), (T(0.2), 0.025, 0.02, -0.08), (1.0, 0.02, 0.02, -0.08)]
	c.rot("chest", ch)
	nf, no, nt = KNEEL_NECK if kneel else AIM_NECK
	c.rot("neck", [(0.0, nf, no, nt), (T(0.05), nf - 0.05 * s, no, nt), (T(0.22), nf, no, nt), (1.0, nf, no, nt)])
	c.rot("head", [(0.0,) + (KNEEL_HEAD if kneel else AIM_HEAD)])
	return c


CLIPS = {
	"rifle": [
		("patrol", clip_patrol, {"stride_m": PATROL_STRIDE}),
		("move", clip_move, {"stride_m": MOVE_STRIDE}),
		("idle", clip_idle, {"seconds": 8.0}),
		("aim", lambda ob, r: clip_aim(ob, r), {"seconds": 4.0}),
		("fire", lambda ob, r: clip_fire(ob, r), {"seconds": 0.5}),
	],
	"sniper": [
		("patrol", clip_patrol, {"stride_m": PATROL_STRIDE}),
		("move", clip_move, {"stride_m": MOVE_STRIDE}),
		("idle", clip_idle, {"seconds": 8.0}),
		("aim", lambda ob, r: clip_aim(ob, r), {"seconds": 4.0}),
		("fire", lambda ob, r: clip_fire(ob, r, bolt=True), {"seconds": 1.8}),
		("kneel_aim", lambda ob, r: clip_aim(ob, r, kneel=True), {"seconds": 4.0}),
		("kneel_fire", lambda ob, r: clip_fire(ob, r, kneel=True, bolt=True), {"seconds": 1.8}),
	],
}

# ----------------------------------------------------------------------------- bake


def bake(ob, clip):
	"""Per frame: every deforming bone's pose delta (armature space, pose @ rest^-1) in Godot space as
	(quaternion xyzw, translation xyz), plus the meta texel. Loops get one extra row (= frame 0), so
	the shader can always blend a row with the next. Also measures IK misses and, in the aim clips,
	how far the right eye sits from the optic line."""
	sc = bpy.context.scene
	ob.animation_data.action = clip.action
	rows = []
	worst = 0.0
	eye_err = 0.0
	n = clip.frames + (1 if clip.loop else 0)
	for f in range(n):
		sc.frame_set(f if f < clip.frames or not clip.loop else 0)
		dg = bpy.context.evaluated_depsgraph_get()
		ev = ob.evaluated_get(dg)
		row = []
		for name in BONE_NAMES:
			pb = ev.pose.bones[name]
			d = C @ (pb.matrix @ pb.bone.matrix_local.inverted()) @ C_INV
			q = d.to_quaternion()
			if q.w < 0.0:
				q.negate()
			t = d.translation
			row += [q.x, q.y, q.z, q.w, t.x, t.y, t.z, 0.0]
		row += [clip.aim, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0]
		for s in ("L", "R"):
			worst = max(worst, (ev.pose.bones["shin_" + s].tail - ev.pose.bones["ik_" + s].head).length)
			worst = max(worst, (ev.pose.bones["forearm_" + s].tail - ev.pose.bones["hand_ik_" + s].head).length)
		if clip.aim > 0.5:
			# Right eye (head-local rest point) vs the optic's axis line, in Godot space.
			hb = ev.pose.bones["head"]
			eye = C @ (hb.matrix @ hb.bone.matrix_local.inverted()) @ C_INV @ Vector((0.034, 1.69, -0.075))
			rb = ev.pose.bones["rifle"]
			R = C @ (rb.matrix @ rb.bone.matrix_local.inverted()) @ C_INV
			o = R @ Vector(OPTIC[clip.kind])
			ax = (R.to_3x3() @ Vector((0, 0, -1))).normalized()
			off = (eye - o) - ax * (eye - o).dot(ax)
			if off.length > eye_err:
				eye_err = off.length
				clip.eye_off = (off.x, off.y, off.z, (eye - o).dot(ax))
		rows.append(row)
	return rows, worst, eye_err


def main():
	argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
	here = os.path.dirname(os.path.abspath(__file__))
	root = os.path.normpath(os.path.join(here, "..", ".."))
	ap = argparse.ArgumentParser()
	ap.add_argument("--out", default=os.path.join(root, "game", "assets", "anim"))
	ap.add_argument("--mesh-dir", default=here)
	ap.add_argument("--blend", default=os.path.join(here, "soldier.blend"), help="where to save the authored scene ('' = don't)")
	a = ap.parse_args(argv)

	reset_scene()
	data = []
	tables = {}
	row0 = 0
	first = None
	for rig in ("rifle", "sniper"):
		ob = build_armature(rig)
		ob.location.x = 0.0 if rig == "rifle" else 1.2
		mp = os.path.join(a.mesh_dir, "soldier_mesh_%s.json" % rig)
		if os.path.exists(mp):
			load_mesh(mp, ob, rig)
		table = {}
		for name, build, meta in CLIPS[rig]:
			clip = build(ob, rig)
			rows, worst, eye = bake(ob, clip)
			print("%-6s %-10s %3d frames  rows %3d..%3d  ik miss %.1f mm%s" % (rig, name, clip.frames, row0, row0 + len(rows) - 1, worst * 1000.0,
				"  eye-optic %.1f mm %s" % (eye * 1000.0, tuple(round(x * 1000) for x in clip.eye_off)) if clip.aim > 0.5 else ""))
			e = {"row": row0, "frames": clip.frames, "loop": clip.loop, "aim": clip.aim}
			e.update(meta)
			table[name] = e
			data += rows
			row0 += len(rows)
			if first is None:
				first = (ob, clip.action)
		tables[rig] = table
	os.makedirs(a.out, exist_ok=True)
	with open(os.path.join(a.out, "soldier_anim.bin"), "wb") as f:
		for row in data:
			f.write(struct.pack("<%df" % len(row), *row))
	meta = {
		"format": "dp-soldier-anim-1",
		"note": "Generated by tools/blender/soldier_anim.py; see docs/ARCHITECTURE.md 'Soldier animation (VAT)'.",
		"texel": "RGBA32F",
		"width": TEX_W,
		"height": row0,
		"fps": FPS,
		"bones": BONE_NAMES,
		"rifle_bone": RIFLE_BONE,
		"layout": "row = frame; texel 2b = bone b rotation quaternion (x, y, z, w), texel 2b+1 = translation (x, y, z, 0); Godot space, "
			"posed = rotate(q, rest) + t; texel 2*bones = (aim layering weight, 0, 0, 0); looping clips carry one extra row (= frame 0)",
		"rigs": tables,
	}
	with open(os.path.join(a.out, "soldier_anim.json"), "w") as f:
		json.dump(meta, f, indent=1)
		f.write("\n")
	print("wrote %s: %d x %d texels, %d bytes" % (a.out, TEX_W, row0, TEX_W * row0 * 16))
	if a.blend:
		for ob in [o for o in bpy.data.objects if o.type == "ARMATURE"]:
			kind = ob.name.rsplit("_", 1)[1]
			ob.animation_data.action = bpy.data.actions[kind + "_patrol"]
		bpy.context.scene.frame_start = 0
		bpy.context.scene.frame_end = 35
		bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(a.blend), compress=True)
		print("wrote", a.blend)


if __name__ == "__main__":
	main()
