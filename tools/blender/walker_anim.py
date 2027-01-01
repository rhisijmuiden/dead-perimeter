"""Walker animation: a 16-bone armature with hand-keyed clips in Blender, baked to a bone animation
texture (the "bone" mode of a vertex animation texture) that the walker shader samples per vertex.

Run headless with the bpy module (pip install bpy, Python 3.13) or with Blender itself:

    python tools/blender/walker_anim.py [--out game/assets/anim] [--mesh tools/blender/walker_mesh_lod0.json]
                                        [--blend tools/blender/walker.blend]
    blender -b -P tools/blender/walker_anim.py -- [same options]

Writes <out>/walker_anim.bin (RGBA32F texels, little endian, row-major), <out>/walker_anim.json
(bones, clip table) and the authored scene (rig, skinned mesh, one action per clip) as a .blend.
Layout and the skinning rule shared with the shader: docs/ARCHITECTURE.md "Walker animation (VAT)".
The mesh (dumped from the game by game/dev/dump_walker_mesh.gd) is only skinned here for the .blend
and previews; the texture holds bone poses, so the runtime lod 0 and lod 1 meshes and the per-walker
body shapes all deform with the same bake.

Coordinates: authored in Blender space, the walker faces +Y, Z up, +X is its right. Godot's walker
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

# ----------------------------------------------------------------------------- skeleton

# name, parent, head, tail (Godot rest coordinates of the walker mesh, dp_people.cpp make_walker_mesh).
# The order is the texture's bone order: keep it in sync with the shader (dp_people.cpp WALKER_MAIN_VAT).
BONES = [
	("pelvis", None, (0.0, 0.93, 0.0), (0.0, 1.0, 0.0)),
	("spine", "pelvis", (0.0, 1.0, 0.0), (0.0, 1.25, 0.0)),
	("chest", "spine", (0.0, 1.25, 0.0), (0.0, 1.5, 0.0)),
	("head", "chest", (0.0, 1.52, 0.0), (0.0, 1.8, 0.0)),
	("thigh_L", "pelvis", (-0.1, 0.95, 0.0), (-0.1, 0.5, -0.01)),
	("shin_L", "thigh_L", (-0.1, 0.5, -0.01), (-0.1, 0.08, 0.01)),
	("foot_L", "shin_L", (-0.1, 0.08, 0.01), (-0.1, 0.08, -0.15)),
	("thigh_R", "pelvis", (0.1, 0.95, 0.0), (0.1, 0.5, -0.01)),
	("shin_R", "thigh_R", (0.1, 0.5, -0.01), (0.1, 0.08, 0.01)),
	("foot_R", "shin_R", (0.1, 0.08, 0.01), (0.1, 0.08, -0.15)),
	("upperarm_L", "chest", (-0.235, 1.45, 0.0), (-0.235, 1.165, 0.0)),
	("forearm_L", "upperarm_L", (-0.235, 1.165, 0.0), (-0.235, 0.95, 0.0)),
	("hand_L", "forearm_L", (-0.235, 0.95, 0.0), (-0.235, 0.79, -0.01)),
	("upperarm_R", "chest", (0.235, 1.45, 0.0), (0.235, 1.165, 0.0)),
	("forearm_R", "upperarm_R", (0.235, 1.165, 0.0), (0.235, 0.95, 0.0)),
	("hand_R", "forearm_R", (0.235, 0.95, 0.0), (0.235, 0.79, -0.01)),
]
BONE_INDEX = {b[0]: i for i, b in enumerate(BONES)}
ANKLE_H = 0.08  # ankle height above the ground with the foot flat
FPS = 30


def g2b(p):
	"""Godot point -> Blender point."""
	return Vector((p[0], -p[2], p[1]))


# Blender -> Godot basis change: Godot (x, y, z) = (bx, bz, -by).
C = Matrix(((1, 0, 0, 0), (0, 0, 1, 0), (0, -1, 0, 0), (0, 0, 0, 1)))
C_INV = C.inverted()

# ----------------------------------------------------------------------------- skinning rule
# Bone pair (a, b) and weight of b per vertex, from the mesh channels: UV.x part (0 trunk + head,
# 1/2 legs L/R, 3/4 arms L/R), UV.y child weight over the knee / elbow / neck, UV2.x region
# (0 skin, 1 torso, 2 arm, 3 leg, 4 shoe, 5 head, 6 hair), UV2.y along the arm (0 shoulder .. 1 wrist),
# rest height. The walker shader (dp_people.cpp WALKER_MAIN_VAT) implements the same rule.


def smoothstep(e0, e1, x):
	t = min(max((x - e0) / (e1 - e0), 0.0), 1.0)
	return t * t * (3.0 - 2.0 * t)


def vertex_bones(part, w, region, along, y):
	if part < 0.5:
		if abs(region - 1.0) < 0.5:  # torso: pelvis -> spine -> chest by height
			if y < 1.15:
				return "pelvis", "spine", min(max((y - 0.95) / 0.2, 0.0), 1.0)
			return "spine", "chest", min(max((y - 1.15) / 0.23, 0.0), 1.0)
		return "chest", "head", min(max(w / 0.7, 0.0), 1.0)  # neck, head, face, hair
	if part < 2.5:
		s = "L" if part < 1.5 else "R"
		if 3.5 < region < 4.5:
			return "foot_" + s, "foot_" + s, 0.0
		return "thigh_" + s, "shin_" + s, w
	s = "L" if part < 3.5 else "R"
	if region < 0.5:
		return "hand_" + s, "hand_" + s, 0.0
	if w > 0.0:
		return "upperarm_" + s, "forearm_" + s, w
	# The top of the upper arm follows the chest partly: the arm root stays in the shoulder.
	return "chest", "upperarm_" + s, 0.35 + 0.65 * smoothstep(0.0, 0.28, along)


# ----------------------------------------------------------------------------- scene


def reset_scene():
	bpy.ops.wm.read_factory_settings(use_empty=True)
	sc = bpy.context.scene
	sc.render.fps = FPS
	return sc


def build_armature():
	arm = bpy.data.armatures.new("walker_rig")
	ob = bpy.data.objects.new("walker_rig", arm)
	bpy.context.scene.collection.objects.link(ob)
	bpy.context.view_layer.objects.active = ob
	ob.select_set(True)
	bpy.ops.object.mode_set(mode="EDIT")
	eb = {}
	for name, parent, head, tail in BONES:
		b = arm.edit_bones.new(name)
		b.head = g2b(head)
		b.tail = g2b(tail)
		d = (b.tail - b.head).normalized()
		# Roll: local Z towards the front (+Y) for vertical bones, up (+Z) for the feet.
		b.align_roll(Vector((0, 0, 1)) if abs(d.z) < 0.5 else Vector((0, 1, 0)))
		b.use_deform = True
		if parent:
			b.parent = eb[parent]
		eb[name] = b
	# IK targets (ankle position, foot orientation) and knee poles: free bones, not deforming.
	for s, x in (("L", -0.1), ("R", 0.1)):
		t = arm.edit_bones.new("ik_" + s)
		t.head = g2b((x, ANKLE_H, 0.01))
		t.tail = g2b((x, ANKLE_H, -0.15))
		t.align_roll(Vector((0, 0, 1)))
		t.use_deform = False
		p = arm.edit_bones.new("pole_" + s)
		p.head = g2b((x, 0.5, -0.6))
		p.tail = g2b((x, 0.6, -0.6))
		p.use_deform = False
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
	for pb in ob.pose.bones:
		pb.rotation_mode = "QUATERNION"
	bpy.ops.object.mode_set(mode="OBJECT")
	return ob


def load_mesh(path, rig):
	"""The runtime walker mesh, skinned to the rig with the shader's rule (preview / .blend only)."""
	with open(path) as f:
		d = json.load(f)
	v, uv, uv2, ix = d["vertex"], d["uv"], d["uv2"], d["index"]
	n = len(v) // 3
	verts = [tuple(g2b(v[3 * i:3 * i + 3])) for i in range(n)]
	# Godot front faces are clockwise: flip the winding for Blender.
	faces = [(ix[i], ix[i + 2], ix[i + 1]) for i in range(0, len(ix), 3)]
	me = bpy.data.meshes.new("walker")
	me.from_pydata(verts, [], faces)
	me.update()
	ob = bpy.data.objects.new("walker", me)
	bpy.context.scene.collection.objects.link(ob)
	groups = {b[0]: ob.vertex_groups.new(name=b[0]) for b in BONES}
	for i in range(n):
		a, b, wb = vertex_bones(uv[2 * i], uv[2 * i + 1], uv2[2 * i], uv2[2 * i + 1], v[3 * i + 1])
		if a == b:
			groups[a].add([i], 1.0, "REPLACE")
		else:
			groups[a].add([i], 1.0 - wb, "ADD")
			groups[b].add([i], wb, "ADD")
	mod = ob.modifiers.new("rig", "ARMATURE")
	mod.object = rig
	ob.parent = rig
	return ob


