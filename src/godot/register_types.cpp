// GDExtension entry point (see game/bin/deadperimeter.gdextension).
#include <gdextension_interface.h>

#include <godot_cpp/core/class_db.hpp>
#include <godot_cpp/core/defs.hpp>
#include <godot_cpp/godot.hpp>

#include "dp_people.h"
#include "dp_world.h"

using namespace godot;

static void initialize_deadperimeter(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_CLASS(DPWorld);
}

static void uninitialize_deadperimeter(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		people::walker_anim_release();
		people::soldier_anim_release();
		people::human_anim_release();
	}
}

extern "C" {
GDExtensionBool GDE_EXPORT deadperimeter_library_init(GDExtensionInterfaceGetProcAddress p_get_proc_address,
		GDExtensionClassLibraryPtr p_library, GDExtensionInitialization *r_initialization) {
	GDExtensionBinding::InitObject init_obj(p_get_proc_address, p_library, r_initialization);
	init_obj.register_initializer(initialize_deadperimeter);
	init_obj.register_terminator(uninitialize_deadperimeter);
	init_obj.set_minimum_library_initialization_level(MODULE_INITIALIZATION_LEVEL_SCENE);
	return init_obj.init();
}
}
