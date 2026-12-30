#!/usr/bin/env python3
"""Point qpm.json and mod.json at another Beat Saber version.

The repository builds for 1.40.8_7379 (qpm.json, mod.json and the vendored
extern/). A file in targets/ describes another game version: the dependency
ranges it needs and the game package version. This applies it in place, for
a CI job that then runs `qpm restore` against qpackages.com. (1.47.0's packages
are on qpm 2's registry; scripts/qpm2-workspace.py does the rest for it.)

    python3 scripts/use-game-target.py 1.45.3 --check   # are its dependencies released?
    python3 scripts/use-game-target.py 1.45.3           # rewrite qpm.json and mod.json

--check exits 0 when every range resolves on the registry to a release that
is built for the target game (its bs-cordl dependency names the target), and
3 when something is not released yet, listing what. Anything else is an error.

    python3 scripts/use-game-target.py 1.45.3 --local custom-json-data=0.24.6 --local tracks=2.5.6

--local names a package the CI job builds and installs into the local qpm
repository itself (trail-b1az3r/ports- for 1.45.3, until upstream releases):
it is not looked up on qpackages.com, its range is pinned to that version,
and mod.json gets no download link for it (its qmod is installed by hand).
"""

import argparse
import json
import pathlib
import re
import sys
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent
NOT_READY = 3
# qpm 1's registry. A target whose game only has qpm 2 packages names its own.
REGISTRY = "https://qpackages.com"


def fetch_json(url):
    request = urllib.request.Request(url, headers={"User-Agent": "vivify-quest-target"})
    with urllib.request.urlopen(request, timeout=60) as response:
        return json.load(response)


def parse(version):
    core = re.split(r"[-+]", version, maxsplit=1)[0]
    parts = [int(p) if p.isdigit() else 0 for p in core.split(".")]
    return tuple((parts + [0, 0, 0])[:3])


def satisfies(version, version_range):
    v = parse(version)
    r = version_range.strip()
    if r.endswith(".*"):
        return version.startswith(r[:-1])
    if r.startswith("^"):
        low = parse(r[1:])
        if low[0] > 0:
            high = (low[0] + 1, 0, 0)
        elif low[1] > 0:
            high = (0, low[1] + 1, 0)
        else:
            high = (0, 0, low[2] + 1)
        return low <= v < high
    if r.startswith(">="):
        return v >= parse(r[2:])
    if r.startswith("="):
        return v == parse(r[1:])
    return v == parse(r)


def dependency_ranges(config):
    """{id: range} of a package, from qpm 1's list or qpm 2's object."""
    dependencies = config.get("dependencies", [])
    if isinstance(dependencies, dict):
        return {name: data["versionRange"] for name, data in dependencies.items()}
    return {d["id"]: d["versionRange"] for d in dependencies}


def mod_link(config):
    """Where a package's QMOD is, as qpm 1 or qpm 2 records it."""
    return (config.get("qmod", {}).get("downloadUrl")
            or config.get("info", {}).get("additionalData", {}).get("modLink"))


def newest_matching(package, version_range, registry=REGISTRY):
    listing = fetch_json(f"{registry}/{package}?limit=0")
    versions = [entry["version"] if isinstance(entry, dict) else entry for entry in listing]
    matching = [v for v in versions if satisfies(v, version_range)]
    return max(matching, key=parse) if matching else None


def package_config(package, version, registry=REGISTRY):
    data = fetch_json(f"{registry}/{package}/{version}")
    return data.get("config", data)


def check(target, local=None):
    missing = []
    resolved = {}
    local = local or {}
    registry = target.get("registry", REGISTRY)
    for package, version_range in target["qpmDependencies"].items():
        if package in local:
            if not satisfies(local[package], version_range):
                missing.append(f"{package} {version_range}: the local build is {local[package]}")
            continue
        version = newest_matching(package, version_range, registry)
        if version is None:
            missing.append(f"{package} {version_range}: no release")
            continue
        if package in target.get("mustTargetThisGame", []):
            cordl = dependency_ranges(package_config(package, version, registry)).get("bs-cordl", "")
            if target["bsCordl"] not in cordl:
                missing.append(f"{package} {version}: built for bs-cordl {cordl or '?'}, not {target['bsCordl']}")
                continue
        resolved[package] = version
    return resolved, missing