# ----------------------------------------------------------------------------- keying helpers
# Rotations are authored as (fwd, out, turn) in the parent's frame, about world-aligned axes:
#   fwd  > 0: the bone's tip swings forward (limbs), leans forward (spine, head);
#   out  > 0: the tip moves away from the body's midline (limbs), to the walker's right (trunk, head);
#   turn > 0: the bone turns to the walker's left about the up axis.
# Applied in the order out, fwd, turn.


def sem_quat(bone_name, fwd, out, turn):
	b = BONES[BONE_INDEX[bone_name]]
	head, tail = g2b(b[2]), g2b(b[3])
	down = (tail - head).z < 0.0
	side = -1.0 if bone_name.endswith("_L") else (1.0 if bone_name.endswith("_R") else 0.0)
	# About +X: a down-pointing tip swings forward, an up-pointing one backward.
	q_fwd = Quaternion((1, 0, 0), fwd if down else -fwd)
	if side != 0.0:
		# About +Y (forward): a down-pointing tip moves to -X, an up-pointing one to +X.
		q_out = Quaternion((0, 1, 0), -side * out if down else side * out)
	else:
		q_out = Quaternion((0, 1, 0), out)
	q_turn = Quaternion((0, 0, 1), turn)
	return q_turn @ q_fwd @ q_out


