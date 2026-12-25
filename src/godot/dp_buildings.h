// Merged, vertex-coloured models for the base structures and the map's houses (graphics phase 3).
// Each builder appends the static parts of one model to a MeshBuilder in the structure's local
// frame (origin on the ground at the footprint centre); moving parts (MG turret, gate leaf, rotor)
// get their own builders and stay separate nodes. DPWorld draws them with its weathered vertex
// colour material (one draw call per model instead of one per box), see dp_world_render.cpp.
#pragma once

#include "dp_mesh.h"

#include <cstdint>

namespace godot {
namespace bld {

// Darkens vertices towards the ground (cheap contact AO; y in the model's frame): factor k at
// y <= y0, none above y1. Applied once per finished model.
void ground_ao(MeshBuilder &mb, float y0 = 0.0f, float y1 = 0.9f, float k = 0.6f);

// MG tower body: legs, braces, ladder (free-standing), deck, sandbag ring, ammo boxes, junction
// box with conduit, pintle. `deck`, `leg`, `base` from mg_deck_height / mg_leg_offset /
// mg_leg_base (dp_world.h).
// Wall gun sponson: a grated gangway from the stand (origin) back to the wall cell centre `to`
// (local, y ignored) at deck height y, hand rails, and two struts down to the wall face.
void sponson(MeshBuilder &mb, const Vector3 &to, float y);
void mg_tower(MeshBuilder &mb, bool on_wall, float deck, float leg, float base, float pivot_above_deck, uint32_t seed);
// MG gun (in the gun node's frame: barrel along -Z, axis at y = 0), searchlight bracket (turret
// frame) and lamp housing (lamp frame), see make_visual.
void mg_gun(MeshBuilder &mb, float grip_above, float grip_behind);
void mg_lamp_bracket(MeshBuilder &mb);
void mg_lamp(MeshBuilder &mb);

// Gate: posts, motor, lamp, kerb (root frame, gate across local Z) and the swinging leaf (hinge
// frame, leaf along -Z from the hinge).
void gate_frame(MeshBuilder &mb);
// tier = the gate's wall tier: 1-2 bar gate, 3-4 full steel sheet, 5-6 armoured plate, 7 blast door.
void gate_leaf(MeshBuilder &mb, int tier = 1);

// Map house: walls, gable roof with overhang, door, framed windows, chimney, gutters, plinth,
// a few props; `glass` gets the window panes (dark, glossy material). wx/wz footprint metres.
void house(MeshBuilder &mb, MeshBuilder &glass, float wx, float wz, float roof_h, const Color &wall, const Color &roof, uint32_t seed);

// Petrol station, 12 m along the road (X) by 10 m deep, the road on +Z: a flat-roofed shop at the back,
// the pump island and canopy in front (matches PetrolStation's cells in terrain.cpp).
void petrol_station(MeshBuilder &mb, MeshBuilder &glass, uint32_t seed);
void station_flag(MeshBuilder &mb); // claimed: a pole on the shop roof with a Sodium flag

// Quiet outpost, unfolded round its truck: each part stands on its own origin on the ground (the mast sections
// and the antenna on their own foot), dp_world_outpost.cpp places and moves them.
constexpr float OUTPOST_MAST_H = 3.4f; // one mast section
void outpost_mast(MeshBuilder &mb, int section); // 0 the thickest
void outpost_antenna(MeshBuilder &mb); // turns on top, looking along -Z
void outpost_tent(MeshBuilder &mb);
void outpost_battery(MeshBuilder &mb);
void outpost_panel(MeshBuilder &mb); // hinge along X at the origin, the panel towards -Z
void outpost_windmill(MeshBuilder &mb); // mast; the rotor hub at OUTPOST_HUB_Y, blades in outpost_rotor
void outpost_rotor(MeshBuilder &mb);
constexpr float OUTPOST_HUB_Y = 4.6f;
void outpost_wire(MeshBuilder &mb, float len, uint32_t seed); // one stretch along X from the origin, ends on two stakes
void outpost_net(MeshBuilder &mb, uint32_t seed); // camouflage netting over the truck, holes and all

// Coal plant, 36 m (X) by 28 m (Z), origin in the middle of the plot (matches plant_building() in terrain.cpp).
constexpr float PLANT_STACK[3] = { -12.0f, 44.0f, 6.0f }; // chimney mouth
constexpr float PLANT_TOWER[3] = { 10.0f, 25.0f, -8.0f }; // cooling tower rim
constexpr float PLANT_LINE_Y = 10.0f; // cables leave the switchyard gantry at this height
void coal_plant(MeshBuilder &mb, MeshBuilder &glass, uint32_t seed);
void mirror(MeshBuilder &mb, bool x, bool z); // turns a finished model over, for CoalPlant::flip_x / flip_y
void coal_plant_lamps(MeshBuilder &mb); // lit windows and yard lamps, shown while it runs

void generator(MeshBuilder &mb);
void battery(MeshBuilder &mb);
void windmill_mast(MeshBuilder &mb, float mast);
void windmill_head(MeshBuilder &mb);
void turbine_tower(MeshBuilder &mb, float mast); // building level 2 windmill
void windmill_blade(MeshBuilder &mb);
void warehouse(MeshBuilder &mb, float W, float H, bool long_x);
void water_tower(MeshBuilder &mb);
void tent(MeshBuilder &mb, float W, float H, float ht = 1.9f); // ht 2.7: building level 1 large tent
void prefab_hut(MeshBuilder &mb, float W, float H); // building level 2 tent
void hand_pump(MeshBuilder &mb);
void water_pump(MeshBuilder &mb);
void farmhouse(MeshBuilder &mb, MeshBuilder &glass, float W, float H);
void pole(MeshBuilder &mb);
void pylon(MeshBuilder &mb, int level, bool lamp = true); // building levels: 1 power pylon, 2 HV pylon
// Balance pass 1: fenced supply yard (W x H metres, gateway on +Z), loads varied by seed.
void supply_depot(MeshBuilder &mb, float W, float H, uint32_t seed);
// Balance pass 2: lattice radio mast with guy wires, loudspeakers and a beacon (1 cell, ~13 m).
void radio_mast(MeshBuilder &mb);

} // namespace bld
} // namespace godot
