"""Survivor and body animation: hand-keyed clips on the walker's 16-bone armature (the survivors and
the bodies on the ground use the same human base mesh as the dead), baked to two bone animation
textures with the walker pipeline (walker_anim.py: rig, keying helpers, Godot-space bake).

Run headless with the bpy module (pip install bpy, Python 3.13) or with Blender itself:

    python tools/blender/survivor_anim.py [--out game/assets/anim] [--mesh tools/blender/walker_mesh_lod0.json]
                                          [--blend tools/blender/survivor.blend]
    blender -b -P tools/blender/survivor_anim.py -- [same options]

Writes <out>/survivor_anim.bin + .json (living survivors: walk, hurry, idle and three work clips),
<out>/body_anim.bin + .json (a killed walker falling: five one-shot falls that end in the lying pose)
and the authored scene (rig, skinned mesh, one action per clip) as a .blend.

Texture layout as the soldiers' (docs/ARCHITECTURE.md "Survivor and body animation (VAT)"):
RGBA32F, 2 texels per bone (quaternion xyzw, translation xyz), Godot space, one row per frame;
a looping clip carries one extra row (= frame 0) so the shader can always blend a row with the next.

Falls are forward kinematics (the leg IK is keyed off): the whole body pivots about the feet and
lands. After the keys are sampled, every fall frame is checked against the ground with the real
mesh skinned like the shader: a pose that would dip into the ground is lifted, and over the last
third of the clip the body settles so that its lowest point rests exactly on the ground.
"""

import argparse
import json
import math
import os
import struct
import sys

import bpy
from mathutils import Quaternion, Vector

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import walker_anim as W  # noqa: E402  (same skeleton, keying helpers and bake conventions)

BONES = W.BONES
FPS = W.FPS

# Survivors walk at SURVIVOR_WALK (1.4 m/s, src/core/game.h) and are drawn at 0.95 scale; the
# renderer advances the gait by distance / (stride * 0.95).
WALK_STRIDE = 1.3  # calm: long relaxed steps
HURRY_STRIDE = 1.15  # same speed, short quick steps: the walk home after dark


class Clip(W.Clip):
	"""walker_anim.Clip with one-shots keyed over [0, 1] -> frames 0 .. frames - 1, and the leg IK
	switched on (living clips) or off (falls: forward kinematics)."""

	def __init__(self, rig, name, frames, loop=True, ik=True):
		super().__init__(rig, name, frames, loop)
		for s in ("L", "R"):
			for bone, con in (("shin_" + s, "IK"), ("foot_" + s, "Copy Rotation")):
				c = rig.pose.bones[bone].constraints[con]
				c.influence = 1.0 if ik else 0.0
				c.keyframe_insert("influence", frame=0)

	def _frames_for(self, t):
		if self.loop:
			return super()._frames_for(t)
		return [t * (self.frames - 1)]


# ----------------------------------------------------------------------------- survivor clips


def clip_walk(rig):
	"""Calm, upright walk: heel-toe, relaxed arm swing against the legs, a small head bob, one
	gait cycle per loop."""
	c = Clip(rig, "walk", 32)
	L = W.gait(WALK_STRIDE, 0.0, 0.6, 0.11, x=-0.01, toe_off=-0.5, heel=0.22)
	R = W.gait(WALK_STRIDE, 0.5, 0.6, 0.11, x=0.01, toe_off=-0.5, heel=0.22)
	c.foot("L", L)
	c.foot("R", R)
	c.pole("L", -0.1, 0.5)
	c.pole("R", 0.1, 0.5)
	# Pelvis: lowest at contact (legs open), highest over the stance leg; sways over it.
	c.loc("pelvis", [(0.0, -0.012, 0.0, -0.07), (0.25, -0.02, 0.0, -0.012), (0.5, 0.012, 0.0, -0.07), (0.75, 0.02, 0.0, -0.012)])
	c.rot("pelvis", [(0.0, 0.03, 0.02, 0.09), (0.25, 0.03, -0.03, 0.0), (0.5, 0.03, -0.02, -0.09), (0.75, 0.03, 0.03, 0.0)])
	c.rot("spine", [(0.05, 0.02, -0.01, -0.05), (0.55, 0.02, 0.01, 0.05)])
	c.rot("chest", [(0.08, 0.0, 0.02, -0.08), (0.58, 0.0, -0.02, 0.08)])
	c.rot("head", [(0.05, 0.04, -0.01, 0.06), (0.3, 0.0, 0.0, 0.02), (0.55, 0.04, 0.01, -0.06), (0.8, 0.0, 0.0, -0.02)])
	# Arms swing against the legs (left arm forward with the right foot), elbows a little bent.
	c.rot("upperarm_L", [(0.0, -0.3, 0.08), (0.5, 0.36, 0.06)])
	c.rot("forearm_L", [(0.05, 0.15), (0.55, 0.42)])
	c.rot("hand_L", [(0.1, 0.0), (0.6, 0.12)])
	c.rot("upperarm_R", [(0.0, 0.36, 0.06), (0.5, -0.3, 0.08)])
	c.rot("forearm_R", [(0.05, 0.42), (0.55, 0.15)])
	c.rot("hand_R", [(0.1, 0.12), (0.6, 0.0)])
	return c