class Clip:
	"""One action; keys are given at normalized time t in [0, 1) and wrapped for a seamless loop."""

	def __init__(self, rig, name, frames, loop=True):
		self.rig = rig
		self.name = name
		self.frames = frames
		self.loop = loop
		self.action = bpy.data.actions.new(name)
		self.action.use_fake_user = True
		rig.animation_data_create()
		rig.animation_data.action = self.action
		for pb in rig.pose.bones:
			pb.rotation_quaternion = (1, 0, 0, 0)
			pb.location = (0, 0, 0)

	def _frames_for(self, t):
		f = t * self.frames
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
			q = rest.inverted() @ sem_quat(bone, fwd, out, turn) @ rest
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

	def foot(self, side, keys):
		"""IK target keys [(t, x, fwd, up, pitch)]: ankle offset from its rest spot, foot pitch
		(> 0 toes up). Keys with 'lin' in a 6th field are followed by a key on every frame up to the
		next key, so a planted foot slides back at exactly the ground speed (no skating)."""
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


def gait(stride, contact, stance, lift, toe_off=-0.45, heel=0.18, x=0.0, scuff=False, drag_pitch=-0.5):
	"""Foot keys for one gait cycle [0, 1): the ankle is planted at `contact` and slides back at
	ground speed for `stance` of the cycle (stride metres per cycle), then swings forward with the
	ankle `lift` m up. scuff: the foot drags (toe down, barely lifted, turned out)."""
	half = stride * stance * 0.5
	sw = 1.0 - stance
	c = contact
	keys = [
		(c, x, half, 0.0, 0.0, "lin"),
		(c + stance * 0.72, x, half - 2 * half * 0.72, 0.0, 0.0, "lin"),
	]
	if scuff:
		keys += [
			(c + stance, x, -half, 0.02, drag_pitch * 0.6),
			(c + stance + sw * 0.35, x * 1.3, -half * 0.45, 0.035, drag_pitch),
			(c + stance + sw * 0.75, x * 1.2, half * 0.55, 0.03, drag_pitch * 0.7),
			(c + stance + sw * 0.93, x, half * 0.95, 0.01, -0.05),
		]
	else:
		keys += [
			(c + stance, x, -half, 0.05, toe_off),  # toe-off: heel up, toes still on the ground
			(c + stance + sw * 0.3, x, -half * 0.5, lift * 0.8, -0.35),
			(c + stance + sw * 0.55, x, half * 0.15, lift, 0.05),
			(c + stance + sw * 0.85, x, half * 0.9, lift * 0.35, heel),  # heel first
		]
	return keys


def cycles(keys, n):
	"""Repeat keys authored for one cycle [0, 1) over n cycles of a clip, in clip time."""
	return [tuple([(k[0] % 1.0 + i) / n] + list(k[1:])) for i in range(n) for k in keys]


def squash(keys, n, i):
	"""Keys of one cycle placed into cycle i of n."""
	return [tuple([(k[0] % 1.0 + i) / n] + list(k[1:])) for k in keys]


# ----------------------------------------------------------------------------- clips
# Walk / jog clips: two gait cycles per loop (the second holds the stumble / stagger), stride in
# metres per gait cycle; the renderer advances the gait phase by distance / stride, so a planted
# foot stays put on the ground. Walk variants share the walk stride.

WALK_STRIDE = 1.15
JOG_STRIDE = 1.9


