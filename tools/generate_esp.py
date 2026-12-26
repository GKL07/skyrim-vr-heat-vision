#!/usr/bin/env python3
"""Generate SkyrimVRHeatVision.esp (Form Version 44, ESL-flagged Light Plugin).

The two player spells are harmless, zero-cost, fire-and-forget self effects.
The DLL launches distinct aimed spells for paid damage pulses. Keep the
original Heat Vision spell ID so saved bindings continue to refer to it.
"""

from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

# Skyrim.esm verified FormIDs
FORM_EITHER_HAND = 0x00013F44  # BGSEquipSlot: EitherHand

# Local ESL FormIDs:
#   Master 0x00 = Skyrim.esm
#   Master 0x01 = this plugin (SkyrimVRHeatVision.esp)
#   Low 12 bits 0x800..0xFFF = valid ESL light plugin range
FORM_PROJ_HEAT_VISION = 0x01000800
FORM_MGEF_HEAT_VISION = 0x01000801
FORM_SPEL_HEAT_VISION = 0x01000802
FORM_SPEL_OVERDRIVE = 0x01000803
FORM_TOGGLE = 0x01000804
FORM_TOGGLE_OVERDRIVE = 0x01000805
FORM_PULSE = 0x01000806
FORM_PROJ_OVERDRIVE = 0x01000807
FORM_MGEF_OVERDRIVE = 0x01000808
FORM_PULSE_OVERDRIVE = 0x01000809

PLUGIN_VERSION_HEADER = 1.70  # Compatible with Skyrim VR & SE 1.5.97+ (no BEES needed)
FORM_VERSION = 44  # SSE / Skyrim VR Form Version 44


def pack_subrecord(tag: bytes, data: bytes) -> bytes:
    assert len(tag) == 4, f"Invalid subrecord tag: {tag!r}"
    if len(data) > 0xFFFF:
        raise ValueError(f"Subrecord {tag!r} exceeds 65535 bytes ({len(data)})")
    return tag + struct.pack("<H", len(data)) + data


def pack_zstring(text: str) -> bytes:
    return text.encode("utf-8") + b"\x00"


def pack_record(
    tag: bytes,
    form_id: int,
    subrecords: bytes,
    flags: int = 0,
    version: int = FORM_VERSION,
) -> bytes:
    assert len(tag) == 4, f"Invalid record tag: {tag!r}"
    header = struct.pack(
        "<4sIIIIHH",
        tag,
        len(subrecords),
        flags,
        form_id,
        0,  # timestamp / revision
        version,
        0,  # unknown
    )
    return header + subrecords


def pack_grup(label: bytes, records_blob: bytes, group_type: int = 0) -> bytes:
    assert len(label) == 4, f"Invalid GRUP label: {label!r}"
    total_size = 24 + len(records_blob)
    header = struct.pack(
        "<4sI4sIII",
        b"GRUP",
        total_size,
        label,
        group_type,
        0,  # timestamp / version control
        0,  # unknown
    )
    return header + records_blob


def build_tes4_header(num_records: int, next_object_id: int) -> bytes:
    # HEDR: float version (1.70), int32 numRecords, uint32 nextObjectId
    hedr = pack_subrecord(b"HEDR", struct.pack("<fII", PLUGIN_VERSION_HEADER, num_records, next_object_id))
    cnam = pack_subrecord(b"CNAM", pack_zstring("GKL07"))
    snam = pack_subrecord(
        b"SNAM",
        pack_zstring("Skyrim VR Heat Vision - Dual eye-beam spell with Dismembering Framework slicing."),
    )
    mast = pack_subrecord(b"MAST", pack_zstring("Skyrim.esm"))
    data = pack_subrecord(b"DATA", struct.pack("<Q", 0))
    subs = hedr + cnam + snam + mast + data
    # Record flags: 0x00000200 = Light (ESL)
    return pack_record(b"TES4", 0x00000000, subs, flags=0x00000200, version=FORM_VERSION)


