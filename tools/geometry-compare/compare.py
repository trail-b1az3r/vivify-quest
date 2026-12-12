#!/usr/bin/env python3
"""Compares Geometry CPU Patch V3 and V4 on the same shaders and maps.

Converts every bundle it is given twice, as the mod does with the CPU
Geometry Shader Patch on (VIVIFY_DROP_ALL_GEOMETRY), once with V3 and once
with V4, and reports per shader which route each geometry variant took under
each version (native, cpu-v3, cpu-v4, kept, single-view, perspective-empty,
flat, flat-gated, refused) and why. It then reads the converted bundles back
(--scan) to check that the route tags and V4 layout markers survive.

  python3 tools/geometry-compare/compare.py MAP_DIR_OR_BUNDLE... [--json out.json] [--markdown out.md]
  options: --effects   convert as "Geometry-Shader Effects" (VIVIFY_DROP_GEOMETRY) instead
           --keep      keep the converted bundles (printed paths)

A bundle is a file named *.vivify or bundle*; a directory is searched for
them. Exit status: 0 when V4 links at least every variant V3 links for every
shader and no conversion fails under V4 that succeeds under V3; 1 otherwise
(the regressions are listed); 2 on a usage error.

This compares what the converter produces. It does not render anything: the
Quest validation matrix in docs/GEOMETRY_CPU_PATCH_V4.md still needs a headset.
"""
import argparse
import json
import os
import shutil
import subprocess
import sys
import tempfile
from collections import Counter, defaultdict

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
SOURCES = ["VivifyBundleConvert.cpp", "VivifySerializedFile.cpp", "VivifyDxbc.cpp", "VivifyTriangleTessellation.cpp",
           "VivifyGeometryLowering.cpp", "VivifyGeometryExpansion.cpp", "VivifyGeometryRouting.cpp"]
# Routes that draw the effect in both eyes as the map author wrote it, best first.
RANK = {"native": 0, "cpu-v4": 1, "cpu-v3": 1, "single-view": 1, "perspective-empty": 1, "kept": 2,
        "flat-gated": 3, "flat": 3, "refused": 4}


def build_converter(work):
    out = os.path.join(work, "conv")
    subprocess.run([os.environ.get("CXX", "g++"), "-std=c++20", "-O1", "-I", os.path.join(ROOT, "include"), "-o", out,
                    os.path.join(ROOT, "tools", "bundleconvert", "main.cpp")] +
                   [os.path.join(ROOT, "src", name) for name in SOURCES], check=True)
    return out


def find_bundles(paths):
    found = []
    for path in paths:
        if os.path.isfile(path):
            found.append(path)
            continue
        for folder, _, files in os.walk(path):
            for name in sorted(files):
                if name.endswith(".vivify") or name.startswith("bundle"):
                    found.append(os.path.join(folder, name))
    return found


def convert(conv, src, dst, patch, effects):
    env = dict(os.environ)
    env.pop("VIVIFY_DROP_GEOMETRY", None)
    env.pop("VIVIFY_DROP_ALL_GEOMETRY", None)
    env["VIVIFY_DROP_GEOMETRY" if effects else "VIVIFY_DROP_ALL_GEOMETRY"] = "1"
    env["VIVIFY_GEOMETRY_PATCH"] = str(patch)
    proc = subprocess.run([conv, "--shaders", src, dst], capture_output=True, text=True, env=env)
    result = {"status": "error", "fields": {}, "routes": [], "stderr": proc.stderr[-2000:]}
    for line in proc.stdout.splitlines():
        if line.startswith("status="):
            result["status"] = line[len("status="):]
        elif line.startswith("geometryRoute="):
            shader, route, variant, reason = (line[len("geometryRoute="):].split("|", 3) + ["", "", ""])[:4]
            result["routes"].append({"shader": shader, "route": route, "variant": variant, "reason": reason})
        elif "=" in line and not line.startswith("message="):
            for part in line.split(" "):
                key, _, value = part.partition("=")
                if key and value:
                    result["fields"].setdefault(key, value)
    if os.path.exists(dst):
        scan = subprocess.run([conv, "--scan", dst], capture_output=True, text=True)
        result["tags"] = [line[len("geometryRouteTag="):] for line in scan.stdout.splitlines()
                          if line.startswith("geometryRouteTag=")]
        result["layouts"] = [line[len("loweredGeometryV4="):] for line in scan.stdout.splitlines()
                             if line.startswith("loweredGeometryV4=")]
    return result