def clip_walk_a(rig):
	"""Shamble: the left leg steps, the right one drags (toe scraping, knee turned out); left arm
	half raised and heavy, right arm limp; head lolls right; a stumble on the drag leg in cycle two.
	Mirrored per walker in the shader."""
	c = Clip(rig, "walk_a", 64)
	L = gait(WALK_STRIDE, 0.0, 0.64, 0.13, x=-0.005)
	R = gait(WALK_STRIDE, 0.55, 0.45, 0.04, x=0.03, scuff=True)
	# Cycle 2: the drag foot catches and lands wider.
	R2 = gait(WALK_STRIDE, 0.55, 0.45, 0.06, x=0.05, scuff=True, drag_pitch=-0.75)
	c.foot("L", squash(L, 2, 0) + squash(L, 2, 1))
	c.foot("R", squash(R, 2, 0) + squash(R2, 2, 1))
	c.pole("L", -0.12, 0.5)
	c.pole("R", 0.3, 0.5, fwd=0.45)
	# Pelvis: up over the stepping leg, drops hard onto the weak one, rolls / yaws with it.
	P = [(0.0, 0.0, 0.0, -0.075), (0.25, -0.03, 0.0, -0.035), (0.5, -0.01, 0.0, -0.07),
		(0.72, 0.035, 0.0, -0.105), (0.9, 0.01, 0.0, -0.08)]
	P2 = [(0.0, 0.0, 0.0, -0.075), (0.25, -0.03, 0.0, -0.035), (0.5, -0.0, 0.0, -0.075),
		(0.7, 0.055, 0.03, -0.14), (0.8, 0.045, 0.02, -0.12), (0.92, 0.015, 0.0, -0.085)]
	c.loc("pelvis", squash(P, 2, 0) + squash(P2, 2, 1))
	c.rot("pelvis", squash([(0.0, 0.05, 0.02, 0.06), (0.3, 0.06, -0.05, 0.02), (0.72, 0.05, 0.1, -0.08), (0.9, 0.05, 0.05, -0.02)], 2, 0)
		+ squash([(0.0, 0.05, 0.02, 0.06), (0.3, 0.06, -0.05, 0.02), (0.72, 0.1, 0.15, -0.1), (0.85, 0.08, 0.1, -0.06)], 2, 1))
	# Spine / chest: hunched, counter-rolling late (overlap), the stumble throws the chest forward.
	c.rot("spine", squash([(0.05, 0.16, -0.02, -0.04), (0.35, 0.14, 0.03, 0.0), (0.8, 0.18, -0.06, 0.05)], 2, 0)
		+ squash([(0.05, 0.16, -0.02, -0.04), (0.35, 0.14, 0.03, 0.0), (0.78, 0.3, -0.08, 0.07), (0.95, 0.22, -0.04, 0.03)], 2, 1))
	c.rot("chest", squash([(0.12, 0.2, 0.05, -0.06), (0.45, 0.18, 0.0, 0.0), (0.88, 0.22, -0.09, 0.08)], 2, 0)
		+ squash([(0.12, 0.2, 0.05, -0.06), (0.45, 0.18, 0.0, 0.0), (0.85, 0.36, -0.12, 0.1), (0.98, 0.28, -0.05, 0.05)], 2, 1))
	# Head: hangs forward and to the right, bobs a beat behind the body, whips on the stumble.
	c.rot("head", squash([(0.2, 0.28, 0.3, 0.12), (0.5, 0.22, 0.24, 0.16), (0.95, 0.34, 0.36, 0.08)], 2, 0)
		+ squash([(0.2, 0.28, 0.3, 0.12), (0.5, 0.22, 0.24, 0.16), (0.9, 0.5, 0.42, 0.02)], 2, 1))
	# Left arm: half raised, heavy, bobbing behind the steps; elbow loose.
	c.rot("upperarm_L", squash([(0.0, 1.02, 0.12, -0.1), (0.35, 0.9, 0.1, -0.05), (0.62, 0.98, 0.14, -0.12), (0.88, 0.88, 0.1, -0.06)], 2, 0)
		+ squash([(0.0, 1.02, 0.12, -0.1), (0.35, 0.9, 0.1, -0.05), (0.8, 1.2, 0.2, -0.16), (0.97, 1.0, 0.14, -0.1)], 2, 1))
	c.rot("forearm_L", squash([(0.1, 0.5), (0.45, 0.62), (0.75, 0.45)], 2, 0) + squash([(0.1, 0.5), (0.45, 0.62), (0.88, 0.25)], 2, 1))
	c.rot("hand_L", squash([(0.2, -0.55, 0.05), (0.6, -0.4, 0.0)], 2, 0) + squash([(0.2, -0.55, 0.05), (0.92, -0.2, 0.1)], 2, 1))
	# Right arm: limp, swinging late as a pendulum, a little away from the hip.
	c.rot("upperarm_R", squash([(0.15, -0.12, 0.1, 0.05), (0.6, 0.16, 0.08, 0.0)], 2, 0)
		+ squash([(0.15, -0.12, 0.1, 0.05), (0.62, 0.1, 0.12, 0.0), (0.88, 0.4, 0.2, 0.0)], 2, 1))
	c.rot("forearm_R", squash([(0.25, 0.1), (0.7, 0.28)], 2, 0) + squash([(0.25, 0.1), (0.75, 0.25), (0.95, 0.45)], 2, 1))
	c.rot("hand_R", squash([(0.3, -0.15), (0.75, 0.12)], 2, 0) + squash([(0.3, -0.15), (0.75, 0.15)], 2, 1))
	return c


