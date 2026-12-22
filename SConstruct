#!/usr/bin/env python
# Dead Perimeter GDExtension build.
#   scons                       -> debug library for the host platform
#   scons target=template_release platform=windows
#   scons core_tests            -> pure C++ unit tests in build/tests/core_tests
import os

ARGUMENTS.setdefault("api_version", "4.8")  # target Godot 4.8 API
env = SConscript("godot-cpp/SConstruct")

# VERSION -> build/gen/dp_version.h (DPWorld.get_version()). Rewritten only when it changes.
with open("VERSION") as f:
    dp_version = f.read().strip()
gen_dir = os.path.join("build", "gen")
os.makedirs(gen_dir, exist_ok=True)
version_header = os.path.join(gen_dir, "dp_version.h")
version_text = '#pragma once\n#define DP_VERSION "{}"\n'.format(dp_version.replace('"', ""))
old_text = open(version_header).read() if os.path.exists(version_header) else ""
if old_text != version_text:
    with open(version_header, "w") as f:
        f.write(version_text)

env = env.Clone()  # our flags only, not godot-cpp's
env.Append(CPPPATH=["src/", "src/core/", gen_dir])
if env.get("is_msvc", False):
    env.Append(CCFLAGS=["/W3"])
else:
    # Treat godot-cpp headers as system headers so -Wextra only reports our code.
    sys_paths = [p for p in env["CPPPATH"] if "godot-cpp" in str(p)]
    env["CPPPATH"] = [p for p in env["CPPPATH"] if p not in sys_paths]
    for p in sys_paths:
        env.Append(CCFLAGS=["-isystem", Dir(p).abspath if isinstance(p, str) else p.abspath])
    env.Append(CCFLAGS=["-Wall", "-Wextra"])
core_sources = Glob("src/core/*.cpp")
godot_sources = Glob("src/godot/*.cpp")

lib_name = "game/bin/libdeadperimeter{}{}".format(env["suffix"], env["SHLIBSUFFIX"])
godot_objs = [env.SharedObject(s) for s in godot_sources]
# Our Godot sources include godot-cpp's GENERATED headers (gen/include/...). SCons only sees that
# dependency once the headers exist, so with generate_bindings=yes and -j4 a cached object hit elsewhere
# could let src/godot/*.cpp compile before the bindings were written ("object.hpp: No such file",
# CI 2026-12-22). One generated header is enough: the bindings builder writes all of them at once.
env.Depends(godot_objs, env.File("godot-cpp/gen/include/godot_cpp/classes/object.hpp"))
library = env.SharedLibrary(lib_name, source=core_sources + godot_objs)
Default(library)

# Pure C++ unit tests for src/core (no Godot needed).
test_env = Environment(ENV=os.environ)
if test_env["PLATFORM"] == "win32":
    test_env.Append(CXXFLAGS=["/std:c++17", "/EHsc", "/O2"])
else:
    test_env.Append(CXXFLAGS=["-std=c++17", "-O2", "-Wall", "-Wextra"])
test_env.Append(CPPPATH=["src/core/", "third_party/"])
core_objs = [test_env.Object("build/tests/" + os.path.basename(str(s)).replace(".cpp", ""), s) for s in core_sources]
tests = test_env.Program("build/tests/core_tests", Glob("tests/core/*.cpp") + core_objs)
Alias("core_tests", tests)

# Core benchmark (not part of the test run): scons core_bench && ./build/tests/core_bench [seconds]
bench = test_env.Program("build/tests/core_bench", ["tests/bench/bench_sim.cpp"] + core_objs)
Alias("core_bench", bench)