def build_proj_record(fid: int, name: str, force: float, radius: float) -> bytes:
    edid = pack_subrecord(b"EDID", pack_zstring(name + "Projectile"))
    obnd = pack_subrecord(b"OBND", struct.pack("<6h", -8, -8, -8, 8, 8, 8))
    full = pack_subrecord(b"FULL", pack_zstring("Heat Vision Beam"))
    modl = pack_subrecord(b"MODL", pack_zstring(r"Magic\HeatVisionVR\HeatVisionProjectile.nif"))
    # One hitscan beam per pulse. No aim correction or persistent concentration projectile.
    proj_flags = 0x0001 | 0x0080 | 0x0400
    proj_type = 0x0004
    data_payload = struct.pack(
        "<HHfffIIfffIIfffIIIffffII",
        proj_flags,
        proj_type,
        0.0,      # gravity
        10000.0,  # speed
        4096.0,   # range
        0,        # light
        0,        # muzzleFlashLight
        0.0,      # tracerChance
        0.0,      # explosionProximity
        0.0,      # explosionTimer
        0,        # explosion
        0,        # sound
        0.0,      # muzzleFlashDuration
        0.05,     # fadeOutTime
        force,    # force
        0,        # countdownSound
        0,        # deactivateSound
        0,        # defaultWeaponSource
        0.0,      # coneSpread
        radius,   # collisionRadius
        0.0,      # lifetime
        0.0,      # relaunchInterval
        0,        # decalData
        0,        # collisionLayer
    )
    assert len(data_payload) == 92, f"PROJ DATA must be 92 bytes, got {len(data_payload)}"
    data = pack_subrecord(b"DATA", data_payload)
    nam1 = pack_subrecord(b"NAM1", b"\x00")  # Muzzle flash model (empty, required subrecord)
    vnam = pack_subrecord(b"VNAM", struct.pack("<I", 1))  # Sound level: Normal

    return pack_record(b"PROJ", fid, edid + obnd + full + modl + data + nam1 + vnam)


def build_mgef_record(fid: int, name: str, title: str, projectile: int = 0) -> bytes:
    edid = pack_subrecord(b"EDID", pack_zstring(name + "Effect"))
    full = pack_subrecord(b"FULL", pack_zstring(title))
    # No duration or area. The harmless script archetype has no attached script.
    # A pulse is hostile, detrimental and freely repeatable (no NoRecast flag).
    mgef_flags = 0x200 | 0x800 | ((0x01 | 0x04) if projectile else (0x400 | 0x8000))
    data_payload = struct.pack(
        "<IfIiiHHIfIIIIffffIiIIIIiIIIfIfIIIIIIIff",
        mgef_flags,
        0.0,   # baseCost
        0,     # associatedItem
        20,    # magicSkill = Destruction (RE::ActorValue::kDestruction = 20)
        -1,    # resistValue = None (damages fire-immune enemies!)
        0,     # counterEffectCount
        0,     # padding
        0,     # light
        0.0,   # taperWeight
        0,     # hitShader
        0,     # enchantShader
        0,     # minimumSkillLevel
        0,     # spellmakingArea
        0.0,   # spellmakingCastingTime (instant!)
        0.0,   # taperCurve
        0.0,   # taperDuration
        0.0,   # secondAVWeight
        0 if projectile else 1,   # ValueModifier / Script
        24 if projectile else -1,  # Health / None
        projectile,
        0,     # explosion
        1,     # FireAndForget
        2 if projectile else 0,  # Aimed / Self
        -1,    # secondAV = None
        0,     # castingArt
        0,     # hitEffectArt
        0,     # impactDataSet
        0.1 if projectile else 0.0,  # skillUsageMult
        0,     # dualCastArt
        1.0,   # dualCastScale
        0,     # enchantArt
        0,     # unk1
        0,     # unk2
        0,     # equipAbility
        0,     # imageSpaceMod
        0,     # perk
        1,     # castingSoundLevel = Normal
        0.0,   # scriptAIDataScore
        0.0,   # scriptAIDataDelayTime
    )
    assert len(data_payload) == 152, f"MGEF DATA must be 152 bytes, got {len(data_payload)}"
    data = pack_subrecord(b"DATA", data_payload)
    dnam = pack_subrecord(b"DNAM", pack_zstring(
        "Deals <mag> slicing damage." if projectile else
        "Cast to toggle twin beams. Drains stamina while active."
    ))
    return pack_record(b"MGEF", fid, edid + full + data + dnam)


