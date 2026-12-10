#!/usr/bin/env python3
# SPDX-FileCopyrightText: 2026 Yves Auxier <contact@yvesauxier.com>
# SPDX-License-Identifier: MIT

import gi
gi.require_version("Flatpak", "1.0")
from gi.repository import Flatpak, GLib

from pathlib import Path
import urllib.request
import argparse
import tempfile
import platform
import subprocess
import shutil
import sys
import random
import string

arch = platform.machine()
flathub_flatpakrepo_url = "https://dl.flathub.org/repo/flathub.flatpakrepo"
user_insts = Flatpak.Installation.new_user()
system_insts = Flatpak.Installation.new_system()
flathub_inst = None
flathub = None
flathub_url = "https://dl.flathub.org/repo/"

flatpak_builder_installed = False
deps = [dict(has_sdk=False, has_platform=False,
             has_32_bit_compat=False, has_32_bit_toolchain=False) for _ in range(2)]

def ensure_flathub_available(system: bool = False) -> bool:
    global flathub_inst
    global flathub
    global user_insts
    global system_insts

    if system: flathub_inst = system_insts
    else: flathub_inst = user_insts

    for remote in flathub_inst.list_remotes():
        if (remote.get_url() == flathub_url) and\
            (remote.get_name() == "flathub"):
            flathub = remote
            return True

    return False


def ensure_sdk_installed(versions, is_32_bit: bool):
    global flatpak_builder_installed
    global flathub_inst
    global flathub
    global deps
    global arch

    for index, version in enumerate(versions):
        for ref in flathub_inst.list_installed_refs(None):
            if ref.get_name() == "org.freedesktop.Platform" and\
               ref.get_branch() == version:
                deps[index]["has_platform"] = True

            if ref.get_name() == "org.freedesktop.Sdk" and\
               ref.get_branch() == version:
                deps[index]["has_sdk"] = True

            if arch == "x86_64" and is_32_bit and\
               ref.get_name() == "org.freedesktop.Sdk.Compat.i386" and\
               ref.get_branch() == version:
                deps[index]["has_32_bit_compat"] = True

            if arch == "x86_64" and is_32_bit and\
               ref.get_name() == "org.freedesktop.Sdk.Extension.toolchain-i386" and\
               ref.get_branch() == version:
                deps[index]["has_32_bit_toolchain"] = True

            if ref.get_name() == "org.flatpak.Builder":
                flatpak_builder_installed = True

    results = []
    for index in range(len(versions)):
        dep = deps[index]
        ok = dep["has_sdk"] and dep["has_platform"] and flatpak_builder_installed
        if arch == "x86_64" and is_32_bit:
            ok = ok and dep["has_32_bit_compat"] and dep["has_32_bit_toolchain"]
        results.append(ok)
    return all(results)


def install_ref(ref: str) -> bool:
    global flathub_inst

    print(f"Installing {ref}")
    try:
        transaction = Flatpak.Transaction.new_for_installation(flathub_inst, None)
        transaction.add_install("flathub", ref, None)
        transaction.run(None)
        return True
    except Exception as e:
        print(e)
        return False

def setup_sdk(versions, is_32_bit) -> bool:
    global flathub
    global user_insts
    global flathub_flatpakrepo_url
    global arch
    global deps

    if not ensure_flathub_available(False):
        try:
            with urllib.request.urlopen(flathub_flatpakrepo_url) as response:
                repo_bytes = GLib.Bytes.new(response.read())
            flathub = Flatpak.Remote.new_from_file("flathub", repo_bytes)
            user_insts.add_remote(flathub, True, None)
        except Exception as e:
            print(e)
            return False

    if not ensure_sdk_installed(versions, is_32_bit):
        for index, version in enumerate(versions):
            if not deps[index]["has_sdk"]:
                ref = f"runtime/org.freedesktop.Sdk/{arch}/{version}"
                if not install_ref(ref):
                    return False

            if not deps[index]["has_platform"]:
                ref = f"runtime/org.freedesktop.Platform/{arch}/{version}"
                if not install_ref(ref):
                    return False

            if arch == "x86_64" and is_32_bit:
                if not deps[index]["has_32_bit_compat"]:
                    ref = f"runtime/org.freedesktop.Sdk.Compat.i386/{arch}/{version}"
                    if not install_ref(ref):
                        return False

                if not deps[index]["has_32_bit_toolchain"]:
                    ref = f"runtime/org.freedesktop.Sdk.Extension.toolchain-i386/{arch}/{version}"
                    if not install_ref(ref):
                        return False

        if not flatpak_builder_installed:
            ref= f"app/org.flatpak.Builder/{arch}/stable"
            if not install_ref(ref):
                return False

    return ensure_sdk_installed(versions, is_32_bit)