def compare_bundle(conv, src, work, effects):
    base = os.path.join(work, os.path.basename(src).replace(os.sep, "_"))
    v3 = convert(conv, src, base + ".v3", 3, effects)
    v4 = convert(conv, src, base + ".v4", 4, effects)
    shaders = sorted({r["shader"] for r in v3["routes"] + v4["routes"]})
    rows, regressions = [], []
    for shader in shaders:
        r3 = [r for r in v3["routes"] if r["shader"] == shader]
        r4 = [r for r in v4["routes"] if r["shader"] == shader]
        c3, c4 = Counter(r["route"] for r in r3), Counter(r["route"] for r in r4)
        linked3 = sum(n for route, n in c3.items() if route != "refused")
        linked4 = sum(n for route, n in c4.items() if route != "refused")
        worst3 = max((RANK.get(r, 9) for r in c3), default=9)
        worst4 = max((RANK.get(r, 9) for r in c4), default=9)
        verdict = "same" if c3 == c4 else ("better" if worst4 < worst3 or linked4 > linked3 else "changed")
        if linked4 < linked3 or worst4 > worst3:
            verdict = "worse"
            regressions.append(f"{src}: {shader}: V3 {dict(c3)} -> V4 {dict(c4)}")
        reasons4 = sorted({r["reason"] for r in r4 if r["route"] in ("kept", "flat", "flat-gated", "refused")})
        rows.append({"shader": shader, "v3": dict(c3), "v4": dict(c4), "verdict": verdict, "v4Reasons": reasons4})
    if v3["status"] == "converted" and v4["status"] != "converted":
        regressions.append(f"{src}: converts under V3 but not V4 ({v4['status']})")
    tagged = all(v.get("tags") or not v["routes"] for v in (v3, v4))
    if not tagged:
        regressions.append(f"{src}: the converted bundle lost its route tags")
    return {"bundle": src, "v3Status": v3["status"], "v4Status": v4["status"], "shaders": rows,
            "v4Layouts": v4.get("layouts", []), "regressions": regressions,
            "v3Fields": v3["fields"], "v4Fields": v4["fields"]}


def markdown(report):
    out = ["# Geometry CPU Patch: V3 vs V4", ""]
    for bundle in report["bundles"]:
        out.append(f"## {bundle['bundle']}")
        out.append(f"V3 {bundle['v3Status']}, V4 {bundle['v4Status']}; V4 layouts: "
                   + (", ".join(bundle["v4Layouts"]) or "none"))
        out.append("")
        if not bundle["shaders"]:
            out.append("No geometry shaders.")
        else:
            out.append("| Shader | V3 routes | V4 routes | Verdict | Why V4 did not lower |")
            out.append("|---|---|---|---|---|")
            for row in bundle["shaders"]:
                fmt = lambda c: ", ".join(f"{k} {v}" for k, v in sorted(c.items())) or "-"
                out.append(f"| {row['shader']} | {fmt(row['v3'])} | {fmt(row['v4'])} | {row['verdict']} | "
                           + ("; ".join(row["v4Reasons"]) or "-").replace("|", "/") + " |")
        out.append("")
    totals = report["totals"]
    out.append(f"Totals: {totals['shaders']} geometry shaders; better {totals['better']}, same {totals['same']}, "
               f"changed {totals['changed']}, worse {totals['worse']}.")
    if report["regressions"]:
        out += ["", "Regressions:"] + [f"- {r}" for r in report["regressions"]]
    return "\n".join(out) + "\n"


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    parser.add_argument("paths", nargs="+")
    parser.add_argument("--json")
    parser.add_argument("--markdown")
    parser.add_argument("--effects", action="store_true")
    parser.add_argument("--keep", action="store_true")
    args = parser.parse_args()
    bundles = find_bundles(args.paths)
    if not bundles:
        print("no bundles found", file=sys.stderr)
        return 2
    work = tempfile.mkdtemp(prefix="vivify-compare-")
    conv = os.environ.get("VIVIFY_CONV") or build_converter(work)
    report = {"bundles": [], "regressions": []}
    for src in bundles:
        result = compare_bundle(conv, src, work, args.effects)
        report["bundles"].append(result)
        report["regressions"] += result["regressions"]
    verdicts = Counter(row["verdict"] for b in report["bundles"] for row in b["shaders"])
    report["totals"] = {"shaders": sum(verdicts.values()), **{k: verdicts.get(k, 0)
                                                               for k in ("better", "same", "changed", "worse")}}
    text = markdown(report)
    print(text)
    if args.markdown:
        with open(args.markdown, "w") as f:
            f.write(text)
    if args.json:
        with open(args.json, "w") as f:
            json.dump(report, f, indent=2)
    if args.keep:
        print(f"converted bundles kept in {work}")
    elif not os.environ.get("VIVIFY_CONV"):
        shutil.rmtree(work, ignore_errors=True)
    return 1 if report["regressions"] else 0


if __name__ == "__main__":
    sys.exit(main())