def clip_hurry(rig):
	"""After dark: short quick steps at the same speed, leaning in, shoulders up, arms tight; a
	glance back over the left shoulder in cycle two."""
	c = Clip(rig, "hurry", 40)
	L = W.gait(HURRY_STRIDE, 0.0, 0.56, 0.1, x=-0.01, toe_off=-0.55, heel=0.15)
	R = W.gait(HURRY_STRIDE, 0.5, 0.56, 0.1, x=0.01, toe_off=-0.55, heel=0.15)
	c.foot("L", W.cycles(L, 2))
	c.foot("R", W.cycles(R, 2))
	c.pole("L", -0.1, 0.5)
	c.pole("R", 0.1, 0.5)
	P = [(0.0, -0.01, 0.02, -0.06), (0.25, -0.015, 0.02, -0.03), (0.5, 0.01, 0.02, -0.06), (0.75, 0.015, 0.02, -0.03)]
	c.loc("pelvis", W.cycles(P, 2))
	c.rot("pelvis", W.cycles([(0.0, 0.12, 0.02, 0.07), (0.5, 0.12, -0.02, -0.07)], 2))
	c.rot("spine", W.cycles([(0.05, 0.1, -0.01, -0.04), (0.55, 0.1, 0.01, 0.04)], 2))
	# Chest: hunched, in cycle two it turns left with the glance back.
	c.rot("chest", W.squash([(0.08, 0.06, 0.02, -0.06), (0.58, 0.06, -0.02, 0.06)], 2, 0)
		+ W.squash([(0.08, 0.06, 0.02, -0.06), (0.35, 0.02, 0.0, 0.25), (0.7, 0.02, 0.0, 0.22), (0.95, 0.06, 0.0, 0.0)], 2, 1))
	c.rot("head", W.squash([(0.1, -0.08, 0.0, 0.1), (0.35, -0.05, 0.0, -0.05), (0.6, -0.08, 0.0, -0.12), (0.85, -0.05, 0.0, 0.05)], 2, 0)
		+ W.squash([(0.1, -0.08, 0.0, 0.1), (0.3, 0.0, 0.0, 0.9), (0.7, 0.0, -0.05, 0.95), (0.92, -0.06, 0.0, 0.1)], 2, 1))
	# Arms bent and pumping close to the body.
	c.rot("upperarm_L", W.cycles([(0.0, -0.4, 0.12), (0.5, 0.25, 0.1)], 2))
	c.rot("forearm_L", W.cycles([(0.05, 0.6), (0.55, 0.9)], 2))
	c.rot("hand_L", W.cycles([(0.1, 0.1), (0.6, 0.2)], 2))
	c.rot("upperarm_R", W.cycles([(0.0, 0.25, 0.1), (0.5, -0.4, 0.12)], 2))
	c.rot("forearm_R", W.cycles([(0.05, 0.9), (0.55, 0.6)], 2))
	c.rot("hand_R", W.cycles([(0.1, 0.2), (0.6, 0.1)], 2))
	return c


def planted(c, lx=-0.02, lf=0.05, rx=0.03, rf=-0.06, shift=()):
	"""Both feet planted (IK targets fixed); shift: keys (t, side, lift, pitch) that lift a heel."""
	lk = [(0.0, lx, lf, 0.0, 0.0), (0.5, lx, lf, 0.0, 0.0)]
	rk = [(0.0, rx, rf, 0.0, 0.0), (0.5, rx, rf, 0.0, 0.0)]
	for t, side, lift, pitch in shift:
		(lk if side == "L" else rk).append((t, lx if side == "L" else rx, lf if side == "L" else rf, lift, pitch))
	c.foot("L", lk)
	c.foot("R", rk)


def clip_idle(rig):
	"""Standing about: weight moves from foot to foot, a look left and right over the base, rubs the
	back of the neck, folds the arms for a while. 6 s loop, time driven."""
	c = Clip(rig, "idle", 72)
	planted(c, shift=[(0.58, "R", 0.0, 0.0), (0.66, "R", 0.012, -0.2), (0.78, "R", 0.0, 0.0)])
	c.pole("L", -0.15, 0.5)
	c.pole("R", 0.2, 0.5)
	c.loc("pelvis", [(0.0, -0.035, 0.0, -0.02), (0.22, -0.04, 0.0, -0.022), (0.45, 0.0, 0.0, -0.012),
		(0.62, 0.04, 0.0, -0.025), (0.85, 0.035, 0.0, -0.022)])
	c.rot("pelvis", [(0.0, 0.0, 0.05, 0.03), (0.45, 0.0, 0.0, 0.0), (0.62, 0.0, -0.06, -0.04), (0.9, 0.0, -0.02, 0.0)])
	c.rot("spine", [(0.05, 0.02, -0.03, 0.0), (0.5, 0.0, 0.0, 0.0), (0.68, 0.02, 0.04, 0.0)])
	c.rot("chest", [(0.08, 0.0, -0.02, 0.0), (0.2, 0.0, 0.0, 0.18), (0.35, 0.0, 0.0, -0.15), (0.5, 0.02, 0.0, 0.0),
		(0.7, 0.03, 0.03, 0.0), (0.92, 0.0, -0.02, 0.0)])
	# Head: looks left, then right, down at the feet, back to the front.
	c.rot("head", [(0.0, 0.02, 0.0, 0.0), (0.12, 0.0, 0.0, 0.0), (0.2, -0.04, 0.02, 0.75), (0.27, -0.05, 0.0, 0.7),
		(0.36, 0.0, 0.0, -0.75), (0.43, -0.02, 0.0, -0.72), (0.5, 0.05, 0.0, 0.0), (0.66, 0.28, 0.05, 0.1),
		(0.75, 0.1, 0.0, 0.0), (0.92, 0.03, 0.06, -0.05)])
	# Right arm: rubs the back of the neck (0.5 .. 0.62), otherwise hangs; both fold over the chest
	# from 0.72 to 0.96.
	c.rot("upperarm_R", [(0.0, 0.05, 0.06), (0.46, 0.05, 0.08), (0.52, 0.6, 1.35, -0.2), (0.6, 0.62, 1.3, -0.2),
		(0.66, 0.08, 0.1), (0.72, 0.35, -0.15, 0.3), (0.94, 0.35, -0.15, 0.3), (0.99, 0.05, 0.06)])
	c.rot("forearm_R", [(0.0, 0.12), (0.46, 0.15), (0.52, 2.4), (0.56, 2.5), (0.6, 2.35), (0.66, 0.2),
		(0.72, 1.9, 0.0, 0.9), (0.94, 1.9, 0.0, 0.9), (0.99, 0.12)])
	c.rot("hand_R", [(0.0, 0.0), (0.52, 0.3), (0.56, 0.5), (0.6, 0.3), (0.66, 0.0)])
	c.rot("upperarm_L", [(0.0, 0.05, 0.06), (0.66, 0.0, 0.06), (0.73, 0.3, -0.1, -0.3), (0.94, 0.3, -0.1, -0.3), (0.99, 0.05, 0.06)])
	c.rot("forearm_L", [(0.0, 0.15), (0.66, 0.15), (0.73, 1.95, 0.0, -0.9), (0.94, 1.95, 0.0, -0.9), (0.99, 0.15)])
	c.rot("hand_L", [(0.0, 0.05), (0.5, -0.05)])
	return c


