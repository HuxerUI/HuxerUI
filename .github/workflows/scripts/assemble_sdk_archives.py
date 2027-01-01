#!/usr/bin/env python3
"""Assemble cross-platform target artifacts into host HuxerUI SDK archives and validate them."""

from __future__ import annotations

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile


EXPECTED_HOST_TARGETS: tuple[tuple[str, str, str], ...] = (
    ("windows", "x86_64", "zip"),
    ("windows-win7", "x86_64", "zip"),
    ("macos", "arm64", "tar.gz"),
    ("macos", "x86_64", "tar.gz"),
    ("linux", "x86_64", "tar.gz"),
    ("linux", "aarch64", "tar.gz"),
    ("android", "arm64-v8a", "tar.gz"),
)

OHOS_ARTIFACTS = (
    "huxerui.har",
    "arm64-v8a/libhuxerui_static.a",
    "arm64-v8a/libhuxerui_testing.a",
    "x86_64/libhuxerui_static.a",
    "x86_64/libhuxerui_testing.a",
)


def read_emscripten_version(source_dir: Path) -> str:
    sdk_cmake = (source_dir / "cmake" / "HuxerUISdk.cmake").read_text(encoding="utf-8")
    match = re.search(r'^set\(HUXERUI_WEB_EMSCRIPTEN_VERSION "([^"]+)"', sdk_cmake, re.MULTILINE)
    if not match:
        raise RuntimeError("HuxerUI Emscripten version was not found in cmake/HuxerUISdk.cmake")
    return match.group(1)


