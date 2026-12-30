#!/usr/bin/env python3
"""Version and package the Beat Saber 1.45.3 and 1.47.0 ports so each mod is on the headset once.

The ports (trail-b1az3r/ports-) are built against each other from the CI job's
local qpm repository. qpm knows no download link for a package that comes from
there, so `qpm qmod zip` packs its library into the QMOD as a libraryFile.
Tracks.qmod carried libcustom-json-data.so, and NoodleExtensions.qmod and
Chroma.qmod carried that and libtracks.so. A mod manager puts those in
Modloader/libs, beside the ones CustomJSONData.qmod and Tracks.qmod put in
Modloader/mods, and the loader loads both. The game then has two CustomJSONData
mods: a beatmap made by one is not a CustomJSONData beatmap to the other, so
maps lost their events and Noodle Extensions crashed on the first note.

    python3 scripts/port-qmods.py version ports/Tracks    # before `qpm restore`
    python3 scripts/port-qmods.py pack ports/Tracks       # after `qpm qmod zip`
    python3 scripts/port-qmods.py check ports/*/          # nothing is packed twice

The versions, libraries and dependencies are "ports" in targets/1.45.3.json, or
in the target named with --target (1.47.0, whose QMODs are also renamed: a
release holds both games' ports, and their names were the same).
The versions are above the ports' own so that a mod manager replaces an
installed QMOD, which also takes its extra libraries out of Modloader/libs.
"""

import argparse
import json
import os
import pathlib
import sys
import zipfile

ROOT = pathlib.Path(__file__).resolve().parent.parent


DEFAULT_TARGET = "1.45.3"


def load_target(target):
    return json.loads((ROOT / "targets" / f"{target}.json").read_text())


def load_ports(target=DEFAULT_TARGET):
    data = load_target(target)
    return data["ports"], data["modDependencies"]


def port_of(directory, ports):
    name = pathlib.Path(directory).resolve().name
    if name not in ports:
        raise SystemExit(f"::error::{name} is not one of the ports in the target file")
    return name


def qmod_in(directory):
    found = sorted(pathlib.Path(directory).glob("*.qmod"))
    if len(found) != 1:
        raise SystemExit(f"::error::expected one .qmod in {directory}, found {len(found)}")
    return found[0]


def set_version(directory, ports):
    """Give a port its version, and its lock file the versions of the ports it uses."""
    directory = pathlib.Path(directory)
    port = ports[port_of(directory, ports)]
    versions = {p["id"].lower(): p["version"] for p in ports.values()}
    path = directory / "qpm.json"
    qpm = json.loads(path.read_text())
    qpm["info"]["version"] = port["version"]
    path.write_text(json.dumps(qpm, indent=2) + "\n")
    lock = directory / "qpm.shared.json"
    if lock.exists():
        shared = json.loads(lock.read_text())
        shared["config"]["info"]["version"] = port["version"]
        for restored in shared["restoredDependencies"]:
            restored["version"] = versions.get(restored["dependency"]["id"].lower(), restored["version"])
        lock.write_text(json.dumps(shared, indent=2) + "\n")
    print(f"{port['id']}: version {port['version']}")


def pack(directory, ports, links, suffix=""):
    """Take other mods' libraries out of a port's QMOD and depend on those mods instead."""
    port = ports[port_of(directory, ports)]
    qmod = qmod_in(directory)
    others = {p["library"] for p in ports.values()} - {port["library"]}
    with zipfile.ZipFile(qmod) as archive:
        entries = [(info, archive.read(info)) for info in archive.infolist() if info.filename not in others]
    mod = json.loads(next(data for info, data in entries if info.filename == "mod.json"))
    mod["libraryFiles"] = [name for name in mod.get("libraryFiles", []) if name not in others]
    needed = [ports[name] for name in port["needs"]]
    ids = {p["id"].lower() for p in needed}
    mod["dependencies"] = [d for d in mod.get("dependencies", []) if d["id"].lower() not in ids] + [
        {"id": p["id"], "version": "^" + p["version"], "downloadIfMissing": links[p["id"]]["downloadIfMissing"]}
        for p in needed]
    temporary = qmod.with_suffix(".tmp")
    with zipfile.ZipFile(temporary, "w", zipfile.ZIP_DEFLATED) as archive:
        for info, data in entries:
            archive.writestr(info, json.dumps(mod, indent=2) if info.filename == "mod.json" else data,
                             compress_type=zipfile.ZIP_DEFLATED)
    os.replace(temporary, qmod)
    if suffix and not qmod.stem.endswith(suffix):
        qmod = qmod.rename(qmod.with_name(qmod.stem + suffix + ".qmod"))
    print(f"{qmod}: needs {', '.join(p['id'] for p in needed) or 'no other port'}")


def problems(qmod, port, ports):
    found = []
    others = {p["library"] for p in ports.values()} - {port["library"]}
    with zipfile.ZipFile(qmod) as archive:
        names = set(archive.namelist())
        mod = json.loads(archive.read("mod.json"))
        library = archive.read(port["library"]) if port["library"] in names else b""
    for name in sorted(others & (names | set(mod.get("libraryFiles", [])))):
        found.append(f"packs {name}, which is another mod's library: the game would load it twice")
    if port["library"] not in mod.get("lateModFiles", []) or not library:
        found.append(f"does not hold {port['library']} as a mod")
    if mod["id"] != port["id"] or mod["version"] != port["version"]:
        found.append(f"is {mod['id']} {mod['version']}, not {port['id']} {port['version']}")
    # The library reports its own version to the loader, which is what the
    # in-game updater compares a new Vivify's dependencies with. (Not looked
    # for in CustomJSONData, which keeps the ports' version: the compiler builds
    # that string in code, so the file does not hold it.)
    if library and port["needs"] and port["version"].encode() not in library:
        found.append(f"holds a library that does not report version {port['version']}")
    listed = {d["id"]: d["version"] for d in mod.get("dependencies", [])}
    for name in port["needs"]:
        other = ports[name]
        if listed.get(other["id"]) != "^" + other["version"]:
            found.append(f"does not depend on {other['id']} ^{other['version']}")
    return found


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--target", default=DEFAULT_TARGET, help="a file name in targets/ without .json")
    parser.add_argument("command", choices=("version", "pack", "check"))
    parser.add_argument("directories", nargs="+", help="a port's checkout, e.g. ports/Tracks")
    args = parser.parse_args(argv)
    ports, links = load_ports(args.target)
    suffix = load_target(args.target).get("portQmodSuffix", "")
    failed = False
    for directory in args.directories:
        if args.command == "version":
            set_version(directory, ports)
        elif args.command == "pack":
            pack(directory, ports, links, suffix)
        else:
            qmod = qmod_in(directory)
            found = problems(qmod, ports[port_of(directory, ports)], ports)
            for line in found:
                print(f"::error::{qmod.name} {line}")
            failed = failed or bool(found)
            if not found:
                print(f"{qmod.name}: ok")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())
