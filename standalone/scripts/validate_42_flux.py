#!/usr/bin/env python3
"""Static regression audit for the supplied 42-Flux Vivify event patterns.

Usage:
  python3 scripts/validate_42_flux.py /path/to/42-flux-folder

This checks the event vocabulary and required Quest rendering code paths. It
cannot validate GPU output; that requires an in-headset playback test.
"""
from collections import Counter
from pathlib import Path
import json
import sys

ROOT = Path(__file__).resolve().parents[1]
if len(sys.argv) != 2:
    raise SystemExit(__doc__)
MAP = Path(sys.argv[1])


def require(ok, message):
    if not ok:
        raise SystemExit(f"FAIL: {message}")
    print(f"PASS: {message}")


def events_for(path):
    data = json.loads(path.read_text(encoding="utf-8"))
    custom = data.get("customData", data.get("_customData", {}))
    events = custom.get("customEvents", custom.get("_customEvents", []))
    if not isinstance(events, list):
        raise ValueError(f"{path}: customEvents is not an array")
    return events


post = (ROOT / "src/VivifyPostProcessing.cpp").read_text(encoding="utf-8")
event_source = (ROOT / "src/VivifyEvents.cpp").read_text(encoding="utf-8")
assets = (ROOT / "src/VivifyAssets.cpp").read_text(encoding="utf-8")

expected_counts = {
    "Blit": 67,
    "CreateScreenTexture": 14,
    "CreateCamera": 4,
    "SetCameraProperty": 11,
    "DestroyObject": 17,
}
used = set()
for difficulty in ("Expert.dat", "ExpertPlus.dat"):
    path = MAP / difficulty
    require(path.is_file(), f"{difficulty} exists")
    events = events_for(path)
    counts = Counter(e.get("t", e.get("_type")) for e in events)
    for name, count in expected_counts.items():
        require(counts[name] == count,
                f"{difficulty}: {name} count is {count} (found {counts[name]})")
    used.update(counts)
    for event in events:
        typ = event.get("t", event.get("_type"))
        if typ == "Blit":
            d = event.get("d", {})
            require("priority" not in d or isinstance(d["priority"], int),
                    f"{difficulty}: Blit priority is an integer when present")
            require("destination" not in d or isinstance(d["destination"], (str, list)),
                    f"{difficulty}: Blit destination is a string or array when present")
            require("source" not in d or isinstance(d["source"], str),
                    f"{difficulty}: Blit source is a string when present")
        elif typ == "CreateCamera":
            d = event.get("d", {})
            require(isinstance(d.get("id"), str),
                    f"{difficulty}: CreateCamera has an id")
            require("texture" in d and "depthTexture" in d,
                    f"{difficulty}: CreateCamera requests color and depth captures")

# The standalone's Quest-specific paths must remain present.
for symbol, description in [
    ("Runtime::HandleBlit", "Blit event handling"),
    ("Runtime::HandleCreateScreenTexture", "screen texture declarations"),
    ("Runtime::HandleCreateCamera", "secondary camera creation"),
    ("Runtime::CaptureSecondaryCameraFrame", "secondary camera frame capture"),
    ("CopyCapturedTexture", "stereo-aware secondary texture copying"),
    ("UsesTextureArrayStereo", "multiview texture-array detection"),
    ("Runtime::ApplyCameraGameObjectProperties", "camera culling/BloomPrePass application"),
    ("Runtime::DestroySecondaryCameraById", "secondary camera cleanup"),
    ("BuildMidRenderCommandBuffer", "ordered mid-render Blit execution"),
    ("ConfigureStereoRenderTextureDescriptor", "stereo render texture descriptor setup"),
]:
    require(symbol in post, f"source contains {description} ({symbol})")

for order in ("beforemaineffect", "afterskybox", "beforeskybox", "beforeopaque",
              "afteropaque", "beforealpha", "afteralpha"):
    require(order in post, f"source recognizes Blit order '{order}'")

require("kCreateCameraEvent" in event_source and "kCreateScreenTextureEvent" in event_source and
        "kBlitEvent" in event_source and "kSetCameraPropertyEvent" in event_source,
        "custom-event dispatcher routes all 42-Flux rendering event types")
require("BloomPrePass" in post and "->____bloomPrePassRenderData" in post,
        "secondary cameras receive the game's BloomPrePass dependencies before activation")
require("StartBundleVideoWarmups" in assets and "ClaimBundleVideoWarmup" in assets,
        "original embedded-video warm-up/adoption code remains present")

print("42-Flux static rendering audit passed. This is not a Quest GPU/rendering test.")
