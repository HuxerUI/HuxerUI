"""Tests for assembling cross-platform target artifacts into host SDK archives."""

import importlib.util
import io
import json
from pathlib import Path
import tarfile
import tempfile
import unittest
import zipfile


SOURCE = Path(__file__).resolve().parents[2]
SPEC = importlib.util.spec_from_file_location(
    "assemble_sdk_archives", SOURCE / ".github/workflows/scripts/assemble_sdk_archives.py"
)
assembler = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(assembler)


def make_aar(path: Path, entries: dict[str, bytes]) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(path, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        for name, data in entries.items():
            archive.writestr(name, data)


def make_har(path: Path, entries: dict[str, bytes]) -> None:
    with tarfile.open(path, "w:gz") as archive:
        for name, data in entries.items():
            entry = tarfile.TarInfo(f"package/{name}")
            entry.size = len(data)
            archive.addfile(entry, io.BytesIO(data))


def populate_platform_artifacts(root: Path, emscripten_version: str) -> None:
    make_aar(root / "android/HuxerUI.aar", {"classes.jar": b"jar", "AndroidManifest.xml": b"<manifest/>"})
    for rel in (
        "android/arm64-v8a/libhuxerui_static.a",
        "android/arm64-v8a/libhuxerui_testing.a",
        "android/x86_64/libhuxerui_static.a",
        "android/x86_64/libhuxerui_testing.a",
        "ohos/arm64-v8a/libhuxerui_static.a",
        "ohos/arm64-v8a/libhuxerui_testing.a",
        "ohos/x86_64/libhuxerui_static.a",
        "ohos/x86_64/libhuxerui_testing.a",
        f"web/emscripten-{emscripten_version}/libhuxerui.a",
        f"web/emscripten-{emscripten_version}/libhuxerui_testing.a",
        "ios/HuxerUI.xcframework/Info.plist",
        "ios/HuxerUI.xcframework/ios-arm64/Headers/module.modulemap",
        "ios/HuxerUI.xcframework/ios-arm64/Headers/huxerui/data.h",
        "ios/HuxerUI.xcframework/ios-arm64/Headers/huxerui/huxerui.h",
        "ios/HuxerUI.xcframework/ios-arm64/libhuxerui_static.a",
        "ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/module.modulemap",
        "ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/huxerui/data.h",
        "ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/huxerui/huxerui.h",
        "ios/HuxerUI.xcframework/ios-arm64_x86_64-simulator/libhuxerui_static.a",
        "ios/HuxerUITesting.xcframework/Info.plist",
        "ios/HuxerUITesting.xcframework/ios-arm64/libhuxerui_testing.a",
        "ios/HuxerUITesting.xcframework/ios-arm64_x86_64-simulator/libhuxerui_testing.a",
    ):
        target = root / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(b"artifact")


def render_config_cmake(emscripten_version: str, win7: bool = False) -> str:
    template = (SOURCE / "cmake/HuxerUIConfig.cmake.in").read_text(encoding="utf-8")
    package_init = "\n".join([
        'get_filename_component(PACKAGE_PREFIX_DIR "${CMAKE_CURRENT_LIST_DIR}/../../../" ABSOLUTE)',
        "macro(set_and_check _var _file)",
        "  set(${_var} \"${_file}\")",
        "  if(NOT EXISTS \"${_file}\")",
        "    message(FATAL_ERROR \"File or directory ${_file} referenced by variable ${_var} does not exist !\")",
        "  endif()",
        "endmacro()",
        "macro(check_required_components _NAME)",
        "endmacro()",
    ])
    return (
        template.replace("@PACKAGE_INIT@", package_init)
        .replace("@CMAKE_INSTALL_DATADIR@", "share")
        .replace("@CMAKE_INSTALL_INCLUDEDIR@", "include")
        .replace("@HUXERUI_BUILD_SHARED@", "OFF" if win7 else "ON")
        .replace("@HUXERUI_BUILD_STATIC@", "ON")
        .replace("@HUXERUI_SDK_WINDOWS_7_COMPAT@", "ON" if win7 else "OFF")
        .replace("@HUXERUI_SDK_STATIC_CRT@", "ON" if win7 else "OFF")
        .replace("@HUXERUI_SDK_WIN7_THUNKS_INSTALLED@", "ON" if win7 else "OFF")
        .replace("@CMAKE_SIZEOF_VOID_P@", "8")
        .replace("@HUXERUI_WEB_EMSCRIPTEN_VERSION@", emscripten_version)
    )


def build_host_archive(
    output_dir: Path,
    version: str,
    host: str,
    arch: str,
    extension: str,
    emscripten_version: str,
    include_testing_export: bool = True,
) -> Path:
    top = f"huxerui-sdk-{version}-{host}-{arch}"
    archive_path = output_dir / f"{top}.{extension}"

    win7 = host == "windows-win7"
    cmake_files = {
        "lib/cmake/HuxerUI/HuxerUIConfig.cmake": render_config_cmake(emscripten_version, win7=win7).encode("utf-8"),
        "lib/cmake/HuxerUI/HuxerUIApp.cmake": (SOURCE / "cmake/HuxerUIApp.cmake").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUICodegen.cmake": (SOURCE / "cmake/HuxerUICodegen.cmake").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUILibraries.cmake": (SOURCE / "cmake/HuxerUILibraries.cmake").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIOptimization.cmake": (SOURCE / "cmake/HuxerUIOptimization.cmake").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIResourceBuild.cmake": (SOURCE / "cmake/HuxerUIResourceBuild.cmake").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIResources.cmake": (SOURCE / "cmake/HuxerUIResources.cmake").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIRuntimeDependencies.cmake": (
            SOURCE / "cmake/HuxerUIRuntimeDependencies.cmake"
        ).read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIGenerateWixPayloads.cmake": (
            SOURCE / "cmake/HuxerUIGenerateWixPayloads.cmake"
        ).read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIWindowsInstaller.cmake": (
            SOURCE / "cmake/HuxerUIWindowsInstaller.cmake"
        ).read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIAndroid.exports": (SOURCE / "cmake/HuxerUIAndroid.exports").read_bytes(),
        "lib/cmake/HuxerUI/HuxerUIWebPlatformRegistry.js": b"// web registry\n",
        "lib/cmake/HuxerUI/HuxerUIWebFileSystem.js": b"// web fs\n",
        "include/huxerui/huxerui.h": b"#pragma once\n",
        "share/huxerui/resources/huxerui/resources.bin": b"res",
    }
    if include_testing_export:
        cmake_files["lib/cmake/HuxerUI/HuxerUITestingTargets.cmake"] = b"# testing targets\n"
    if win7:
        cmake_files["share/huxerui/sdk-variant.txt"] = f"windows-win7-{arch}\n".encode("utf-8")
        cmake_files["share/huxerui/platform/windows-win7/YY_Thunks_for_Win7.obj"] = b"COFF"

    if extension == "zip":
        with zipfile.ZipFile(archive_path, "w", compression=zipfile.ZIP_DEFLATED) as zf:
            zf.writestr(f"{top}/bin/huxerui.exe", b"MZ")
            for rel, data in cmake_files.items():
                zf.writestr(f"{top}/{rel}", data)
    else:
        with tarfile.open(archive_path, "w:gz") as tf:
            cli_info = tarfile.TarInfo(f"{top}/bin/huxerui")
            cli_info.mode = 0o755
            cli_bytes = b"#!/bin/sh\necho huxerui\n"
            cli_info.size = len(cli_bytes)
            tf.addfile(cli_info, io.BytesIO(cli_bytes))

            link_info = tarfile.TarInfo(f"{top}/bin/huxerui-link")
            link_info.type = tarfile.SYMTYPE
            link_info.linkname = "huxerui"
            tf.addfile(link_info)

            for rel, data in cmake_files.items():
                info = tarfile.TarInfo(f"{top}/{rel}")
                info.mode = 0o644
                info.size = len(data)
                tf.addfile(info, io.BytesIO(data))

    assembler.write_checksum(archive_path)
    return archive_path


class AssembleSdkArchivesTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory(prefix="huxerui-assemble-sdk-test-")
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.version = "0.6.1"
        self.emscripten_version = assembler.read_emscripten_version(SOURCE)
        self.host_dir = self.root / "host"
        self.platform_dir = self.root / "platform"
        self.output_dir = self.root / "output"
        self.host_dir.mkdir()
        populate_platform_artifacts(self.platform_dir, self.emscripten_version)
        self.har = self.platform_dir / "ohos/huxerui.har"
        self.har_entries = {
            "oh-package.json5": json.dumps({
                "name": "@huxerui/huxerui", "version": self.version, "compatibleSdkVersion": 22, "types": "Index.d.ets",
            }).encode(),
            "Index.d.ets": b"types",
            "ets/modules.abc": b"bytecode",
        }
        make_har(self.har, self.har_entries)

    def test_assembles_and_validates_all_sdk_archives(self):
        for host, arch, ext in assembler.EXPECTED_HOST_TARGETS:
            build_host_archive(
                self.host_dir,
                self.version,
                host,
                arch,
                ext,
                self.emscripten_version,
                include_testing_export=(host != "android"),
            )

        outputs = assembler.assemble_all(
            source_dir=SOURCE,
            version=self.version,
            host_archives_dir=self.host_dir,
            platform_artifacts_dir=self.platform_dir,
            output_dir=self.output_dir,
        )
        self.assertEqual(len(outputs), len(assembler.EXPECTED_HOST_TARGETS))

        # Verify executable permissions and symlinks survive tar.gz repacking.
        macos_archive = self.output_dir / f"huxerui-sdk-{self.version}-macos-arm64.tar.gz"
        with tarfile.open(macos_archive, "r:gz") as tf:
            cli_member = tf.getmember(f"huxerui-sdk-{self.version}-macos-arm64/bin/huxerui")
            self.assertEqual(cli_member.mode & 0o777, 0o755)
            link_member = tf.getmember(f"huxerui-sdk-{self.version}-macos-arm64/bin/huxerui-link")
            self.assertTrue(link_member.issym())
            self.assertEqual(link_member.linkname, "huxerui")
            names = set(tf.getnames())
            self.assertIn(
                f"huxerui-sdk-{self.version}-macos-arm64/share/huxerui/platform/ios/HuxerUI.xcframework/Info.plist",
                names,
            )

        # Verify Windows zip has Android, HarmonyOS, and Web artifacts and no iOS directory.
        win_archive = self.output_dir / f"huxerui-sdk-{self.version}-windows-x86_64.zip"
        with zipfile.ZipFile(win_archive, "r") as zf:
            names = set(zf.namelist())
            self.assertIn(
                f"huxerui-sdk-{self.version}-windows-x86_64/share/huxerui/platform/android/HuxerUI.aar",
                names,
            )
            self.assertFalse(any("/platform/ios/" in name for name in names))

        win7_archive = self.output_dir / f"huxerui-sdk-{self.version}-windows-win7-x86_64.zip"
        with zipfile.ZipFile(win7_archive, "r") as zf:
            names = set(zf.namelist())
            self.assertIn(
                f"huxerui-sdk-{self.version}-windows-win7-x86_64/share/huxerui/platform/android/HuxerUI.aar",
                names,
            )
            self.assertIn(
                f"huxerui-sdk-{self.version}-windows-win7-x86_64/share/huxerui/platform/windows-win7/YY_Thunks_for_Win7.obj",
                names,
            )
            self.assertIn(
                f"huxerui-sdk-{self.version}-windows-win7-x86_64/share/huxerui/sdk-variant.txt",
                names,
            )
            self.assertFalse(any("/platform/ios/" in name for name in names))

        for archive in outputs:
            assembler.verify_checksum(archive)

    def test_rejects_missing_ohos_testing_libraries_before_and_after_assembly(self):
        host = build_host_archive(self.host_dir, self.version, "windows", "x86_64", "zip", self.emscripten_version)
        trees = assembler.collect_platform_trees(self.platform_dir, self.emscripten_version, "windows")
        archive = self.root / "assembled.zip"
        for abi in ("arm64-v8a", "x86_64"):
            with self.subTest(abi=abi):
                library = self.platform_dir / "ohos" / abi / "libhuxerui_testing.a"
                library.unlink()
                with self.assertRaisesRegex(RuntimeError, "libhuxerui_testing"):
                    assembler.validate_platform_artifacts(self.platform_dir, self.emscripten_version, self.version)
                assembler.merge_zip_archive(host, archive, host.stem, trees)
                with self.assertRaisesRegex(RuntimeError, "libhuxerui_testing"):
                    assembler.validate_assembled_archive(archive, host.stem, "windows", self.emscripten_version, "cmake")
                library.write_bytes(b"artifact")

    def test_rejects_invalid_ohos_har(self):
        for entry in ("Index.d.ets", "ets/modules.abc", "libs/libapp.so", "libs/libcore.a"):
            with self.subTest(entry=entry):
                entries = self.har_entries.copy()
                if entry in entries:
                    del entries[entry]
                else:
                    entries[entry] = b"unexpected"
                make_har(self.har, entries)
                with self.assertRaisesRegex(RuntimeError, entry):
                    assembler.validate_platform_artifacts(self.platform_dir, self.emscripten_version, self.version)

        for field in ("name", "version", "compatibleSdkVersion", "types"):
            with self.subTest(field=field):
                manifest = json.loads(self.har_entries["oh-package.json5"])
                manifest[field] = "mismatch"
                make_har(self.har, {**self.har_entries, "oh-package.json5": json.dumps(manifest).encode()})
                with self.assertRaisesRegex(RuntimeError, field):
                    assembler.validate_platform_artifacts(self.platform_dir, self.emscripten_version, self.version)

    def test_rejects_native_entries_in_android_aar(self):
        make_aar(self.platform_dir / "android/HuxerUI.aar", {"classes.jar": b"jar", "jni/arm64-v8a/libx.so": b"elf"})
        with self.assertRaisesRegex(RuntimeError, "Java-only"):
            assembler.validate_platform_artifacts(self.platform_dir, self.emscripten_version, self.version)

    def test_rejects_unexpected_android_shared_library(self):
        (self.platform_dir / "android/arm64-v8a/libhuxerui.so").write_bytes(b"elf")
        with self.assertRaisesRegex(RuntimeError, "Unexpected Android shared"):
            assembler.validate_platform_artifacts(self.platform_dir, self.emscripten_version, self.version)

    def test_rejects_corrupted_host_checksum(self):
        archive = build_host_archive(
            self.host_dir, self.version, "linux", "x86_64", "tar.gz", self.emscripten_version
        )
        archive.with_name(archive.name + ".sha256").write_text("0" * 64 + f"  {archive.name}\n", encoding="utf-8")
        with self.assertRaisesRegex(RuntimeError, "Checksum mismatch"):
            assembler.assemble_all(
                source_dir=SOURCE,
                version=self.version,
                host_archives_dir=self.host_dir,
                platform_artifacts_dir=self.platform_dir,
                output_dir=self.output_dir,
                targets=(("linux", "x86_64", "tar.gz"),),
            )


if __name__ == "__main__":
    unittest.main()
