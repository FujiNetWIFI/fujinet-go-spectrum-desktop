#!/usr/bin/env python3
"""no_glib_symbols.py <libs and executables...> -- libspectrum's own GLib
replacement (myglib) must not be linked on Linux: an ELF executable would
export its g_* functions and interpose GTK's and Qt's real GLib. Checks, with
nm, that none of the given static libraries or executables DEFINES a global
g_* symbol (file-local statics such as g_launch_dir are fine), that the
myglib objects are not in any archive, and that libspectrum calls the system
GLib instead (undefined g_* references; the executable needs libglib).

Exit 0 pass, 1 fail, 77 skipped (not Linux, or no nm).

Copyright (C) 2026 Thomas Cherryhomes
SPDX-License-Identifier: GPL-3.0-or-later
"""

import os
import shutil
import subprocess
import sys

MYGLIB_OBJECTS = ("garray", "ghash", "gslist", "glock")


def run(cmd):
    out = subprocess.run(cmd, capture_output=True, text=True)
    return out.stdout


def main(paths):
    if not sys.platform.startswith("linux"):
        print("skip: not Linux")
        return 77
    nm = shutil.which("nm")
    if not nm:
        print("skip: no nm")
        return 77
    bad = 0
    saw_undefined = False
    for path in paths:
        if not os.path.exists(path):
            print(f"FAIL: {path} does not exist")
            bad += 1
            continue
        is_archive = path.endswith(".a")
        # global definitions: upper-case type letters T D B R W V (W/V weak)
        for line in run([nm, "-g", "--defined-only", path]).splitlines():
            parts = line.split()
            if len(parts) >= 3 and parts[-2] in "TDBRWVSC" and parts[-1].startswith("g_"):
                print(f"FAIL: {os.path.basename(path)} defines {parts[-1]}")
                bad += 1
        if is_archive:
            members = run(["ar", "t", path]).split()
            for member in members:
                if any(member.startswith(name) for name in MYGLIB_OBJECTS) and "myglib" in member + path:
                    print(f"FAIL: {os.path.basename(path)} holds {member}")
                    bad += 1
            for line in run([nm, "-u", path]).splitlines():
                parts = line.split()
                if len(parts) == 2 and parts[0] == "U" and parts[1].startswith("g_"):
                    saw_undefined = True
        else:
            readelf = shutil.which("readelf")
            if readelf and "libglib" not in run([readelf, "-d", path]):
                print(f"FAIL: {os.path.basename(path)} does not need libglib: libspectrum's GLib calls resolve elsewhere")
                bad += 1
    if not saw_undefined and any(p.endswith(".a") for p in paths):
        print("FAIL: no archive calls the system GLib (g_* undefined): libspectrum is not on the system GLib")
        bad += 1
    print("no_glib_symbols:", "FAIL" if bad else "ok")
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