def clip_tend(rig):
	"""Field work: bent over the crop rows, knees soft, hands working the soil in turn (pull, shake
	off, drop), straightens up once, a hand in the small of the back, looks round. 4 s loop."""
	c = Clip(rig, "tend", 60)
	planted(c, lx=-0.07, lf=0.18, rx=0.08, rf=-0.14)
	c.pole("L", -0.2, 0.5)
	c.pole("R", 0.2, 0.5)
	bend = [(0.0, 1.0), (0.62, 1.0), (0.7, 0.2), (0.82, 0.15), (0.9, 1.0)]  # 1 bent over, ~0 upright

	c.loc("pelvis", [(t, 0.0, -0.12 * b, -0.2 * b - 0.01) for t, b in bend])
	c.rot("pelvis", [(t, 0.7 * b + 0.05, 0.0, 0.0) for t, b in bend])
	c.rot("spine", [(0.0, 0.4, 0.0, 0.05), (0.3, 0.42, 0.03, -0.05), (0.62, 0.4, 0.0, 0.05), (0.7, -0.05, 0.0, 0.0),
		(0.82, -0.08, 0.02, 0.1), (0.9, 0.4, 0.0, 0.05)])
	c.rot("chest", [(0.0, 0.3, 0.05, 0.08), (0.3, 0.32, -0.05, -0.08), (0.62, 0.3, 0.05, 0.08), (0.7, -0.08, 0.0, 0.2),
		(0.82, -0.05, 0.0, -0.15), (0.9, 0.3, 0.05, 0.08)])
	c.rot("head", [(0.0, -0.3, 0.0, 0.0), (0.62, -0.3, 0.0, 0.0), (0.72, 0.0, 0.0, 0.5), (0.8, 0.0, 0.0, -0.4), (0.88, -0.3, 0.0, 0.0)])
	# Hands: reach to the soil in turn (upper arm forward, elbow opens), pull up and shake off.
	c.rot("upperarm_L", [(0.0, 1.15, 0.1), (0.1, 1.4, 0.05), (0.2, 1.2, 0.15), (0.35, 1.15, 0.1), (0.45, 1.43, 0.05),
		(0.55, 1.2, 0.15), (0.62, 1.15, 0.1), (0.7, 0.1, 0.1), (0.75, -0.3, 0.2, 0.0), (0.84, -0.3, 0.2, 0.0), (0.9, 1.15, 0.1)])
	c.rot("forearm_L", [(0.0, 0.6), (0.1, 0.2), (0.2, 0.9), (0.35, 0.6), (0.45, 0.2), (0.55, 0.9), (0.62, 0.6), (0.7, 0.4),
		(0.75, 1.8, 0.0, 0.8), (0.84, 1.8, 0.0, 0.8), (0.9, 0.6)])
	c.rot("hand_L", [(0.0, 0.1), (0.1, -0.3), (0.2, 0.4), (0.24, 0.1), (0.28, 0.4), (0.45, -0.3), (0.55, 0.4), (0.62, 0.1)])
	c.rot("upperarm_R", [(0.0, 1.37, 0.05), (0.08, 1.15, 0.15), (0.25, 1.15, 0.1), (0.3, 1.45, 0.05), (0.4, 1.2, 0.15),
		(0.52, 1.15, 0.1), (0.62, 1.37, 0.05), (0.7, 0.15, 0.1), (0.82, 0.05, 0.08), (0.9, 1.37, 0.05)])
	c.rot("forearm_R", [(0.0, 0.2), (0.08, 0.9), (0.25, 0.6), (0.3, 0.2), (0.4, 0.9), (0.52, 0.6), (0.62, 0.2), (0.7, 0.3),
		(0.82, 0.25), (0.9, 0.2)])
	c.rot("hand_R", [(0.0, -0.3), (0.08, 0.4), (0.12, 0.1), (0.16, 0.4), (0.3, -0.3), (0.4, 0.4), (0.62, -0.3), (0.7, 0.0)])
	return c


def clip_pump(rig):
	"""Hand pump: both hands on the handle at the hip, long strokes down and up from the shoulders
	and hips, knees giving with each stroke. 1.2 s loop (one stroke)."""
	c = Clip(rig, "pump", 18)
	planted(c, lx=-0.1, lf=0.12, rx=0.1, rf=-0.12)
	c.pole("L", -0.15, 0.5)
	c.pole("R", 0.15, 0.5)
	# 0 handle up (arms raised, upright), 0.5 handle down (leaning in, knees bent).
	c.loc("pelvis", [(0.0, 0.0, 0.0, -0.02), (0.45, 0.0, -0.05, -0.08), (0.6, 0.0, -0.05, -0.08)])
	c.rot("pelvis", [(0.0, 0.08, 0.0, 0.0), (0.45, 0.25, 0.0, 0.0), (0.6, 0.25, 0.0, 0.0)])
	c.rot("spine", [(0.03, 0.05, 0.0, 0.0), (0.48, 0.22, 0.0, 0.0), (0.63, 0.2, 0.0, 0.0)])
	c.rot("chest", [(0.05, 0.0, 0.0, 0.0), (0.5, 0.18, 0.0, 0.0), (0.65, 0.15, 0.0, 0.0)])
	c.rot("head", [(0.05, -0.1, 0.0, 0.0), (0.5, 0.15, 0.0, 0.0), (0.7, 0.1, 0.0, 0.0)])
	for s, o in (("L", -0.18), ("R", -0.22)):
		c.rot("upperarm_" + s, [(0.0, 1.05, o, 0.0), (0.45, 0.35, o + 0.05, 0.0), (0.6, 0.35, o + 0.05, 0.0)])
		c.rot("forearm_" + s, [(0.0, 0.85), (0.45, 0.35), (0.6, 0.38)])
		c.rot("hand_" + s, [(0.0, -0.35), (0.45, 0.15), (0.6, 0.1)])
	return c