def build_spel_record(fid: int, name: str, title: str, effect: int, damage: float = 0) -> bytes:
    edid = pack_subrecord(b"EDID", pack_zstring(name + "Spell"))
    obnd = pack_subrecord(b"OBND", struct.pack("<6h", 0, 0, 0, 0, 0, 0))
    full = pack_subrecord(b"FULL", pack_zstring(title))
    etyp = pack_subrecord(b"ETYP", struct.pack("<I", FORM_EITHER_HAND))
    description = ("Toggle wide twin beams wreathed in red mist. Drains stamina faster."
                   if fid == FORM_SPEL_OVERDRIVE else
                   "Toggle twin crimson eye beams. Drains stamina while active.")
    desc = pack_subrecord(b"DESC", pack_zstring("" if damage else description))
    # Manual zero Magicka cost, zero charge, FireAndForget, Aimed / Self.
    spit = pack_subrecord(b"SPIT", struct.pack(
        "<IIIfIIffI", 0, 1, 0, 0.0, 1, 2 if damage else 0, 0.0, 4096.0 if damage else 0.0, 0
    ))
    efid = pack_subrecord(b"EFID", struct.pack("<I", effect))
    efit = pack_subrecord(b"EFIT", struct.pack("<fII", damage, 0, 0))
    return pack_record(b"SPEL", fid, edid + obnd + full + etyp + desc + spit + efid + efit)


def build_plugin() -> bytes:
    normal, strong = "Heat Vision", "Heat Vision - Overdrive"
    projectiles = (
        build_proj_record(FORM_PROJ_HEAT_VISION, "HV_HeatVision", 2.0, 2.0)
        + build_proj_record(FORM_PROJ_OVERDRIVE, "HV_Overdrive", 4.0, 4.0)
    )
    effects = (
        build_mgef_record(FORM_MGEF_HEAT_VISION, "HV_HeatVision", normal, FORM_PROJ_HEAT_VISION)
        + build_mgef_record(FORM_TOGGLE, "HV_Toggle", normal)
        + build_mgef_record(FORM_TOGGLE_OVERDRIVE, "HV_ToggleOverdrive", strong)
        + build_mgef_record(FORM_MGEF_OVERDRIVE, "HV_Overdrive", strong, FORM_PROJ_OVERDRIVE)
    )
    spells = (
        build_spel_record(FORM_SPEL_HEAT_VISION, "HV_HeatVision", normal, FORM_TOGGLE)
        + build_spel_record(FORM_SPEL_OVERDRIVE, "HV_Overdrive", strong, FORM_TOGGLE_OVERDRIVE)
        + build_spel_record(FORM_PULSE, "HV_Pulse", normal, FORM_MGEF_HEAT_VISION, 9.0)
        + build_spel_record(FORM_PULSE_OVERDRIVE, "HV_PulseOverdrive", strong, FORM_MGEF_OVERDRIVE, 18.0)
    )
    header = build_tes4_header(num_records=13, next_object_id=0x80A)
    return header + pack_grup(b"PROJ", projectiles) + pack_grup(b"MGEF", effects) + pack_grup(b"SPEL", spells)


