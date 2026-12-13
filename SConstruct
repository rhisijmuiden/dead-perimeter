#!/usr/bin/env python
# Dead Perimeter GDExtension build.
#   scons                       -> debug library for the host platform
#   scons target=template_release platform=windows
#   scons core_tests            -> pure C++ unit tests in build/tests/core_tests
import os

ARGUMENTS.setdefault("api_version", "4.8")  # target Godot 4.8 API
env = SConscript("godot-cpp/SConstruct")

env.Append(CPPPATH=["src/", "src/core/"])
core_sources = Glob("src/core/*.cpp")
godot_sources = Glob("src/godot/*.cpp")

lib_name = "game/bin/libdeadperimeter{}{}".format(env["suffix"], env["SHLIBSUFFIX"])
library = env.SharedLibrary(lib_name, source=core_sources + godot_sources)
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