def clip_hammer(rig):
	"""Repair: facing the damaged wall, the left hand steadies a plank, the right hand hammers it
	(two blows), then a reach to the pocket for the next nail. 1.6 s loop."""
	c = Clip(rig, "hammer", 24)
	planted(c, lx=-0.12, lf=0.12, rx=0.1, rf=-0.15)
	c.pole("L", -0.15, 0.5)
	c.pole("R", 0.2, 0.5)
	c.loc("pelvis", [(0.0, 0.0, 0.0, -0.03), (0.5, 0.0, 0.0, -0.035)])
	c.rot("pelvis", [(0.0, 0.08, 0.0, -0.08), (0.5, 0.08, 0.0, -0.1)])
	c.rot("spine", [(0.0, 0.08, 0.0, -0.05), (0.15, 0.12, 0.0, -0.08), (0.4, 0.12, 0.0, -0.08), (0.7, 0.05, 0.03, 0.05), (0.9, 0.08, 0.0, -0.05)])
	c.rot("chest", [(0.0, 0.05, 0.0, -0.1), (0.13, 0.1, 0.0, -0.15), (0.4, 0.1, 0.0, -0.15), (0.72, 0.02, 0.05, 0.12), (0.9, 0.05, 0.0, -0.1)])
	c.rot("head", [(0.0, 0.15, 0.0, 0.1), (0.6, 0.15, 0.0, 0.1), (0.75, 0.3, 0.0, -0.3), (0.9, 0.15, 0.0, 0.1)])
	# Left hand flat on the plank at chest height.
	c.rot("upperarm_L", [(0.0, 1.2, -0.15, 0.0), (0.6, 1.2, -0.15, 0.0), (0.75, 1.1, -0.1, 0.0), (0.9, 1.2, -0.15, 0.0)])
	c.rot("forearm_L", [(0.0, 0.55), (0.6, 0.55), (0.75, 0.7), (0.9, 0.55)])
	c.rot("hand_L", [(0.0, -0.9), (0.6, -0.9), (0.75, -0.5), (0.9, -0.9)])
	# Right hand: wind up (0.0), blow (0.12), rebound, wind up (0.28), blow (0.38), reach (0.72).
	c.rot("upperarm_R", [(0.0, 1.75, 0.45, 0.0), (0.1, 1.0, 0.15, 0.0), (0.13, 0.95, 0.12, 0.0), (0.2, 1.2, 0.25, 0.0),
		(0.29, 1.8, 0.45, 0.0), (0.38, 1.0, 0.15, 0.0), (0.41, 0.95, 0.12, 0.0), (0.5, 1.0, 0.2, 0.0), (0.62, 0.3, 0.25, 0.0),
		(0.72, -0.2, 0.3, 0.0), (0.8, -0.15, 0.3, 0.0), (0.92, 1.3, 0.35, 0.0)])
	c.rot("forearm_R", [(0.0, 2.0), (0.1, 0.55), (0.13, 0.5), (0.2, 1.2), (0.29, 2.05), (0.38, 0.55), (0.41, 0.5), (0.5, 0.7),
		(0.62, 0.5), (0.72, 0.6), (0.8, 0.9), (0.92, 1.6)])
	c.rot("hand_R", [(0.0, 0.5), (0.1, -0.4), (0.13, -0.3), (0.29, 0.55), (0.38, -0.4), (0.41, -0.3), (0.55, 0.0), (0.92, 0.3)])
	return c


SURVIVOR_CLIPS = [
	("walk", clip_walk, {"stride_m": WALK_STRIDE}),
	("hurry", clip_hurry, {"stride_m": HURRY_STRIDE * 2.0}),  # two gait cycles per loop
	("idle", clip_idle, {"seconds": 6.0}),
	("tend", clip_tend, {"seconds": 4.0}),
	("pump", clip_pump, {"seconds": 1.2}),
	("hammer", clip_hammer, {"seconds": 1.6}),
]

# ----------------------------------------------------------------------------- falls
# One-shots. Frame 0 is a walker mid-shamble (hunched, arms half up), so the swap from the walker
# to the body is not noticed at game distance. The body pivots about its feet: `tilt` is how far
# the legs lean from the vertical (+ forward, - backward); the pelvis travels on the arc the hips
# describe, pitched by tilt + bend (bend = hip flexion, the legs keep `tilt`). The ground pass in
# bake() then fixes the height exactly.

HIP = 0.93


def pelvis_rot(c, keys):
	"""Pelvis (root) rotation keys [(t, pitch, roll, turn)]: roll first, about the body's own long
	axis, then pitch (> 0 forward), then turn about the vertical."""
	pb = c.rig.pose.bones["pelvis"]
	rest = pb.bone.matrix_local.to_quaternion()
	prev = None
	for t, pitch, roll, turn in sorted(keys, key=lambda k: k[0]):
		# The long axis is Blender +Z at rest, so the roll is a turn about Z applied before the pitch
		# (face down, > 0 rolls onto the right side; face up, onto the left).
		q_world = Quaternion((0, 0, 1), turn) @ Quaternion((1, 0, 0), -pitch) @ Quaternion((0, 0, 1), roll)
		q = rest.inverted() @ q_world @ rest
		if prev is not None and prev.dot(q) < 0.0:
			q.negate()
		prev = q
		pb.rotation_quaternion = q
		for f in c._frames_for(t):
			pb.keyframe_insert("rotation_quaternion", frame=f)


def pelvis_arc(c, keys):
	"""keys: [(t, tilt, bend, roll, turn, drop, side)]: legs' lean, trunk bend over the hips,
	roll about the long axis, turn, extra drop of the hips (knees giving), sideways shift."""
	locs, rots, thighs = [], [], []
	for t, tilt, bend, roll, turn, drop, side in keys:
		fwd = HIP * math.sin(tilt)
		up = HIP * (math.cos(tilt) - 1.0) - drop
		locs.append((t, side, fwd, up))
		rots.append((t, tilt + bend, roll, turn))
		thighs.append((t, bend))
	c.loc("pelvis", locs)
	pelvis_rot(c, rots)
	return thighs


def legs(c, keys_l, keys_r):
	"""Thigh / shin / foot keys per side: (t, hip flex, hip out, hip turn, knee bend, foot pitch)."""
	for s, ks in (("L", keys_l), ("R", keys_r)):
		c.rot("thigh_" + s, [(t, f, o, tu) for t, f, o, tu, _, _ in ks])
		c.rot("shin_" + s, [(t, -kn) for t, _, _, _, kn, _ in ks])
		c.rot("foot_" + s, [(t, p) for t, _, _, _, _, p in ks])


def hit_pose(c):
	"""Frame 0: a walker shambling (hunched, head forward, arms half raised)."""
	c.rot("spine", [(0.0, 0.16, 0.0, 0.0)])
	c.rot("chest", [(0.0, 0.18, 0.0, 0.0)])
	c.rot("head", [(0.0, 0.25, 0.1, 0.0)])