def apply(target, resolved, local=None):
    local = local or {}
    target = dict(target)
    target["qpmDependencies"] = {**target["qpmDependencies"],
                                 **{package: f"={version}" for package, version in local.items()}}
    qpm_path = ROOT / "qpm.json"
    qpm = json.loads(qpm_path.read_text())
    if target.get("ndk"):
        qpm.setdefault("workspace", {})["ndk"] = target["ndk"]
    removed = set(target.get("removedQpmDependencies", []))
    extra = target.get("qpmDependencyData", {})
    dependencies = []
    seen = set()
    for dep in qpm["dependencies"]:
        if dep["id"] in removed:
            continue
        if dep["id"] in target["qpmDependencies"]:
            dep["versionRange"] = target["qpmDependencies"][dep["id"]]
            data = {k: v for k, v in dep.get("additionalData", {}).items() if k != "branchName"}
            data.update(extra.get(dep["id"], {}))
            dep["additionalData"] = data
        dependencies.append(dep)
        seen.add(dep["id"])
    for package, version_range in target["qpmDependencies"].items():
        if package not in seen:
            dependencies.append({"id": package, "versionRange": version_range,
                                 "additionalData": extra.get(package, {})})
    qpm["dependencies"] = dependencies
    qpm_path.write_text(json.dumps(qpm, indent=2) + "\n")

    mod_path = ROOT / "mod.json"
    mod = json.loads(mod_path.read_text())
    mod["packageVersion"] = target["gameVersion"]
    # Packages this target adds that install a library of their own (0.15.52):
    # the 1.45.3 build loads libmetacore-bs.so and libflamingo.so, and without
    # them in mod.json no mod manager installed them; Vivify did not load.
    listed = {dep["id"] for dep in mod.get("dependencies", [])}
    not_installed = {"bs-cordl", "scotland2"} | {
        package for package, data in target.get("qpmDependencyData", {}).items() if data.get("headersOnly")}
    for package in target["qpmDependencies"]:
        if package not in listed and package not in not_installed:
            mod.setdefault("dependencies", []).append({"id": package, "version": target["qpmDependencies"][package]})
    for dep in mod.get("dependencies", []):
        package = dep["id"]
        if package not in target["qpmDependencies"]:
            continue
        dep["version"] = target["qpmDependencies"][package].lstrip("=")
        if package in local:
            dep["version"] = "^" + local[package]
            dep.pop("downloadIfMissing", None)
            continue
        version = resolved.get(package)
        if version:
            link = mod_link(package_config(package, version, target.get("registry", REGISTRY)))
            if link:
                dep["downloadIfMissing"] = link
    # Mod-only dependencies whose release differs per game (GraphicsTweaks).
    # 1.45.3 also links the ports it builds itself (issue #166), and adds Noodle
    # Extensions, which no mod manager offers for that game.
    for package, data in target.get("modDependencies", {}).items():
        data = dict(data)
        add = data.pop("addIfMissing", False)
        found = False
        for dep in mod.get("dependencies", []):
            if dep["id"] == package:
                dep.update(data)
                found = True
        if not found and add:
            mod.setdefault("dependencies", []).append({"id": package, **data})
    mod_path.write_text(json.dumps(mod, indent=2) + "\n")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("target", help="a file name in targets/ without .json, e.g. 1.45.3")
    parser.add_argument("--check", action="store_true", help="only report whether the dependencies are released")
    parser.add_argument("--local", action="append", default=[], metavar="PACKAGE=VERSION",
                        help="a package built and installed into the local qpm repository by the job itself")
    args = parser.parse_args()

    local = {}
    for item in args.local:
        package, _, version = item.partition("=")
        if not package or not version:
            parser.error(f"--local expects PACKAGE=VERSION, got {item!r}")
        local[package] = version
    target = json.loads((ROOT / "targets" / f"{args.target}.json").read_text())
    resolved, missing = check(target, local)
    for package, version in sorted(local.items()):
        print(f"  local    {package} {version}")
    for package, version in sorted(resolved.items()):
        print(f"  ok       {package} {version}")
    for line in missing:
        print(f"  missing  {line}")
    if missing:
        print(f"Beat Saber {target['gameVersion']}: {len(missing)} dependency(ies) not released yet")
        return NOT_READY
    if args.check:
        print(f"Beat Saber {target['gameVersion']}: every dependency is released")
        return 0
    apply(target, resolved, local)
    print(f"qpm.json and mod.json now target Beat Saber {target['gameVersion']}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
