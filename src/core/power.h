// Power network: generators and poles carry power; consumers connect to a nearby pole/generator.
#pragma once

#include <vector>

namespace dp {

constexpr float POLE_REACH = 12.0f; // metres

enum class PowerRole { Generator, Pole, Consumer };

struct PowerNode {
	float x = 0.0f, y = 0.0f;
	PowerRole role = PowerRole::Pole;
	bool source_active = true; // generator: has fuel
	bool connected = false; // output
	int parent = -1; // output: node this one connects through (for drawing links)
	int grid = -1; // output: connected grid id (0..n-1), -1 when not connected
};

struct PowerLink {
	int a = 0, b = 0;
	bool powered = false;
};

// Marks nodes reachable from an active generator. Poles chain to poles/generators within reach;
// consumers attach to the nearest connected pole or generator within reach.
// Connected nodes get a grid id: one per group of carriers within reach of each other (consumers
// take their carrier's grid).
// Returns links for drawing (all carrier pairs within reach, sources included, + consumer attachments).
std::vector<PowerLink> compute_power(std::vector<PowerNode> &nodes, float reach = POLE_REACH);

} // namespace dp