def clip_fall_forward(rig):
	"""Shot from behind / legs go: pitches forward stiffly, hands come up too late, face plant,
	a small bounce; lies face down, head turned to the right, arms up by the head."""
	c = Clip(rig, "fall_fwd", 34, loop=False, ik=False)
	th = pelvis_arc(c, [(0.0, 0.0, 0.15, 0.0, 0.0, 0.03, 0.0), (0.12, 0.05, 0.3, 0.0, 0.0, 0.08, 0.0),
		(0.35, 0.35, 0.35, 0.02, 0.0, 0.1, 0.0), (0.6, 1.1, 0.2, 0.05, 0.05, 0.05, 0.0), (0.72, 1.5, 0.08, 0.05, 0.06, 0.0, 0.02),
		(0.8, 1.42, 0.02, 0.05, 0.06, -0.03, 0.02), (0.9, 1.56, 0.0, 0.05, 0.06, 0.0, 0.02), (1.0, 1.57, 0.0, 0.05, 0.06, 0.0, 0.02)])
	legs(c, [(t, b, 0.05, 0.0, 0.25 if t < 0.5 else 0.05, 0.0) for t, b in th[:4]] + [(0.72, 0.0, 0.1, 0.0, 0.0, 0.6), (1.0, 0.0, 0.14, 0.0, 0.08, 0.9)],
		[(t, b, 0.05, 0.0, 0.35 if t < 0.5 else 0.1, 0.0) for t, b in th[:4]] + [(0.72, 0.0, 0.08, 0.0, 0.35, 0.5), (1.0, 0.0, 0.2, 0.0, 0.45, 0.9)])
	hit_pose(c)
	c.rot("spine", [(0.0, 0.16), (0.35, 0.2), (0.7, 0.0), (1.0, 0.0, 0.03)])
	c.rot("chest", [(0.0, 0.18), (0.35, 0.15), (0.7, -0.05), (0.8, 0.05), (1.0, 0.0)])
	c.rot("head", [(0.0, 0.25, 0.1, 0.0), (0.4, -0.35, 0.0, 0.0), (0.7, -0.5, 0.0, 0.3), (0.8, -0.3, 0.0, 0.9), (1.0, -0.15, 0.1, 1.25)])
	# Arms: half up, flung forward too late, end bent up by the head (in the ground plane).
	c.rot("upperarm_L", [(0.0, 0.7, 0.1), (0.3, 0.5, 0.2), (0.55, 1.6, 0.6), (0.72, 1.6, 1.2), (1.0, 1.57, 1.45)])
	c.rot("forearm_L", [(0.0, 0.5), (0.3, 0.3), (0.6, 0.6), (0.8, 1.3), (1.0, 1.45)])
	c.rot("hand_L", [(0.0, -0.3), (0.7, 0.2), (1.0, 0.0)])
	c.rot("upperarm_R", [(0.0, 0.5, 0.15), (0.3, 0.35, 0.25), (0.55, 1.4, 0.5), (0.72, 1.3, 1.0), (1.0, 1.5, 1.2)])
	c.rot("forearm_R", [(0.0, 0.4), (0.3, 0.3), (0.6, 0.7), (0.8, 0.5), (1.0, 0.7)])
	c.rot("hand_R", [(0.0, -0.3), (0.7, 0.2), (1.0, -0.1)])
	return c


def clip_fall_sprawl(rig):
	"""Knocked forward and to the left: a stumbling half step, twists as it goes down, the left
	arm trapped under the body, right arm flung out; face down, right knee drawn up to the side."""
	c = Clip(rig, "fall_sprawl", 38, loop=False, ik=False)
	th = pelvis_arc(c, [(0.0, 0.0, 0.15, 0.0, 0.0, 0.03, 0.0), (0.15, 0.15, 0.25, -0.1, 0.1, 0.1, -0.05),
		(0.4, 0.5, 0.45, -0.25, 0.3, 0.2, -0.15), (0.62, 1.15, 0.3, -0.35, 0.4, 0.1, -0.25), (0.74, 1.5, 0.1, -0.3, 0.45, 0.0, -0.3),
		(0.84, 1.45, 0.05, -0.28, 0.45, -0.02, -0.3), (1.0, 1.57, 0.0, -0.25, 0.45, 0.0, -0.3)])
	legs(c, [(0.0, 0.15, 0.05, 0.0, 0.2, 0.0), (0.15, 0.6, 0.05, 0.0, 0.7, 0.2), (0.4, 0.5, 0.1, 0.0, 0.5, 0.0), (0.62, 0.3, 0.15, 0.0, 0.2, 0.3),
		(0.74, 0.0, 0.15, 0.0, 0.1, 0.6), (1.0, 0.0, 0.25, 0.0, 0.1, 0.9)],
		[(0.0, 0.15, 0.05, 0.0, 0.3, 0.0), (0.15, 0.25, 0.05, 0.0, 0.3, 0.0), (0.4, 0.45, 0.15, 0.0, 0.4, 0.0), (0.62, 0.3, 0.35, 0.0, 0.4, 0.3),
		(0.74, 0.2, 0.5, 0.0, 0.35, 0.6), (1.0, 0.15, 0.6, 0.0, 0.4, 0.9)])
	hit_pose(c)
	c.rot("spine", [(0.0, 0.16), (0.4, 0.25, -0.1, 0.1), (0.74, 0.0, -0.05, 0.15), (1.0, 0.0, -0.05, 0.15)])
	c.rot("chest", [(0.0, 0.18), (0.4, 0.2, -0.1, 0.1), (0.74, 0.0, 0.0, 0.1), (1.0, 0.0, 0.0, 0.1)])
	c.rot("head", [(0.0, 0.25, 0.1, 0.0), (0.45, -0.2, 0.0, 0.2), (0.74, -0.4, 0.0, -0.6), (0.84, -0.25, 0.0, -1.1), (1.0, -0.15, -0.1, -1.3)])
	# Left arm tucked under the chest; right arm out to the side.
	c.rot("upperarm_L", [(0.0, 0.7, 0.1), (0.3, 0.4, 0.0), (0.6, 0.35, -0.2), (0.74, 0.3, -0.3), (1.0, 0.3, -0.2)])
	c.rot("forearm_L", [(0.0, 0.5), (0.4, 1.0), (0.74, 1.5, 0.0, 0.5), (1.0, 1.6, 0.0, 0.6)])
	c.rot("hand_L", [(0.0, -0.3), (1.0, 0.3)])
	c.rot("upperarm_R", [(0.0, 0.5, 0.15), (0.3, 0.9, 0.6), (0.6, 1.0, 1.4), (0.74, 0.9, 1.6), (1.0, 0.8, 1.65)])
	c.rot("forearm_R", [(0.0, 0.4), (0.4, 0.2), (0.74, 0.3), (1.0, 0.35)])
	c.rot("hand_R", [(0.0, -0.3), (0.74, 0.3), (1.0, 0.1)])
	return c