def clip_walk_b(rig):
	"""Reacher: both arms up at uneven heights, hands drooping, knees bent low, chest forward,
	head craned up at its prey; a short misstep (cross-over) in cycle two."""
	c = Clip(rig, "walk_b", 64)
	L = gait(WALK_STRIDE, 0.0, 0.6, 0.11, x=0.0)
	R = gait(WALK_STRIDE, 0.47, 0.6, 0.09, x=0.0, toe_off=-0.3)
	R2 = gait(WALK_STRIDE, 0.5, 0.58, 0.07, x=-0.045, toe_off=-0.25)  # crosses in, lands late
	c.foot("L", squash(L, 2, 0) + squash(L, 2, 1))
	c.foot("R", squash(R, 2, 0) + squash(R2, 2, 1))
	c.pole("L", -0.2, 0.5)
	c.pole("R", 0.05, 0.5)
	P = [(0.0, 0.0, 0.0, -0.1), (0.24, -0.025, 0.0, -0.06), (0.47, 0.0, 0.0, -0.1), (0.72, 0.025, 0.0, -0.07)]
	P2 = [(0.0, 0.0, 0.0, -0.1), (0.24, -0.025, 0.0, -0.06), (0.55, -0.02, 0.02, -0.125), (0.75, 0.04, 0.0, -0.085)]
	c.loc("pelvis", squash(P, 2, 0) + squash(P2, 2, 1))
	c.rot("pelvis", squash([(0.0, 0.1, -0.03, 0.08), (0.25, 0.1, 0.04, 0.0), (0.47, 0.1, 0.03, -0.08), (0.75, 0.1, -0.04, 0.0)], 2, 0)
		+ squash([(0.0, 0.1, -0.03, 0.08), (0.25, 0.1, 0.04, 0.0), (0.55, 0.12, -0.08, -0.04), (0.78, 0.1, -0.02, 0.0)], 2, 1))
	c.rot("spine", squash([(0.06, 0.2, 0.03, -0.06), (0.53, 0.22, -0.03, 0.06)], 2, 0)
		+ squash([(0.06, 0.2, 0.03, -0.06), (0.62, 0.26, 0.08, 0.02)], 2, 1))
	c.rot("chest", squash([(0.1, 0.18, 0.04, -0.08), (0.58, 0.2, -0.04, 0.08)], 2, 0)
		+ squash([(0.1, 0.18, 0.04, -0.08), (0.68, 0.24, 0.1, 0.04)], 2, 1))
	# Head craned forward-up (neck out, face up), rolling a beat late.
	c.rot("head", squash([(0.2, -0.12, -0.14, -0.08), (0.45, -0.05, -0.08, 0.02), (0.7, -0.14, -0.1, 0.1)], 2, 0)
		+ squash([(0.2, -0.12, -0.14, -0.08), (0.45, -0.05, -0.08, 0.02), (0.75, 0.05, 0.05, 0.14), (0.92, -0.08, -0.06, 0.02)], 2, 1))
	# Arms reaching, the left higher; each bobs with the steps, out of sync with the other.
	c.rot("upperarm_L", squash([(0.05, 1.3, 0.1, -0.05), (0.3, 1.18, 0.08, 0.0), (0.55, 1.34, 0.12, -0.06), (0.8, 1.2, 0.08, 0.0)], 2, 0)
		+ squash([(0.05, 1.3, 0.1, -0.05), (0.3, 1.18, 0.08, 0.0), (0.62, 1.1, 0.2, -0.02), (0.85, 1.25, 0.1, 0.0)], 2, 1))
	c.rot("forearm_L", squash([(0.15, 0.2), (0.42, 0.32), (0.7, 0.18), (0.9, 0.3)], 2, 0) + squash([(0.15, 0.2), (0.5, 0.35), (0.8, 0.25)], 2, 1))
	c.rot("hand_L", squash([(0.2, -0.7, 0.1), (0.55, -0.55, 0.0)], 2, 0) + squash([(0.2, -0.7, 0.1), (0.7, -0.85, 0.15)], 2, 1))
	c.rot("upperarm_R", squash([(0.2, 0.98, 0.14, 0.04), (0.45, 1.08, 0.12, 0.0), (0.7, 0.92, 0.16, 0.05), (0.95, 1.05, 0.12, 0.0)], 2, 0)
		+ squash([(0.2, 0.98, 0.14, 0.04), (0.45, 1.08, 0.12, 0.0), (0.72, 0.82, 0.28, 0.06), (0.95, 1.0, 0.14, 0.0)], 2, 1))
	c.rot("forearm_R", squash([(0.25, 0.45), (0.5, 0.35), (0.78, 0.5)], 2, 0) + squash([(0.25, 0.45), (0.6, 0.3), (0.85, 0.55)], 2, 1))
	c.rot("hand_R", squash([(0.3, -0.5, 0.0), (0.7, -0.65, -0.05)], 2, 0) + squash([(0.3, -0.5, 0.0), (0.8, -0.4, 0.05)], 2, 1))
	return c


