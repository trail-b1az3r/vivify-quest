#!/usr/bin/env python3
"""Tests for scripts/port-qmods.py: QMODs as qpm packs them, with the other
ports' libraries inside, come out holding only their own.

    python3 tools/portqmods/run_tests.py
"""
import contextlib, importlib.util, io, json, pathlib, tempfile, zipfile

ROOT = pathlib.Path(__file__).resolve().parents[2]
spec = importlib.util.spec_from_file_location("port_qmods", ROOT / "scripts" / "port-qmods.py")
port_qmods = importlib.util.module_from_spec(spec)
spec.loader.exec_module(port_qmods)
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
print("port QMODs: all passed")