def clip_fall_back(rig):
	"""Head shot from the front: the head snaps back, the body follows stiffly backwards, arms fly
	up and out; lands on the back, a small bounce; arms splayed up by the head, legs apart."""
	c = Clip(rig, "fall_back", 34, loop=False, ik=False)
	th = pelvis_arc(c, [(0.0, 0.0, 0.1, 0.0, 0.0, 0.02, 0.0), (0.12, -0.05, -0.15, 0.0, 0.0, 0.05, 0.0),
		(0.35, -0.4, -0.2, 0.03, 0.0, 0.12, 0.0), (0.6, -1.15, -0.1, 0.05, -0.05, 0.08, 0.0), (0.72, -1.5, -0.05, 0.05, -0.06, 0.0, 0.0),
		(0.8, -1.42, 0.05, 0.05, -0.06, -0.03, 0.0), (0.9, -1.56, 0.0, 0.05, -0.06, 0.0, 0.0), (1.0, -1.57, 0.0, 0.05, -0.06, 0.0, 0.0)])
	legs(c, [(0.0, 0.1, 0.05, 0.0, 0.2, 0.0), (0.12, -0.15, 0.05, 0.0, 0.25, 0.0), (0.35, -0.1, 0.08, 0.0, 0.5, 0.0), (0.6, 0.1, 0.1, 0.0, 0.3, 0.0),
		(0.72, 0.15, 0.15, 0.0, 0.15, 0.2), (0.8, 0.2, 0.15, 0.0, 0.25, 0.2), (1.0, 0.1, 0.25, 0.0, 0.15, 0.4)],
		[(0.0, 0.1, 0.05, 0.0, 0.25, 0.0), (0.12, -0.15, 0.05, 0.0, 0.3, 0.0), (0.35, -0.05, 0.1, 0.0, 0.55, 0.0), (0.6, 0.25, 0.12, 0.0, 0.5, 0.0),
		(0.72, 0.3, 0.2, 0.0, 0.6, 0.2), (0.8, 0.35, 0.25, 0.0, 0.75, 0.2), (1.0, 0.3, 0.4, 0.0, 0.8, 0.4)])
	hit_pose(c)
	c.rot("spine", [(0.0, 0.16), (0.12, -0.05), (0.35, -0.1), (0.72, 0.0), (1.0, 0.0, -0.03)])
	c.rot("chest", [(0.0, 0.18), (0.12, -0.1), (0.35, -0.1), (0.72, 0.05), (0.8, -0.05), (1.0, 0.0)])
	c.rot("head", [(0.0, 0.25, 0.1, 0.0), (0.08, -0.6, 0.0, 0.0), (0.35, -0.4, 0.05, 0.1), (0.7, 0.3, 0.1, 0.3), (0.8, 0.0, 0.0, 0.6), (1.0, 0.0, 0.1, 0.9)])
	c.rot("upperarm_L", [(0.0, 0.7, 0.1), (0.15, 0.9, 0.4), (0.4, 1.6, 0.9), (0.7, 1.6, 1.3), (1.0, 1.57, 1.5)])
	c.rot("forearm_L", [(0.0, 0.5), (0.2, 0.3), (0.5, 0.8), (0.8, 1.5), (1.0, 1.35)])
	c.rot("hand_L", [(0.0, -0.3), (0.6, 0.3), (1.0, 0.1)])
	c.rot("upperarm_R", [(0.0, 0.5, 0.15), (0.15, 1.1, 0.5), (0.4, 1.8, 0.8), (0.7, 1.7, 1.0), (1.0, 1.6, 0.9)])
	c.rot("forearm_R", [(0.0, 0.4), (0.2, 0.2), (0.5, 0.5), (0.8, 0.9), (1.0, 0.6)])
	c.rot("hand_R", [(0.0, -0.3), (0.6, 0.3), (1.0, 0.2)])
	return c


