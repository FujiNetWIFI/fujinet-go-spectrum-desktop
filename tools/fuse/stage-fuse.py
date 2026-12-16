#!/usr/bin/env python3
"""Stage FUSE and libspectrum for FujiNet Go ZX Spectrum.

  stage-fuse.py stage --fuse DIR --libspectrum DIR --out DIR
      Copies the two release trees into OUT/fuse and OUT/libspectrum (sources
      and headers only: no docs, no other frontends), then applies this app's
      edits (tools/fuse/patches.py). Platform-neutral; the build generates the
      per-platform headers.

  stage-fuse.py header --staged DIR --variant glib|myglib --perl PERL --out FILE
      Generates libspectrum.h the way libspectrum's own build does: the
      make-perl preamble for the variant (tools/fuse/libspectrum-preamble-*.pl)
      plus generate.pl.in, run with perl -p over libspectrum.h.in.

Every edit is anchored on text that must occur exactly the stated number of
times; a missing or ambiguous anchor stops the build rather than patching the
wrong place. The staged tree is never edited by hand: change patches.py.

Copyright (C) 2026 Thomas Cherryhomes
SPDX-License-Identifier: GPL-3.0-or-later
"""

import argparse
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import patches  # noqa: E402

# FUSE directories and files never compiled here.
FUSE_SKIP_DIRS = {
    "data", "man", "hacking", "examples", "automation", "m4", "perl",
    os.path.join("ui", "gtk3"), os.path.join("ui", "sdl2"),
    os.path.join("ui", "xlib"), os.path.join("ui", "fb"),
    os.path.join("ui", "win32"), os.path.join("ui", "wii"),
    os.path.join("ui", "widget"),
    os.path.join("compat", "amiga"), os.path.join("compat", "morphos"),
    os.path.join("compat", "wii"), os.path.join("compat", "emscripten"),
    os.path.join("unittests", "integration"),
}
LIBSPECTRUM_SKIP_DIRS = {"doc", "test", "m4", "hacking"}
KEEP_EXT = {".c", ".h", ".rom", ".txt", ".in", ".pl", ".dat"}


def copy_tree(src, dst, skip_dirs):
    n = 0
    for root, dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        dirs[:] = sorted(d for d in dirs
                         if os.path.normpath(os.path.join(rel, d)) not in skip_dirs
                         and not d.startswith("."))
        for f in sorted(files):
            if os.path.splitext(f)[1] not in KEEP_EXT and f not in ("COPYING", "README", "AUTHORS"):
                continue
            s = os.path.join(root, f)
            d = os.path.join(dst, rel, f)
            os.makedirs(os.path.dirname(d), exist_ok=True)
            shutil.copy2(s, d)
            n += 1
    return n


def stage(args):
    out = os.path.abspath(args.out)
    for need in (os.path.join(args.fuse, "fuse-host.h"),
                 os.path.join(args.libspectrum, "libspectrum.h.in")):
        if not os.path.exists(need):
            sys.exit(f"stage-fuse: {need} is missing")
    tmp = out + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    os.makedirs(tmp)
    nf = copy_tree(args.fuse, os.path.join(tmp, "fuse"), FUSE_SKIP_DIRS)
    nl = copy_tree(args.libspectrum, os.path.join(tmp, "libspectrum"), LIBSPECTRUM_SKIP_DIRS)
    applied = patches.apply_all(os.path.join(tmp, "fuse"))
    shutil.rmtree(out, ignore_errors=True)
    os.rename(tmp, out)
    print(f"stage-fuse: {nf} FUSE files, {nl} libspectrum files, {applied} edits -> {out}")


def header(args):
    staged = os.path.abspath(args.staged)
    ls = os.path.join(staged, "libspectrum")
    pre = os.path.join(HERE, f"libspectrum-preamble-{args.variant}.pl")
    with open(pre) as f:
        script = f.read()
    with open(os.path.join(ls, "generate.pl.in")) as f:
        script += f.read()
    fd, gen = tempfile.mkstemp(suffix=".pl")
    try:
        with os.fdopen(fd, "w") as f:
            f.write(script)
        with open(os.path.join(ls, "libspectrum.h.in"), "rb") as src:
            res = subprocess.run([args.perl, "-p", gen, ls], stdin=src,
                                 capture_output=True, cwd=ls)
    finally:
        os.unlink(gen)
    if res.returncode != 0:
        sys.stderr.write(res.stderr.decode(errors="replace"))
        sys.exit("stage-fuse: perl failed generating libspectrum.h")
    os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
    new = res.stdout
    if os.path.exists(args.out):
        with open(args.out, "rb") as f:
            if f.read() == new:
                return
    with open(args.out, "wb") as f:
        f.write(new)


def main():
    ap = argparse.ArgumentParser()
    sub = ap.add_subparsers(dest="cmd", required=True)
    a = sub.add_parser("stage")
    a.add_argument("--fuse", required=True)
    a.add_argument("--libspectrum", required=True)
    a.add_argument("--out", required=True)
    b = sub.add_parser("header")
    b.add_argument("--staged", required=True)
    b.add_argument("--variant", choices=("glib", "myglib"), required=True)
    b.add_argument("--perl", default="perl")
    b.add_argument("--out", required=True)
    args = ap.parse_args()
    if args.cmd == "stage":
        stage(args)
    else:
        header(args)


if __name__ == "__main__":
    main()