def clip_jog(rig):
	"""Lurching run: pitched forward, flight phase, arms flailing out of step, head bouncing late;
	a stagger (wide landing) in cycle two."""
	c = Clip(rig, "jog", 44)
	L = gait(JOG_STRIDE, 0.0, 0.4, 0.3, toe_off=-0.6, heel=0.1)
	R = gait(JOG_STRIDE, 0.5, 0.4, 0.26, toe_off=-0.5, heel=0.05, x=0.01)
	R2 = gait(JOG_STRIDE, 0.52, 0.38, 0.22, toe_off=-0.45, heel=0.0, x=0.06)
	c.foot("L", squash(L, 2, 0) + squash(L, 2, 1))
	c.foot("R", squash(R, 2, 0) + squash(R2, 2, 1))
	c.pole("L", -0.15, 0.5)
	c.pole("R", 0.2, 0.5)
	P = [(0.02, 0.0, 0.0, -0.13), (0.22, -0.03, 0.0, -0.06), (0.52, 0.0, 0.0, -0.13), (0.72, 0.03, 0.0, -0.06)]
	P2 = [(0.02, 0.0, 0.0, -0.13), (0.22, -0.03, 0.0, -0.06), (0.55, 0.03, 0.0, -0.15), (0.74, 0.045, 0.0, -0.08)]
	c.loc("pelvis", squash(P, 2, 0) + squash(P2, 2, 1))
	c.rot("pelvis", squash([(0.0, 0.18, -0.04, 0.12), (0.5, 0.18, 0.04, -0.12)], 2, 0)
		+ squash([(0.0, 0.18, -0.04, 0.12), (0.55, 0.2, 0.08, -0.1)], 2, 1))
	c.rot("spine", squash([(0.08, 0.28, 0.03, -0.1), (0.58, 0.3, -0.03, 0.1)], 2, 0)
		+ squash([(0.08, 0.28, 0.03, -0.1), (0.62, 0.34, -0.08, 0.08)], 2, 1))
	c.rot("chest", squash([(0.14, 0.2, 0.04, -0.12), (0.64, 0.22, -0.04, 0.12)], 2, 0)
		+ squash([(0.14, 0.2, 0.04, -0.12), (0.68, 0.26, -0.1, 0.1)], 2, 1))
	c.rot("head", squash([(0.1, -0.2, 0.08, 0.05), (0.3, -0.05, 0.02, -0.02), (0.6, -0.18, -0.06, -0.06), (0.8, -0.04, 0.0, 0.03)], 2, 0)
		+ squash([(0.1, -0.2, 0.08, 0.05), (0.3, -0.05, 0.02, -0.02), (0.65, 0.05, -0.15, -0.08), (0.85, -0.1, 0.0, 0.03)], 2, 1))
	# Arms up and forward, grabbing ahead: big, uneven, the right one a beat behind.
	c.rot("upperarm_L", squash([(0.0, 0.7, 0.2), (0.28, 1.45, 0.12), (0.55, 0.85, 0.22), (0.8, 1.3, 0.1)], 2, 0)
		+ squash([(0.0, 0.7, 0.2), (0.28, 1.45, 0.12), (0.6, 0.6, 0.35), (0.85, 1.2, 0.12)], 2, 1))
	c.rot("forearm_L", squash([(0.1, 0.9), (0.38, 0.35), (0.65, 0.8), (0.9, 0.4)], 2, 0) + squash([(0.1, 0.9), (0.38, 0.35), (0.7, 0.95), (0.92, 0.4)], 2, 1))
	c.rot("hand_L", cycles([(0.2, -0.4), (0.6, -0.15)], 2))
	c.rot("upperarm_R", squash([(0.15, 1.25, 0.14), (0.42, 0.55, 0.25), (0.68, 1.35, 0.12), (0.92, 0.7, 0.22)], 2, 0)
		+ squash([(0.15, 1.25, 0.14), (0.42, 0.55, 0.25), (0.72, 1.55, 0.16), (0.95, 0.8, 0.2)], 2, 1))
	c.rot("forearm_R", squash([(0.25, 0.4), (0.52, 1.0), (0.78, 0.35)], 2, 0) + squash([(0.25, 0.4), (0.52, 1.0), (0.82, 0.3)], 2, 1))
	c.rot("hand_R", cycles([(0.35, -0.2), (0.75, -0.45)], 2))
	return c