def clip_fall_sit(rig):
	"""Staggers back, the knees give: sits down hard, slumps, then tips over backwards and rolls a
	little to the right; on the back with the knees up, the left leg fallen out, arms limp."""
	c = Clip(rig, "fall_sit", 42, loop=False, ik=False)
	# Keyed directly (the trunk stays upright while the hips drop): (t, x, fwd, up) / (t, pitch, roll, turn).
	c.loc("pelvis", [(0.0, 0.0, 0.0, -0.03), (0.15, 0.0, -0.12, -0.1), (0.38, 0.0, -0.3, -0.62), (0.5, 0.0, -0.36, -0.92),
		(0.58, 0.0, -0.38, -0.89), (0.8, 0.02, -0.45, -0.85), (1.0, 0.05, -0.5, -0.8)])
	pelvis_rot(c, [(0.0, 0.15, 0.0, 0.0), (0.15, 0.05, 0.0, 0.0), (0.38, 0.1, 0.0, 0.0), (0.5, -0.1, 0.0, 0.0),
		(0.58, 0.15, 0.0, 0.05), (0.8, -0.9, 0.1, 0.1), (1.0, -1.57, 0.25, 0.1)])
	legs(c, [(0.0, 0.15, 0.05, 0.0, 0.2, 0.0), (0.15, 0.35, 0.05, 0.0, 0.6, 0.0), (0.38, 1.2, 0.1, 0.0, 1.3, 0.0), (0.5, 1.45, 0.15, 0.0, 1.25, 0.2),
		(0.58, 1.3, 0.2, 0.0, 1.3, 0.2), (0.8, 1.0, 0.4, 0.0, 1.1, 0.3), (1.0, 0.45, 0.65, 0.0, 0.9, 0.4)],
		[(0.0, 0.15, 0.05, 0.0, 0.25, 0.0), (0.15, 0.35, 0.05, 0.0, 0.6, 0.0), (0.38, 1.2, 0.1, 0.0, 1.3, 0.0), (0.5, 1.45, 0.1, 0.0, 1.2, 0.2),
		(0.58, 1.3, 0.1, 0.0, 1.3, 0.2), (0.8, 1.1, 0.12, 0.0, 1.2, 0.3), (1.0, 0.75, 0.15, 0.0, 1.25, 0.3)])
	hit_pose(c)
	c.rot("spine", [(0.0, 0.16), (0.38, 0.15), (0.58, 0.35), (0.8, 0.1), (1.0, -0.05, 0.05)])
	c.rot("chest", [(0.0, 0.18), (0.38, 0.15), (0.58, 0.3), (0.8, 0.05), (1.0, 0.0, 0.05)])
	c.rot("head", [(0.0, 0.25, 0.1, 0.0), (0.5, 0.0, 0.0, 0.0), (0.62, 0.5, 0.1, 0.0), (0.85, 0.2, 0.1, 0.4), (1.0, 0.1, 0.25, 0.8)])
	c.rot("upperarm_L", [(0.0, 0.7, 0.1), (0.3, 0.3, 0.3), (0.5, -0.3, 0.35), (0.6, 0.0, 0.2), (0.85, 0.2, 0.5), (1.0, 0.15, 0.45)])
	c.rot("forearm_L", [(0.0, 0.5), (0.5, 0.3), (1.0, 0.25)])
	c.rot("hand_L", [(0.0, -0.3), (1.0, 0.1)])
	c.rot("upperarm_R", [(0.0, 0.5, 0.15), (0.3, 0.3, 0.3), (0.5, -0.35, 0.3), (0.6, 0.0, 0.2), (0.85, 0.4, 0.6), (1.0, 0.5, 0.75)])
	c.rot("forearm_R", [(0.0, 0.4), (0.5, 0.35), (1.0, 0.8)])
	c.rot("hand_R", [(0.0, -0.3), (1.0, 0.2)])
	return c


def clip_fall_knees(rig):
	"""The legs give way: drops straight onto the knees, sags, then topples forward and rolls onto
	the right side; lies curled half on the side, knees drawn up, arms fallen in front."""
	c = Clip(rig, "fall_knees", 44, loop=False, ik=False)
	# Kneeling: hips drop by ~0.45 m (shins on the ground), then the trunk topples over the knees.
	th = pelvis_arc(c, [(0.0, 0.0, 0.15, 0.0, 0.0, 0.03, 0.0), (0.12, 0.0, 0.2, 0.0, 0.0, 0.2, 0.0),
		(0.3, 0.0, 0.15, 0.0, 0.0, 0.46, 0.0), (0.38, 0.0, 0.3, 0.0, 0.0, 0.44, 0.0), (0.55, 0.05, 0.65, 0.3, 0.1, 0.45, 0.05),
		(0.75, 0.25, 1.1, 1.0, 0.2, 0.55, 0.12), (0.85, 0.3, 1.2, 1.2, 0.25, 0.55, 0.15), (1.0, 0.3, 1.2, 1.25, 0.25, 0.55, 0.15)])
	legs(c, [(0.0, 0.15, 0.05, 0.0, 0.2, 0.0), (0.12, 0.45, 0.05, 0.0, 0.9, 0.0), (0.3, 0.1, 0.08, 0.0, 1.75, 0.6), (0.38, 0.2, 0.08, 0.0, 1.8, 0.7),
		(0.55, 0.5, 0.1, 0.0, 1.6, 0.6), (0.75, 0.8, 0.2, 0.0, 1.3, 0.4), (1.0, 0.9, 0.25, 0.0, 1.35, 0.4)],
		[(0.0, 0.15, 0.05, 0.0, 0.25, 0.0), (0.12, 0.45, 0.05, 0.0, 0.9, 0.0), (0.3, 0.1, 0.08, 0.0, 1.75, 0.6), (0.38, 0.2, 0.08, 0.0, 1.8, 0.7),
		(0.55, 0.5, 0.05, 0.0, 1.6, 0.6), (0.75, 0.65, 0.05, 0.0, 1.1, 0.4), (1.0, 0.6, 0.05, 0.0, 1.0, 0.4)])
	hit_pose(c)
	c.rot("spine", [(0.0, 0.16), (0.3, 0.3), (0.45, 0.35), (0.75, 0.2), (1.0, 0.2)])
	c.rot("chest", [(0.0, 0.18), (0.3, 0.3), (0.45, 0.4), (0.75, 0.15), (1.0, 0.1)])
	c.rot("head", [(0.0, 0.25, 0.1, 0.0), (0.3, 0.6, 0.05, 0.0), (0.5, 0.7, 0.1, 0.1), (0.75, 0.3, 0.3, 0.0), (1.0, 0.25, 0.35, 0.0)])
	c.rot("upperarm_L", [(0.0, 0.7, 0.1), (0.3, 0.1, 0.05), (0.5, 0.15, 0.05), (0.75, 0.9, 0.2), (1.0, 1.1, 0.2)])
	c.rot("forearm_L", [(0.0, 0.5), (0.3, 0.1), (0.75, 0.6), (1.0, 0.9)])
	c.rot("hand_L", [(0.0, -0.3), (1.0, 0.2)])
	c.rot("upperarm_R", [(0.0, 0.5, 0.15), (0.3, 0.05, 0.1), (0.5, 0.1, 0.1), (0.75, 0.8, 0.3), (1.0, 1.0, 0.35)])
	c.rot("forearm_R", [(0.0, 0.4), (0.3, 0.1), (0.75, 0.5), (1.0, 0.8)])
	c.rot("hand_R", [(0.0, -0.3), (1.0, 0.1)])
	return c


BODY_CLIPS = [
	("fall_fwd", clip_fall_forward, {"seconds": 1.1}),
	("fall_sprawl", clip_fall_sprawl, {"seconds": 1.25}),
	("fall_back", clip_fall_back, {"seconds": 1.1}),
	("fall_sit", clip_fall_sit, {"seconds": 1.5}),
	("fall_knees", clip_fall_knees, {"seconds": 1.6}),
]

# ----------------------------------------------------------------------------- bake


