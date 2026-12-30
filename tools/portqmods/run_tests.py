#!/usr/bin/env python3
"""Tests for scripts/port-qmods.py: QMODs as qpm packs them, with the other
ports' libraries inside, come out holding only their own. Then for the 1.47.0
build's helpers: scripts/qpm2-workspace.py and the names in the release notes.

    python3 tools/portqmods/run_tests.py
"""
import contextlib, importlib.util, io, json, pathlib, tempfile, zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]


def load(name):
    spec = importlib.util.spec_from_file_location(name.replace("-", "_"), ROOT / "scripts" / f"{name}.py")
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


port_qmods = load("port-qmods")
ports, links = port_qmods.load_ports()


def run(*args):
    out = io.StringIO()
    with contextlib.redirect_stdout(out):
        code = port_qmods.main([str(a) for a in args])
    return code, out.getvalue()


def make_qmod(directory, name):
    """What `qpm qmod zip` wrote up to 0.17.0: every other port is a libraryFile."""
    port = ports[name]
    others = [ports[n]["library"] for n in port["needs"]]
    version = json.loads((directory / "qpm.json").read_text())["info"]["version"]
    mod = {"id": port["id"], "version": version, "modFiles": [], "lateModFiles": [port["library"]],
           "libraryFiles": others, "dependencies": [{"id": "bsml", "version": "^0.6.5"}]}
    with zipfile.ZipFile(directory / f"{name}.qmod", "w") as archive:
        archive.writestr("mod.json", json.dumps(mod))
        archive.writestr(port["library"], b"code " + version.encode() + b"\0")
        for library in others:
            archive.writestr(library, b"another mod")
        archive.writestr("cover.png", b"picture")


with tempfile.TemporaryDirectory() as tmp:
    folders = [pathlib.Path(tmp) / name for name in ports]
    for folder in folders:
        folder.mkdir()
        old = {"info": {"id": ports[folder.name]["id"], "version": "0.0.1"}}
        (folder / "qpm.json").write_text(json.dumps(old))
        (folder / "qpm.shared.json").write_text(json.dumps({"config": old, "restoredDependencies": [
            {"dependency": {"id": "tracks"}, "version": "0.0.1"}, {"dependency": {"id": "bsml"}, "version": "0.6.8"}]}))
    run("version", *folders)
    lock = json.loads((folders[-1] / "qpm.shared.json").read_text())
    assert [d["version"] for d in lock["restoredDependencies"]] == [ports["Tracks"]["version"], "0.6.8"], lock
    for folder in folders:
        make_qmod(folder, folder.name)

    code, out = run("check", *folders)
    assert code == 1 and "Chroma.qmod packs libtracks.so" in out and "Tracks.qmod packs libcustom-json-data.so" in out, out

    run("pack", *folders)
    code, out = run("check", *folders)
    assert code == 0, out
    for folder in folders:
        port = ports[folder.name]
        with zipfile.ZipFile(folder / f"{folder.name}.qmod") as archive:
            assert sorted(archive.namelist()) == sorted(["mod.json", "cover.png", port["library"]]), archive.namelist()
            assert archive.read("cover.png") == b"picture"
            mod = json.loads(archive.read("mod.json"))
        assert mod["libraryFiles"] == []
        assert [d["id"] for d in mod["dependencies"]] == ["bsml"] + [ports[n]["id"] for n in port["needs"]], mod
        assert all(d["downloadIfMissing"].endswith(".qmod") for d in mod["dependencies"][1:]), mod

# Vivify asks for the new versions, so a mod manager replaces the old QMODs.
for port in ports.values():
    wanted = links[port["id"]].get("version") or json.loads(
        (ROOT / "targets" / "1.45.3.json").read_text())["qpmDependencies"][port["id"]]
    assert wanted == "^" + port["version"], (port["id"], wanted)

# 1.47.0: packed the same way, and renamed as Vivify's download links expect.
newer = port_qmods.load_target("1.47.0")
older_names = {pathlib.PurePosixPath(d["downloadIfMissing"]).name for d in links.values()}
with tempfile.TemporaryDirectory() as tmp:
    ports, links = port_qmods.load_ports("1.47.0")
    folders = [pathlib.Path(tmp) / name for name in ports]
    for folder in folders:
        folder.mkdir()
        (folder / "qpm.json").write_text(json.dumps({"info": {"version": ports[folder.name]["version"]}}))
        make_qmod(folder, folder.name)
        # The file names the ports' own qpm files give.
        (folder / f"{folder.name}.qmod").rename(
            folder / {"CustomJSONData": "custom-json-data.qmod"}.get(folder.name, f"{folder.name}.qmod"))
    run("--target", "1.47.0", "pack", *folders)
    code, out = run("--target", "1.47.0", "check", *folders)
    assert code == 0, out
    for folder in folders:
        link = links[ports[folder.name]["id"]]["downloadIfMissing"]
        name = next(folder.glob("*.qmod")).name
        assert link.endswith("/" + name) and name not in older_names, (link, name)
for port in ports.values():
    wanted = links[port["id"]].get("version") or newer["qpmDependencies"][port["id"]]
    assert wanted == "^" + port["version"], (port["id"], wanted)

# The CMake files qpm 1 used to generate, from qpm 2's.
workspace = load("qpm2-workspace")
with tempfile.TemporaryDirectory() as tmp:
    project, headers = pathlib.Path(tmp) / "Tracks", pathlib.Path(tmp) / "headers"
    for package in ("bsml", "tinyxml2"):
        (project / "extern" / "includes" / package).mkdir(parents=True)
        (project / "extern" / "includes" / package / "x.hpp").write_text(package)
    (headers / "sombrero" / "shared").mkdir(parents=True)
    (project / "qpm.json").write_text(json.dumps({"info": {"name": "Tracks"}}))
    (project / "qpm2.json").write_text(json.dumps({
        "id": "tracks", "version": "2.6.0", "sharedDirectory": "shared", "dependencies": {"bsml": {}}}))
    (project / "toolchain.json").write_text(json.dumps({
        "compileOptions": {"includePaths": [], "systemIncludes": ["extern/includes/fmt/"], "cppFlags": ["-DA", "-DA"]},
        "linkedBinaries": {"bsml": ["extern/libs/libbsml.so"], "tinyxml2": ["extern/libs/libtinyxml2.so"]}}))
    with contextlib.redirect_stdout(io.StringIO()):
        workspace.write_cmake(project, newer, headers)
    assert (project / "extern/compat/bsml/shared/x.hpp").read_text() == "bsml"
    assert (project / "extern/compat/sombrero/shared").is_dir()
    cmake = (project / "extern.cmake").read_text()
    assert "libbsml.so" in cmake and "libtinyxml2.so" not in cmake and cmake.count("-DA") == 1, cmake
    assert 'set(COMPILE_ID "tracks")' in (project / "qpm_defines.cmake").read_text()

# The release notes name the right game for each file.
describe = load("release-notes").describe_file
for name, start in {"Vivify-v0.18.0.qmod": "Beat Saber 1.40.8, full",
                    "Vivify-Lite-v0.18.0-bs1.47.0.qmod": "Beat Saber 1.47.0, Lite",
                    "Tracks.qmod": "Tracks ported to Beat Saber 1.45.3",
                    "custom-json-data.qmod": "CustomJSONData ported to Beat Saber 1.45.3",
                    "Chroma-bs1.47.0.qmod": "Chroma ported to Beat Saber 1.47.0"}.items():
    assert describe(name).startswith(start), (name, describe(name))
print("port QMODs: all passed")