def clip_attack(rig):
	"""Clawing at a wall / person and biting: staggered stance, lunges; left claw, right claw, both
	hands grab and pull in, a head-first bite, recoil. 1.6 s loop, time driven."""
	c = Clip(rig, "attack", 48)
	c.foot("L", [(0.0, -0.03, 0.22, 0.0, 0.0), (0.5, -0.03, 0.22, 0.0, 0.0)])
	c.foot("R", [(0.0, 0.05, -0.2, 0.0, 0.0), (0.55, 0.05, -0.2, 0.012, -0.15), (0.75, 0.05, -0.2, 0.0, 0.0)])
	c.pole("L", -0.1, 0.5)
	c.pole("R", 0.2, 0.5)
	c.loc("pelvis", [(0.0, 0.0, 0.0, -0.09), (0.15, -0.02, 0.06, -0.1), (0.35, 0.02, 0.07, -0.1), (0.55, 0.0, 0.02, -0.075),
		(0.72, 0.0, 0.1, -0.12), (0.85, 0.01, -0.02, -0.08)])
	# Upright while clawing up the wall, pitched into the bite.
	c.rot("pelvis", [(0.0, 0.08, 0.0, 0.0), (0.15, 0.1, -0.04, -0.12), (0.35, 0.1, 0.05, 0.12), (0.55, 0.06, 0.0, 0.0),
		(0.72, 0.3, 0.0, 0.03), (0.85, 0.1, 0.0, 0.0)])
	c.rot("spine", [(0.03, 0.05, 0.0, 0.0), (0.18, 0.08, -0.06, -0.15), (0.38, 0.08, 0.06, 0.16), (0.58, 0.02, 0.0, 0.0),
		(0.75, 0.3, 0.0, -0.04), (0.9, 0.05, 0.0, 0.0)])
	c.rot("chest", [(0.06, 0.0, 0.0, 0.0), (0.21, 0.05, -0.08, -0.2), (0.41, 0.05, 0.08, 0.2), (0.6, -0.05, 0.0, 0.0),
		(0.77, 0.32, 0.03, 0.0), (0.92, 0.0, 0.0, 0.0)])
	# Head: tracks the target, then the bite: drops back, snaps forward, shakes.
	c.rot("head", [(0.0, -0.2, 0.05, 0.0), (0.25, -0.15, 0.12, 0.1), (0.45, -0.18, -0.1, -0.1), (0.62, -0.42, 0.0, 0.0),
		(0.76, 0.3, 0.1, -0.05), (0.81, 0.25, -0.12, 0.08), (0.87, 0.3, 0.1, -0.04), (0.96, -0.1, 0.0, 0.0)])
	# Left claw swipe (raise high, rake down), then the grab.
	c.rot("upperarm_L", [(0.0, 1.35, 0.15), (0.1, 2.7, 0.3, -0.1), (0.22, 1.15, 0.05, 0.1), (0.35, 1.55, 0.2),
		(0.55, 1.75, 0.2, -0.05), (0.66, 1.25, 0.05, 0.05), (0.8, 1.45, 0.1), (0.92, 1.35, 0.15)])
	c.rot("forearm_L", [(0.0, 0.4), (0.1, 0.25), (0.22, 0.85), (0.35, 0.55), (0.55, 0.3), (0.66, 1.1), (0.8, 0.8), (0.95, 0.5)])
	c.rot("hand_L", [(0.05, -0.2), (0.14, 0.35), (0.24, -0.7), (0.55, 0.2), (0.68, -0.6), (0.9, -0.3)])
	# Right claw a beat later, lower and wider.
	c.rot("upperarm_R", [(0.08, 1.25, 0.25), (0.3, 2.55, 0.35, 0.1), (0.42, 1.0, 0.1, -0.1), (0.55, 1.7, 0.18, 0.05),
		(0.67, 1.2, 0.05), (0.8, 1.35, 0.1), (0.95, 1.3, 0.2)])
	c.rot("forearm_R", [(0.08, 0.5), (0.3, 0.3), (0.42, 0.95), (0.55, 0.35), (0.67, 1.05), (0.82, 0.7), (0.98, 0.5)])
	c.rot("hand_R", [(0.15, -0.3), (0.33, 0.3), (0.45, -0.75), (0.58, 0.15), (0.7, -0.55), (0.92, -0.25)])
	return c


def clip_idle(rig):
	"""Swaying on the spot: weight rolls from foot to foot, head lolls, a twitch, arms hang and
	swing a little behind the body. 3.2 s loop, time driven."""
	c = Clip(rig, "idle", 48)
	c.foot("L", [(0.0, -0.02, 0.05, 0.0, 0.0), (0.5, -0.02, 0.05, 0.0, 0.0)])
	c.foot("R", [(0.0, 0.04, -0.06, 0.0, 0.0), (0.62, 0.04, -0.06, 0.01, -0.12), (0.8, 0.04, -0.06, 0.0, 0.0)])
	c.pole("L", -0.15, 0.5)
	c.pole("R", 0.2, 0.5)
	c.loc("pelvis", [(0.0, -0.035, 0.0, -0.04), (0.3, 0.0, 0.01, -0.03), (0.55, 0.04, 0.0, -0.05), (0.8, 0.005, -0.01, -0.035)])
	c.rot("pelvis", [(0.0, 0.05, 0.06, 0.03), (0.55, 0.05, -0.07, -0.04)])
	c.rot("spine", [(0.08, 0.14, -0.05, -0.02), (0.62, 0.16, 0.06, 0.03)])
	c.rot("chest", [(0.15, 0.2, -0.06, -0.03), (0.68, 0.22, 0.08, 0.04)])
	c.rot("head", [(0.0, 0.3, 0.28, 0.1), (0.3, 0.36, 0.34, 0.14), (0.58, 0.22, 0.2, 0.06), (0.62, 0.1, -0.1, -0.2),
		(0.66, 0.3, 0.3, 0.05), (0.85, 0.34, 0.3, 0.1)])
	c.rot("upperarm_L", [(0.1, 0.05, 0.1), (0.6, -0.05, 0.05)])
	c.rot("forearm_L", [(0.2, 0.2), (0.7, 0.3)])
	c.rot("hand_L", [(0.0, -0.1), (0.5, 0.1)])
	c.rot("upperarm_R", [(0.2, 0.15, 0.06), (0.7, 0.0, 0.12), (0.88, 0.25, 0.1)])
	c.rot("forearm_R", [(0.3, 0.35), (0.8, 0.2), (0.9, 0.6)])
	c.rot("hand_R", [(0.35, -0.2), (0.88, 0.3), (0.95, -0.3)])
	return c


