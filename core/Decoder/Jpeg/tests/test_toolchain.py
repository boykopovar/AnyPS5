import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import unittest


ROOT = pathlib.Path(__file__).resolve().parents[4]
CMAKE = shutil.which("cmake")


class JpegToolchainFixture(unittest.TestCase):
    def build(self, configured=False, launcher=False):
        self.assertIsNotNone(CMAKE, "CMake is required for the external-project fixture")
        with tempfile.TemporaryDirectory(prefix="jpeg toolchain ") as directory:
            root = pathlib.Path(directory)
            source = root / "source"
            jpeg = source / "3rdparty/libjpeg-turbo"
            (jpeg / "src").mkdir(parents=True)
            (source / "3rdparty/stb").mkdir()
            probe = "int jpeg_toolchain_probe(void) { return 123; }\n"
            if configured:
                probe = "#if !defined(ANYPS5_JPEG_TOOLCHAIN_PROBE) || ANYPS5_JPEG_TOOLCHAIN_PROBE != 123\n#error nested JPEG build lost the selected toolchain\n#endif\n" + probe
            (jpeg / "probe.c").write_text(probe)
            if launcher:
                (jpeg / "probe.cpp").write_text("int jpeg_launcher_probe() { return 0; }\n")
            languages = "C CXX" if launcher else "C"
            sources = "probe.c probe.cpp" if launcher else "probe.c"
            (jpeg / "CMakeLists.txt").write_text(f"""cmake_minimum_required(VERSION 3.20)
project(JpegToolchainChild LANGUAGES {languages})
if(CMAKE_C_COMPILER_ID MATCHES "GNU|Clang" AND CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
    set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
    install(FILES ${{CMAKE_BINARY_DIR}}/compile_commands.json DESTINATION .)
endif()
add_library(turbojpeg STATIC {sources})
if(MSVC)
    set_target_properties(turbojpeg PROPERTIES OUTPUT_NAME turbojpeg-static)
endif()
install(TARGETS turbojpeg ARCHIVE DESTINATION lib)
""")
            helper = (ROOT / "core/Decoder/Jpeg/CMakeLists.txt").as_posix()
            (source / "CMakeLists.txt").write_text(f"""cmake_minimum_required(VERSION 3.20)
project(JpegToolchainParent LANGUAGES C CXX)
set(BUILD_TESTING OFF)
add_library(probe_runtime INTERFACE)
include([==[{helper}]==])
add_jpeg_decoder(probe_decoder probe_runtime)
""")
            command = [CMAKE, "-S", str(source), "-B", str(root / "build"), "-DCMAKE_BUILD_TYPE=Release"]
            if configured:
                toolchain = root / "selected toolchain.cmake"
                toolchain.write_text('set(CMAKE_C_FLAGS_INIT "${CMAKE_C_FLAGS_INIT} -DANYPS5_JPEG_TOOLCHAIN_PROBE=123")\n')
                command.append("-DCMAKE_TOOLCHAIN_FILE=" + str(toolchain))
            if launcher:
                wrapper = root / "compiler launcher.py"
                wrapper.write_text(
                    "from pathlib import Path\n"
                    "import subprocess, sys\n"
                    "if sys.argv[1] != 'profile with spaces':\n"
                    "    raise SystemExit('compiler launcher lost its argument')\n"
                    "subprocess.run(sys.argv[3:], check=True)\n"
                    "Path(sys.argv[2]).touch()\n",
                    encoding="utf-8",
                )
                command.extend(("-G", "Ninja"))
                for language in ("C", "CXX"):
                    marker = root / f"{language} marker"
                    arguments = ";".join((pathlib.Path(sys.executable).as_posix(), wrapper.as_posix(),
                                          "profile with spaces", marker.as_posix()))
                    command.append(f"-DCMAKE_{language}_COMPILER_LAUNCHER={arguments}")
            self.run_command(command)
            self.run_command([CMAKE, "--build", str(root / "build"), "--target", "jpeg_turbo_external", "--parallel", "1", "--config", "Release"])
            archives = list((root / "build/libjpeg-turbo/lib").glob("*turbojpeg*"))
            self.assertTrue(archives)
            self.assertTrue(all(path.stat().st_size > 0 for path in archives))
            commands = root / "build/libjpeg-turbo/compile_commands.json"
            if commands.is_file():
                for entry in json.loads(commands.read_text(encoding="utf-8")):
                    self.assertIn("-ffp-contract=off", entry["command"], entry["file"])
            if launcher:
                self.assertTrue((root / "C marker").is_file())
                self.assertTrue((root / "CXX marker").is_file())

    def run_command(self, command):
        result = subprocess.run(command, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        self.assertEqual(result.returncode, 0, " ".join(command) + "\n" + result.stdout[-7000:])


class JpegToolchain(JpegToolchainFixture):
    def test_selected_toolchain_reaches_nested_compilation(self):
        self.build(True)

    def test_native_build_without_toolchain_still_builds(self):
        self.build()


class JpegCompilerLauncher(JpegToolchainFixture):
    @unittest.skipUnless(shutil.which("ninja"), "Ninja is required for compiler launchers")
    def test_compiler_launcher_arguments_reach_nested_compilation(self):
        self.build(launcher=True)


if __name__ == "__main__":
    unittest.main()