def verify_plugin(data: bytes) -> None:
    """Self-test parser verifying TES4 header, ESL flag, GRUP sizes, and record integrity."""
    offset = 0
    total = len(data)
    assert total > 24, "Plugin too small"

    # Parse TES4
    tag, size, flags, fid, _, ver, _ = struct.unpack_from("<4sIIIIHH", data, offset)
    assert tag == b"TES4", f"Expected TES4, got {tag!r}"
    assert ver == FORM_VERSION, f"Expected form version {FORM_VERSION}, got {ver}"
    assert (flags & 0x0200) != 0, "Missing ESL (Light) flag 0x0200!"
    offset += 24 + size

    found_records = {}
    while offset < total:
        gtag, gsize, glabel, gtype, _, _ = struct.unpack_from("<4sI4sIII", data, offset)
        assert gtag == b"GRUP", f"Expected GRUP at {offset}, got {gtag!r}"
        assert gtype == 0, f"Expected top-level GRUP type 0, got {gtype}"
        gend = offset + gsize
        assert gend <= total, f"GRUP {glabel!r} overflows file"
        rec_off = offset + 24
        while rec_off < gend:
            rtag, rsize, rflags, rfid, _, rver, _ = struct.unpack_from("<4sIIIIHH", data, rec_off)
            assert rtag == glabel, f"Record {rtag!r} inside GRUP {glabel!r}"
            assert rver == FORM_VERSION, f"Record {rtag!r} has wrong form version {rver}"
            assert (rfid >> 24) == 0x01, f"New record FormID {rfid:#010x} must have master index 0x01!"
            assert 0x800 <= (rfid & 0xFFFFFF) <= 0xFFF, f"ESL local FormID {rfid:#010x} out of valid ESL range 0x800..0xFFF!"
            sub_off = rec_off + 24
            sub_end = sub_off + rsize
            assert sub_end <= gend, f"Record {rtag!r} overflows GRUP"
            subs = {}
            while sub_off < sub_end:
                stag, ssize = struct.unpack_from("<4sH", data, sub_off)
                subs[stag] = data[sub_off + 6:sub_off + 6 + ssize]
                sub_off += 6 + ssize
            assert sub_off == sub_end, f"Subrecord length mismatch in {rtag!r}"
            found_records[(rtag, rfid)] = subs
            rec_off = sub_end
        offset = gend

    assert offset == total, f"Trailing bytes after last GRUP: {total - offset}"
    assert len(found_records) == 10
    for spell_id, effect_id, proj_id, magnitude in [
        (FORM_SPEL_HEAT_VISION, FORM_TOGGLE, 0, 0),
        (FORM_SPEL_OVERDRIVE, FORM_TOGGLE_OVERDRIVE, 0, 0),
        (FORM_PULSE, FORM_MGEF_HEAT_VISION, FORM_PROJ_HEAT_VISION, 9),
        (FORM_PULSE_OVERDRIVE, FORM_MGEF_OVERDRIVE, FORM_PROJ_OVERDRIVE, 18),
    ]:
        spell = found_records[b"SPEL", spell_id]
        assert struct.unpack("<I", spell[b"EFID"]) == (effect_id,)
        assert struct.unpack("<fII", spell[b"EFIT"]) == (magnitude, 0, 0)
        assert struct.unpack_from("<IIIfII", spell[b"SPIT"]) == (0, 1, 0, 0, 1, 2 if proj_id else 0)
        effect = found_records[b"MGEF", effect_id][b"DATA"]
        assert struct.unpack_from("<IiIIII", effect, 64) == (
            0 if proj_id else 1, 24 if proj_id else -1, proj_id, 0, 1, 2 if proj_id else 0)
        if proj_id:
            assert (b"PROJ", proj_id) in found_records
    print(f"[OK] Verified SkyrimVRHeatVision.esp ({total} bytes, ESL FormVersion {FORM_VERSION}):")
    for (rtag, rfid), subs in found_records.items():
        sub_summary = ", ".join(f"{t.decode()}({len(s)}B)" for t, s in subs.items())
        print(f"     {rtag.decode()} 0x{rfid:06X}: {sub_summary}")


def main() -> int:
    parser = argparse.ArgumentParser(description="Build SkyrimVRHeatVision.esp (ESL)")
    parser.add_argument(
        "-o",
        "--output",
        type=Path,
        default=Path("dist/SkyrimVRHeatVision.esp"),
        help="Output path for the generated .esp",
    )
    args = parser.parse_args()

    blob = build_plugin()
    verify_plugin(blob)

    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(blob)
    print(f"[OK] Wrote {args.output} ({len(blob)} bytes)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