def sample(rig, clip):
	"""Rows of (q xyzw, t xyz, 0) per deforming bone (pose delta, Godot space); a loop gets one
	extra row = frame 0."""
	sc = bpy.context.scene
	rig.animation_data.action = clip.action
	rows = []
	worst = 0.0
	n = clip.frames + (1 if clip.loop else 0)
	for f in range(n):
		sc.frame_set(f if f < clip.frames else 0)
		dg = bpy.context.evaluated_depsgraph_get()
		ev = rig.evaluated_get(dg)
		row = []
		for name, *_ in BONES:
			pb = ev.pose.bones[name]
			d = W.C @ (pb.matrix @ pb.bone.matrix_local.inverted()) @ W.C_INV
			q = d.to_quaternion()
			if q.w < 0.0:
				q.negate()
			t = d.translation
			row += [q.x, q.y, q.z, q.w, t.x, t.y, t.z, 0.0]
		if clip.loop:
			for s in ("L", "R"):
				worst = max(worst, (ev.pose.bones["shin_" + s].tail - ev.pose.bones["ik_" + s].head).length)
		rows.append(row)
	return rows, worst


class Skin:
	"""The dumped walker mesh skinned like the shader (pure Python, for the ground pass)."""

	def __init__(self, path):
		with open(path) as f:
			d = json.load(f)
		v, uv, uv2 = d["vertex"], d["uv"], d["uv2"]
		idx = {b[0]: i for i, b in enumerate(BONES)}
		self.verts = []
		# Every 3rd vertex is plenty for the lowest point (and keeps the bake quick).
		for i in range(0, len(v) // 3, 3):
			a, b, wb = W.vertex_bones(uv[2 * i], uv[2 * i + 1], uv2[2 * i], uv2[2 * i + 1], v[3 * i + 1])
			self.verts.append((Vector(v[3 * i:3 * i + 3]), idx[a], idx[b], wb))

	def min_y(self, row):
		lo = 1e9
		for p, a, b, wb in self.verts:
			ya = _apply(row, a, p).y
			yb = _apply(row, b, p).y if b != a else ya
			lo = min(lo, ya + (yb - ya) * wb)
		return lo


def _apply(row, b, p):
	q = Quaternion((row[8 * b + 3], row[8 * b], row[8 * b + 1], row[8 * b + 2]))
	return q @ p + Vector(row[8 * b + 4:8 * b + 7])


def ground_pass(rows, skin):
	"""No frame dips into the ground; over the last third the lowest point settles onto y = 0.
	Returns the final lift and the worst dip found before the fix."""
	lows = [skin.min_y(r) for r in rows]
	n = len(rows)
	end = -lows[-1]
	worst = min(lows)
	for f, row in enumerate(rows):
		a = max(0.0, min(1.0, (f / (n - 1) - 0.62) / 0.3))
		s = a * a * (3.0 - 2.0 * a)
		lift = max((1.0 - s) * max(0.0, -lows[f]) + s * end, -lows[f])
		for b in range(len(BONES)):
			row[8 * b + 5] += lift
	return end, worst


def write(out, name, fmt, note, rows, table):
	width = len(BONES) * 2
	with open(os.path.join(out, name + ".bin"), "wb") as f:
		for row in rows:
			f.write(struct.pack("<%df" % len(row), *row))
	meta = {
		"format": fmt,
		"note": note,
		"texel": "RGBA32F",
		"width": width,
		"height": len(rows),
		"fps": FPS,
		"bones": [b[0] for b in BONES],
		"layout": "row = frame (a loop has one extra row = frame 0); texel 2b = bone b rotation quaternion (x, y, z, w), texel 2b+1 = translation (x, y, z, 0); Godot space, posed = rotate(q, rest) + t",
		"clips": table,
	}
	with open(os.path.join(out, name + ".json"), "w") as f:
		json.dump(meta, f, indent=1)
		f.write("\n")
	print("wrote %s: %d x %d texels, %d bytes" % (name, width, len(rows), width * len(rows) * 16))


def bake_set(rig, clips, skin):
	rows, table = [], {}
	for name, build, meta in clips:
		clip = build(rig)
		r, worst = sample(rig, clip)
		info = ""
		if not clip.loop and skin:
			end, dip = ground_pass(r, skin)
			info = "  ground: settle %+.3f m, worst dip %.3f m" % (end, dip)
		elif clip.loop:
			info = "  ik miss %.1f mm" % (worst * 1000.0)
		print("clip %-11s %3d frames  rows %3d..%3d%s" % (name, clip.frames, len(rows), len(rows) + len(r) - 1, info))
		e = {"row": len(rows), "frames": clip.frames, "loop": clip.loop}
		e.update(meta)
		table[name] = e
		rows += r
	return rows, table


def main():
	argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else sys.argv[1:]
	here = os.path.dirname(os.path.abspath(__file__))
	root = os.path.normpath(os.path.join(here, "..", ".."))
	ap = argparse.ArgumentParser()
	ap.add_argument("--out", default=os.path.join(root, "game", "assets", "anim"))
	ap.add_argument("--mesh", default=os.path.join(here, "walker_mesh_lod0.json"))
	ap.add_argument("--blend", default=os.path.join(here, "survivor.blend"), help="where to save the authored scene ('' = don't)")
	a = ap.parse_args(argv)

	W.reset_scene()
	rig = W.build_armature()
	rig.name = "human_rig"
	skin = None
	if a.mesh and os.path.exists(a.mesh):
		W.load_mesh(a.mesh, rig)
		skin = Skin(a.mesh)
	os.makedirs(a.out, exist_ok=True)
	doc = "see docs/ARCHITECTURE.md 'Survivor and body animation (VAT)'."
	rows, table = bake_set(rig, SURVIVOR_CLIPS, skin)
	write(a.out, "survivor_anim", "dp-survivor-anim-1", "Generated by tools/blender/survivor_anim.py; " + doc, rows, table)
	rows, table = bake_set(rig, BODY_CLIPS, skin)
	write(a.out, "body_anim", "dp-body-anim-1", "Generated by tools/blender/survivor_anim.py; " + doc, rows, table)
	if a.blend:
		rig.animation_data.action = bpy.data.actions["walk"]
		bpy.context.scene.frame_start = 0
		bpy.context.scene.frame_end = 31
		bpy.ops.wm.save_as_mainfile(filepath=os.path.abspath(a.blend), compress=True)
		print("wrote", a.blend)


if __name__ == "__main__":
	main()