tmp_dir = Path(tempfile.gettempdir())

def process_manifest(manifest_path: Path, ext_name: str, version: str, output_dir: Path = tmp_dir) -> Path | None:
    output_file = version + "-" + manifest_path.stem
    content = manifest_path.read_text()
    fixed_content = (content.replace("@GL_EXTENSION_NAME@", ext_name)
                        .replace("@RUNTIME_VERSION@", version)
                        .replace("@LLVM_FILE@", (Path.cwd() / "bin/flatpak/llvm/llvm.yml").read_text())
                        .replace("@MESA_DIR@", str(Path.cwd())))

    path = Path(output_dir / output_file)
    path.write_bytes(fixed_content.encode("utf-8"))
    return path

def build_manifest(manifest: Path) -> bool:
    characters = string.ascii_letters + string.digits
    random_string = ''.join(random.choices(characters, k=10))
    random_string2 = ''.join(random.choices(characters, k=10))
    cmd = [
        "flatpak",
        "run",
        f"--filesystem={tmp_dir}",
        "org.flatpak.Builder",
        f"--state-dir={tmp_dir / random_string2}",
        tmp_dir / random_string,
        manifest,
        ]

    try:
        subprocess.run(cmd, check=True)
        return True
    except:
        return False

def build_manifests(versions, name: str, is_32_bit: bool):
    global tmp_dir

    for version in versions:
        print(f"Building 64-bit {version} extension")
        manifest = process_manifest(Path.cwd() / "bin/flatpak/flatpak-mesa.yml.in", name, version)
        if not build_manifest(manifest):
            return False

        if arch == "x86_64" and is_32_bit:
            print(f"Building 32-bit {version} extension")
            _32_bit_manifest = process_manifest(Path.cwd() / "bin/flatpak/flatpak-mesa-32bit.yml.in", name, version)
            if not build_manifest(manifest):
                return False

    return True

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="""
    Helper script to set up Flathub and build Flatpak extensions for Mesa.

    Flathub needs to be set up in the user installation in order to work properly,
    or all of the dependencies need to be installed already.
    """)
    parser.add_argument('--setup-sdk',
                        action="store_true",
                        help='Sets up Flathub and installs the SDKs to the user installation if they doesn\'t already exist')
    parser.add_argument('--runtime-versions',
                        nargs=2,
                        required=True,
                        help='Selects the two runtime versions to build for the GL extension (--runtime-versions 25.08 26.08, for example)')
    parser.add_argument('--32-bit',
                        dest="is_32_bit",
                        action="store_true",
                        help='Whether to build the 32-bit variant of the Flatpak extension. Has no effect outside of x86_64')
    parser.add_argument('--name',
                        required=True,
                        help='The name to export the extension(s) as')

    args = parser.parse_args()
    print(args)

    if args.setup_sdk and not setup_sdk(args.runtime_versions, args.is_32_bit):
        sys.exit(1)

    if not ensure_flathub_available(not args.setup_sdk) or\
       not ensure_sdk_installed(args.runtime_versions, args.is_32_bit):
        sys.exit(1)

    if Path(tmp_dir / "llvm").exists():
        shutil.rmtree(tmp_dir / "llvm")
    shutil.copytree(Path.cwd() / "bin/flatpak/llvm", tmp_dir / "llvm")

    if Path(tmp_dir / "libdrm.yml").exists():
        Path(tmp_dir / "libdrm.yml").unlink()
    shutil.copyfile(Path.cwd() / "bin/flatpak/libdrm.yml", tmp_dir / "libdrm.yml")

    if not build_manifests(args.runtime_versions, args.name, args.is_32_bit):
        sys.exit(1)