def sha256_file(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for chunk in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def verify_checksum(archive_path: Path) -> None:
    checksum_path = archive_path.with_name(archive_path.name + ".sha256")
    if not checksum_path.is_file():
        raise RuntimeError(f"Missing checksum file: {checksum_path}")
    expected = f"{sha256_file(archive_path)}  {archive_path.name}"
    actual = checksum_path.read_text(encoding="utf-8").strip()
    if actual != expected:
        raise RuntimeError(f"Checksum mismatch for {archive_path.name}: expected '{expected}', got '{actual}'")


def write_checksum(archive_path: Path) -> Path:
    checksum_path = archive_path.with_name(archive_path.name + ".sha256")
    checksum_path.write_text(f"{sha256_file(archive_path)}  {archive_path.name}\n", encoding="utf-8")
    return checksum_path


def validate_ohos_har(path: Path, version: str) -> None:
    with tarfile.open(path) as har:
        files = {entry.name for entry in har if entry.isfile() and entry.size}
        for entry in ("package/oh-package.json5", "package/Index.d.ets", "package/ets/modules.abc"):
            if entry not in files:
                raise RuntimeError(f"HarmonyOS HAR is missing {entry}")
        for entry in har.getnames():
            if entry.endswith((".so", ".a")):
                raise RuntimeError(f"HarmonyOS HAR must not include native libraries: {entry}")

        # Hvigor emits JSON for the packaged bytecode HAR, even though the source manifest is JSON5.
        manifest = json.load(har.extractfile("package/oh-package.json5"))
        expected = {"name": "@huxerui/huxerui", "version": version, "compatibleSdkVersion": 22, "types": "Index.d.ets"}
        for field, value in expected.items():
            if manifest.get(field) != value:
                raise RuntimeError(f"HarmonyOS HAR {field}: expected {value}, found {manifest.get(field)}")


def validate_platform_artifacts(artifacts_dir: Path, emscripten_version: str, version: str) -> None:
    android_root = artifacts_dir / "android"
    web_root = artifacts_dir / "web" / f"emscripten-{emscripten_version}"
    ios_framework = artifacts_dir / "ios" / "HuxerUI.xcframework"
    ios_testing_framework = artifacts_dir / "ios" / "HuxerUITesting.xcframework"

    required_files = [
        android_root / "HuxerUI.aar",
        android_root / "arm64-v8a" / "libhuxerui_static.a",
        android_root / "x86_64" / "libhuxerui_static.a",
        android_root / "arm64-v8a" / "libhuxerui_testing.a",
        android_root / "x86_64" / "libhuxerui_testing.a",
        *(artifacts_dir / "ohos" / path for path in OHOS_ARTIFACTS),
        web_root / "libhuxerui.a",
        web_root / "libhuxerui_testing.a",
        ios_framework / "Info.plist",
        ios_framework / "ios-arm64" / "Headers" / "module.modulemap",
        ios_framework / "ios-arm64" / "Headers" / "huxerui" / "data.h",
        ios_framework / "ios-arm64" / "Headers" / "huxerui" / "huxerui.h",
        ios_framework / "ios-arm64" / "libhuxerui_static.a",
        ios_framework / "ios-arm64_x86_64-simulator" / "Headers" / "module.modulemap",
        ios_framework / "ios-arm64_x86_64-simulator" / "Headers" / "huxerui" / "data.h",
        ios_framework / "ios-arm64_x86_64-simulator" / "Headers" / "huxerui" / "huxerui.h",
        ios_framework / "ios-arm64_x86_64-simulator" / "libhuxerui_static.a",
    ]
    if ios_testing_framework.exists():
        required_files.extend([
            ios_testing_framework / "ios-arm64" / "libhuxerui_testing.a",
            ios_testing_framework / "ios-arm64_x86_64-simulator" / "libhuxerui_testing.a",
        ])

    for path in required_files:
        if not path.is_file():
            raise RuntimeError(f"HuxerUI SDK platform artifact is missing: {path}")

    validate_ohos_har(artifacts_dir / "ohos/huxerui.har", version)

    for unexpected in (
        android_root / "arm64-v8a" / "libhuxerui.so",
        android_root / "x86_64" / "libhuxerui.so",
    ):
        if unexpected.exists():
            raise RuntimeError(f"Unexpected Android shared framework artifact: {unexpected}")

    smoke_libs = list(android_root.rglob("*smoke*.so"))
    if smoke_libs:
        raise RuntimeError(f"Android artifacts must not contain smoke libraries: {smoke_libs}")

    with zipfile.ZipFile(android_root / "HuxerUI.aar", "r") as aar:
        for entry in aar.namelist():
            if entry.startswith(("jni/", "prefab/")):
                raise RuntimeError(f"SDK Android AAR must be Java-only; found {entry}")


def collect_platform_trees(
    artifacts_dir: Path, emscripten_version: str, host_platform: str
) -> list[tuple[Path, str]]:
    trees: list[tuple[Path, str]] = [
        (artifacts_dir / "android", "share/huxerui/platform/android"),
        (
            artifacts_dir / "web" / f"emscripten-{emscripten_version}",
            f"share/huxerui/platform/web/emscripten-{emscripten_version}",
        ),
    ]
    if host_platform != "android":
        trees.append((artifacts_dir / "ohos", "share/huxerui/platform/ohos"))
    if host_platform == "macos":
        trees.append((artifacts_dir / "ios" / "HuxerUI.xcframework", "share/huxerui/platform/ios/HuxerUI.xcframework"))
        testing_xcframework = artifacts_dir / "ios" / "HuxerUITesting.xcframework"
        if testing_xcframework.exists():
            trees.append((testing_xcframework, "share/huxerui/platform/ios/HuxerUITesting.xcframework"))
    return trees


def walk_tree_entries(source_root: Path, archive_prefix: str) -> list[tuple[Path, str]]:
    resolved_root = source_root.resolve()
    entries: list[tuple[Path, str]] = []
    for root, dirs, files in os.walk(source_root, followlinks=False):
        dirs.sort()
        files.sort()
        root_path = Path(root)
        rel_root = root_path.relative_to(source_root)
        for name in files:
            item = root_path / name
            if item.is_symlink():
                target = item.resolve()
                if not target.is_relative_to(resolved_root):
                    raise RuntimeError(f"Platform artifact symlink escapes artifact root: {item} -> {target}")
            rel = (rel_root / name).as_posix()
            entries.append((item, f"{archive_prefix}/{rel}"))
        for name in dirs:
            item = root_path / name
            if item.is_symlink():
                target = item.resolve()
                if not target.is_relative_to(resolved_root):
                    raise RuntimeError(f"Platform artifact symlink escapes artifact root: {item} -> {target}")
                rel = (rel_root / name).as_posix()
                entries.append((item, f"{archive_prefix}/{rel}"))
    return entries


def merge_zip_archive(
    input_archive: Path,
    output_archive: Path,
    top_dir: str,
    trees: list[tuple[Path, str]],
) -> None:
    # Only reject overlaps with assembled cross-platform trees so host-owned files under
    # share/huxerui/platform/ (such as windows-win7/YY_Thunks_for_Win7.obj) are preserved.
    managed_prefixes = tuple(f"{top_dir}/{rel_prefix}/" for _, rel_prefix in trees)
    with zipfile.ZipFile(input_archive, "r") as reader:
        for name in reader.namelist():
            if name.startswith(managed_prefixes):
                raise RuntimeError(f"Host archive already contains platform artifacts: {name}")

    shutil.copy2(input_archive, output_archive)
    with zipfile.ZipFile(output_archive, "a", compression=zipfile.ZIP_DEFLATED) as writer:
        for source_root, rel_prefix in trees:
            for item, rel_arc in walk_tree_entries(source_root, f"{top_dir}/{rel_prefix}"):
                if item.is_symlink():
                    raise RuntimeError(f"Windows ZIP archive does not support symlink platform artifact: {item}")
                writer.write(item, arcname=rel_arc)


def merge_tar_gz_archive(
    input_archive: Path,
    output_archive: Path,
    top_dir: str,
    trees: list[tuple[Path, str]],
) -> None:
    platform_prefix = f"{top_dir}/share/huxerui/platform/"
    with (
        tarfile.open(input_archive, "r:gz") as reader,
        tarfile.open(output_archive, "w:gz", compresslevel=6) as writer,
    ):
        for member in reader.getmembers():
            normalized = member.name.lstrip("./")
            if normalized.startswith(platform_prefix):
                raise RuntimeError(f"Host archive already contains platform artifacts: {member.name}")
            if member.isfile():
                extracted = reader.extractfile(member)
                writer.addfile(member, extracted)
            else:
                writer.addfile(member)

        for source_root, rel_prefix in trees:
            for item, rel_arc in walk_tree_entries(source_root, f"{top_dir}/{rel_prefix}"):
                info = writer.gettarinfo(str(item), arcname=rel_arc)
                if info.isfile():
                    with item.open("rb") as handle:
                        writer.addfile(info, handle)
                else:
                    writer.addfile(info)


def extract_archive(archive_path: Path, destination: Path) -> None:
    if archive_path.suffix == ".zip":
        with zipfile.ZipFile(archive_path, "r") as reader:
            reader.extractall(destination)
    else:
        with tarfile.open(archive_path, "r:gz") as reader:
            if sys.version_info >= (3, 12):
                reader.extractall(destination, filter="tar")
            else:
                reader.extractall(destination)


def validate_assembled_archive(
    archive_path: Path,
    top_dir: str,
    host_platform: str,
    emscripten_version: str,
    cmake_command: str,
) -> None:
    with tempfile.TemporaryDirectory(prefix="huxerui-assembled-check-") as temp_dir:
        temp_root = Path(temp_dir)
        extract_dir = temp_root / "extract"
        extract_dir.mkdir()
        extract_archive(archive_path, extract_dir)

        sdk_root = extract_dir / top_dir
        if not sdk_root.is_dir():
            raise RuntimeError(f"Assembled archive missing top-level directory {top_dir}")

        required = [
            sdk_root / "share/huxerui/platform/android/HuxerUI.aar",
            sdk_root / "share/huxerui/platform/android/arm64-v8a/libhuxerui_static.a",
            sdk_root / "share/huxerui/platform/android/x86_64/libhuxerui_static.a",
            sdk_root / f"share/huxerui/platform/web/emscripten-{emscripten_version}/libhuxerui.a",
        ]
        if host_platform != "android":
            ohos_dir = sdk_root / "share/huxerui/platform/ohos"
            required.extend(ohos_dir / path for path in OHOS_ARTIFACTS)
        has_testing_export = any(sdk_root.glob("*/cmake/HuxerUI/HuxerUITestingTargets.cmake"))
        if has_testing_export:
            required.extend([
                sdk_root / "share/huxerui/platform/android/arm64-v8a/libhuxerui_testing.a",
                sdk_root / "share/huxerui/platform/android/x86_64/libhuxerui_testing.a",
                sdk_root / f"share/huxerui/platform/web/emscripten-{emscripten_version}/libhuxerui_testing.a",
            ])

        ios_dir = sdk_root / "share/huxerui/platform/ios"
        if host_platform == "windows-win7":
            required.extend([
                sdk_root / "share/huxerui/sdk-variant.txt",
                sdk_root / "share/huxerui/platform/windows-win7/YY_Thunks_for_Win7.obj",
            ])
        if host_platform == "macos":
            required.extend([
                ios_dir / "HuxerUI.xcframework/Info.plist",
                ios_dir / "HuxerUI.xcframework/ios-arm64/Headers/huxerui/data.h",
                ios_dir / "HuxerUI.xcframework/ios-arm64/Headers/huxerui/huxerui.h",
                ios_dir / "HuxerUI.xcframework/ios-arm64/libhuxerui_static.a",
                ios_dir / "HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/huxerui/data.h",
                ios_dir / "HuxerUI.xcframework/ios-arm64_x86_64-simulator/Headers/huxerui/huxerui.h",
                ios_dir / "HuxerUI.xcframework/ios-arm64_x86_64-simulator/libhuxerui_static.a",
            ])
            if has_testing_export and (ios_dir / "HuxerUITesting.xcframework").exists():
                required.extend([
                    ios_dir / "HuxerUITesting.xcframework/ios-arm64/libhuxerui_testing.a",
                    ios_dir / "HuxerUITesting.xcframework/ios-arm64_x86_64-simulator/libhuxerui_testing.a",
                ])
        elif ios_dir.exists():
            raise RuntimeError(f"Non-macOS SDK archive {archive_path.name} contains iOS artifacts")

        for path in required:
            if not path.is_file():
                raise RuntimeError(f"Assembled SDK archive {archive_path.name} is missing {path.relative_to(sdk_root)}")

        # Validate CMake package consumption for cross-target platforms using LANGUAGES NONE.
        consumers: list[tuple[str, str, str, str]] = [
            (
                "android",
                "set(ANDROID TRUE)\nset(ANDROID_ABI arm64-v8a)",
                'if (NOT TARGET HuxerUI::huxerui_static)\n  message(FATAL_ERROR "Android SDK is missing HuxerUI::huxerui_static")\nendif ()',
                (sdk_root / "share/huxerui/platform/android/arm64-v8a/libhuxerui_static.a").resolve().as_posix(),
            ),
            (
                "web",
                "set(EMSCRIPTEN TRUE)\nset(CMAKE_SIZEOF_VOID_P 4)",
                "",
                (sdk_root / f"share/huxerui/platform/web/emscripten-{emscripten_version}/libhuxerui.a")
                .resolve()
                .as_posix(),
            ),
        ]
        if host_platform != "android":
            for abi in ("arm64-v8a", "x86_64"):
                abi_dir = (ohos_dir / abi).resolve().as_posix()
                consumers.append((
                    f"ohos-{abi}",
                    f"set(CMAKE_SYSTEM_NAME OHOS)\nset(OHOS_ARCH {abi})",
                    "\n".join([
                        "find_package(HuxerUI CONFIG REQUIRED COMPONENTS static testing)",
                        "get_target_property(core HuxerUI::huxerui_static IMPORTED_LOCATION)",
                        "get_target_property(testing HuxerUI::testing IMPORTED_LOCATION)",
                        "get_target_property(link HuxerUI::testing INTERFACE_LINK_LIBRARIES)",
                        f'if (NOT core STREQUAL "{abi_dir}/libhuxerui_static.a" OR',
                        f'    NOT testing STREQUAL "{abi_dir}/libhuxerui_testing.a" OR',
                        '    NOT link STREQUAL "HuxerUI::huxerui_static")',
                        f'  message(FATAL_ERROR "Unexpected HarmonyOS SDK targets for {abi}")',
                        "endif ()",
                    ]),
                    f"{abi_dir}/libhuxerui_static.a",
                ))
        if host_platform == "macos":
            consumers.extend([
                (
                    "ios-device",
                    "set(IOS TRUE)\nset(CMAKE_OSX_SYSROOT iphoneos)",
                    'if (NOT TARGET HuxerUI::huxerui_static)\n  message(FATAL_ERROR "iOS SDK does not expose HuxerUI::huxerui_static")\nendif ()',
                    (ios_dir / "HuxerUI.xcframework/ios-arm64/libhuxerui_static.a").resolve().as_posix(),
                ),
                (
                    "ios-simulator",
                    "set(IOS TRUE)\nset(CMAKE_OSX_SYSROOT iphonesimulator)",
                    'if (NOT TARGET HuxerUI::huxerui_static)\n  message(FATAL_ERROR "iOS SDK does not expose HuxerUI::huxerui_static")\nendif ()',
                    (ios_dir / "HuxerUI.xcframework/ios-arm64_x86_64-simulator/libhuxerui_static.a")
                    .resolve()
                    .as_posix(),
                ),
            ])

        sdk_root_cmake = sdk_root.resolve().as_posix()
        for consumer_name, platform_cfg, extra_assert, expected_lib in consumers:
            consumer_src = temp_root / f"{consumer_name}-src"
            consumer_build = temp_root / f"{consumer_name}-build"
            consumer_src.mkdir()
            (consumer_src / "CMakeLists.txt").write_text(
                "\n".join([
                    "cmake_minimum_required(VERSION 3.20)",
                    "project(HuxerUITargetSdkConsumer LANGUAGES NONE)",
                    platform_cfg,
                    f'find_package(HuxerUI CONFIG REQUIRED PATHS "{sdk_root_cmake}" NO_DEFAULT_PATH)',
                    extra_assert,
                    "get_target_property(location HuxerUI::huxerui IMPORTED_LOCATION)",
                    'file(REAL_PATH "${location}" resolved_location)',
                    f'if (NOT resolved_location STREQUAL "{expected_lib}")',
                    '  message(FATAL_ERROR "Unexpected imported library: ${resolved_location}")',
                    "endif ()",
                    "",
                ]),
                encoding="utf-8",
            )
            result = subprocess.run(
                [cmake_command, "-S", str(consumer_src), "-B", str(consumer_build)],
                capture_output=True,
                text=True,
                check=False,
            )
            if result.returncode != 0:
                raise RuntimeError(
                    f"CMake import check failed for {archive_path.name} ({consumer_name}):\n"
                    f"{result.stdout}{result.stderr}"
                )


def assemble_all(
    source_dir: Path,
    version: str,
    host_archives_dir: Path,
    platform_artifacts_dir: Path,
    output_dir: Path,
    cmake_command: str = "cmake",
    targets: tuple[tuple[str, str, str], ...] = EXPECTED_HOST_TARGETS,
) -> list[Path]:
    emscripten_version = read_emscripten_version(source_dir)
    validate_platform_artifacts(platform_artifacts_dir, emscripten_version, version)
    output_dir.mkdir(parents=True, exist_ok=True)

    outputs: list[Path] = []
    for host_platform, host_arch, extension in targets:
        top_dir = f"huxerui-sdk-{version}-{host_platform}-{host_arch}"
        archive_name = f"{top_dir}.{extension}"
        input_archive = host_archives_dir / archive_name
        if not input_archive.is_file():
            raise RuntimeError(f"Host SDK archive is missing: {input_archive}")
        verify_checksum(input_archive)

        output_archive = output_dir / archive_name
        trees = collect_platform_trees(platform_artifacts_dir, emscripten_version, host_platform)
        if extension == "zip":
            merge_zip_archive(input_archive, output_archive, top_dir, trees)
        elif extension == "tar.gz":
            merge_tar_gz_archive(input_archive, output_archive, top_dir, trees)
        else:
            raise RuntimeError(f"Unsupported archive extension: {extension}")

        write_checksum(output_archive)
        validate_assembled_archive(output_archive, top_dir, host_platform, emscripten_version, cmake_command)
        outputs.append(output_archive)
        print(f"Assembled and verified {archive_name}")

    return outputs


def parse_args(argv: list[str]) -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source-dir", type=Path, required=True)
    parser.add_argument("--version", required=True)
    parser.add_argument("--host-archives-dir", type=Path, required=True)
    parser.add_argument("--platform-artifacts-dir", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--cmake", default="cmake")
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(sys.argv[1:] if argv is None else argv)
    assemble_all(
        source_dir=args.source_dir,
        version=args.version,
        host_archives_dir=args.host_archives_dir,
        platform_artifacts_dir=args.platform_artifacts_dir,
        output_dir=args.output_dir,
        cmake_command=args.cmake,
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