# clip name, builder, timing metadata for the renderer / shader
CLIPS = [
	("walk_a", clip_walk_a, {"cycles": 2, "stride_m": WALK_STRIDE}),
	("walk_b", clip_walk_b, {"cycles": 2, "stride_m": WALK_STRIDE}),
	("jog", clip_jog, {"cycles": 2, "stride_m": JOG_STRIDE}),
	("attack", clip_attack, {"seconds": 1.6}),
	("idle", clip_idle, {"seconds": 3.2}),
]

# ----------------------------------------------------------------------------- bake


def bake(rig, clip):
	"""Per frame and deforming bone: the pose delta (armature space, pose @ rest^-1) in Godot space
	as (quaternion xyzw, translation xyz). Also measures how far the IK feet miss their targets."""
	sc = bpy.context.scene
	rig.animation_data.action = clip.action
	rows = []
	worst = 0.0
	for f in range(clip.frames):
		sc.frame_set(f)
		dg = bpy.context.evaluated_depsgraph_get()
		ev = rig.evaluated_get(dg)
		row = []
		for name, *_ in BONES:
			pb = ev.pose.bones[name]
			d = C @ (pb.matrix @ pb.bone.matrix_local.inverted()) @ C_INV
			q = d.to_quaternion()
			if q.w < 0.0:
				q.negate()
			t = d.translation
			row += [q.x, q.y, q.z, q.w, t.x, t.y, t.z, 0.0]
		for s in ("L", "R"):
			tip = ev.pose.bones["shin_" + s].tail
			tgt = ev.pose.bones["ik_" + s].head
			worst = max(worst, (tip - tgt).length)
		rows.append(row)
	return rows, worst


def main():
	argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
	here = os.path.dirname(os.path.abspath(__file__))
	root = os.path.normpath(os.path.join(here, "..", ".."))
	ap = argparse.ArgumentParser()
	ap.add_argument("--out", default=os.path.join(root, "game", "assets", "anim"))
	ap.add_argument("--mesh", default=os.path.join(here, "walker_mesh_lod0.json"))
	ap.add_argument("--blend", default=os.path.join(here, "walker.blend"), help="where to save the authored scene ('' = don't)")
	a = ap.parse_args(argv)

	reset_scene()
	rig = build_armature()
	if a.mesh and os.path.exists(a.mesh):
		load_mesh(a.mesh, rig)
	data = []
	table = {}
	row0 = 0
	for name, build, meta in CLIPS:
		clip = build(rig)
		rows, worst = bake(rig, clip)
		print("clip %-7s %3d frames  rows %3d..%3d  ik miss %.1f mm" % (name, clip.frames, row0, row0 + clip.frames - 1, worst * 1000.0))
		e = {"row": row0, "frames": clip.frames, "loop": clip.loop}
		e.update(meta)
		table[name] = e
		data += rows
		row0 += clip.frames
	width = len(BONES) * 2
	os.makedirs(a.out, exist_ok=True)
	with open(os.path.join(a.out, "walker_anim.bin"), "wb") as f:
		for row in data:
			f.write(struct.pack("<%df" % len(row), *row))
	meta = {
		"format": "dp-walker-anim-1",
		"note": "Generated by tools/blender/walker_anim.py; see docs/ARCHITECTURE.md 'Walker animation (VAT)'.",
		"texel": "RGBA32F",
		"width": width,
		"height": row0,
		"fps": FPS,
		"bones": [b[0] for b in BONES],
		"layout": "row = frame; texel 2b = bone b rotation quaternion (x, y, z, w), texel 2b+1 = translation (x, y, z, 0); Godot space, posed = rotate(q, rest) + t",
		"clips": table,
	}
	with open(os.path.join(a.out, "walker_anim.json"), "w") as f:
		json.dump(meta, f, indent=1)
		f.write("\n")
	print("wrote %s: %d x %d texels, %d bytes" % (a.out, width, row0, width * row0 * 16))
	if a.blend:
		rig.animation_data.action = bpy.data.actions["walk_a"]
		bpy.context.scene.frame_start = 0
		bpy.context.scene.frame_end = 63
		bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(a.blend), compress=True)
		print("wrote", a.blend)


if __name__ == "__main__":
	main()
