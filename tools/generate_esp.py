#!/usr/bin/env python3
"""Generate SkyrimVRHeatVision.esp (Form Version 44, ESL-flagged Light Plugin).

Creates a 100% standalone, vanilla-safe Skyrim SE/VR ESL plugin containing:
  - PROJ 0x800 (HV_HeatVisionProjectile) : Hitscan Beam projectile pointing to
      Magic\\HeatVisionVR\\HeatVisionProjectile.nif
  - MGEF 0x801 (HV_HeatVisionEffect)     : Concentration, Aimed, untyped
      DamageHealth magic effect (Resist = None, no Fire keyword so it harms
      fire-immune enemies and lets Dismembering Framework handle deaths)
  - SPEL 0x802 (HV_HeatVisionSpell)      : 1-handed (EitherHand), instant
      (charge time 0.0), Concentration Aimed spell dealing 75 dmg/sec
      (matching vanilla Lightning Storm DPS; live-tunable via HeatVisionVR.ini)

All vanilla references are strictly from Skyrim.esm (master 0x00).
No vanilla records are edited, and no Papyrus quests/scripts are embedded,
making mid-game install, update, and uninstall completely safe.
"""

from __future__ import annotations

import argparse
import os
import struct
import sys
from pathlib import Path

# Skyrim.esm verified FormIDs
FORM_EITHER_HAND = 0x00013F44  # BGSEquipSlot: EitherHand
FORM_DESTRUCTION_MENU_OBJ = 0x000A6459  # Optional fallback (0 if omitted)

# Local ESL FormIDs:
#   Master 0x00 = Skyrim.esm
#   Master 0x01 = this plugin (SkyrimVRHeatVision.esp)
#   Low 12 bits 0x800..0xFFF = valid ESL light plugin range
FORM_PROJ_HEAT_VISION = 0x01000800
FORM_MGEF_HEAT_VISION = 0x01000801
FORM_SPEL_HEAT_VISION = 0x01000802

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


def build_proj_record() -> bytes:
    """Build PROJ (Beam) record (84-byte Skyrim SE DATA subrecord)."""
    edid = pack_subrecord(b"EDID", pack_zstring("HV_HeatVisionProjectile"))
    # OBND: 6x int16 (X1, Y1, Z1, X2, Y2, Z2)
    obnd = pack_subrecord(b"OBND", struct.pack("<6h", -8, -8, -8, 8, 8, 8))
    full = pack_subrecord(b"FULL", pack_zstring("Heat Vision Beam"))
    modl = pack_subrecord(b"MODL", pack_zstring(r"Magic\HeatVisionVR\HeatVisionProjectile.nif"))

    # PROJ DATA (92 bytes in Skyrim SE/VR; matches RE::BGSProjectileData on disk):
    #   uint16 flags        : 0x0001 (HitScan) | 0x0080 (Supersonic)
    #   uint16 types        : 0x0004 (Beam = 1 << 2)
    #   float  gravity      : 0.0
    #   float  speed        : 10000.0 (instant beam hitscan)
    #   float  range        : 4096.0 (matches Lightning Storm)
    #   uint32 light        : 0
    #   uint32 muzzleLight  : 0
    #   float  tracerChance : 0.0
    #   float  explProx     : 0.0
    #   float  explTimer    : 0.0
    #   uint32 explosion    : 0
    #   uint32 sound        : 0 (wired from vanilla Lightning Storm/Flames at runtime by SKSE)
    #   float  muzzleDur    : 0.0
    #   float  fadeDur      : 0.15
    #   float  impactForce  : 1.5
    #   uint32 soundCountdown : 0
    #   uint32 soundDisable   : 0
    #   uint32 defaultWeap    : 0
    #   float  coneSpread   : 0.0
    #   float  collisionRad : 2.0
    #   float  lifetime     : 0.0
    #   float  relaunchInt  : 0.0
    #   uint32 decalData    : 0
    #   uint32 collisionLayer : 0
    proj_flags = 0x0001 | 0x0080  # kHitScan | kSupersonic
    proj_type = 0x0004  # kBeam (1 << 2)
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
        0.15,     # fadeOutTime
        1.5,      # force
        0,        # countdownSound
        0,        # deactivateSound
        0,        # defaultWeaponSource
        0.0,      # coneSpread
        2.0,      # collisionRadius
        0.0,      # lifetime
        0.0,      # relaunchInterval
        0,        # decalData
        0,        # collisionLayer
    )
    assert len(data_payload) == 92, f"PROJ DATA must be 92 bytes, got {len(data_payload)}"
    data = pack_subrecord(b"DATA", data_payload)
    nam1 = pack_subrecord(b"NAM1", b"\x00")  # Muzzle flash model (empty, required subrecord)
    vnam = pack_subrecord(b"VNAM", struct.pack("<I", 1))  # Sound level: Normal

    return pack_record(b"PROJ", FORM_PROJ_HEAT_VISION, edid + obnd + full + modl + data + nam1 + vnam)


def build_mgef_record() -> bytes:
    """Build MGEF record (152-byte Skyrim SE DATA subrecord).

    Untyped DamageHealth concentration aimed beam effect:
      - Resist Value = -1 (None) -> damages fire-immune enemies at full power
      - No MagicDamageFire keyword -> avoids FEC ash override, lets DF slice
      - School = Destruction (20), Skill Level = 0 (usable immediately)
    """
    edid = pack_subrecord(b"EDID", pack_zstring("HV_HeatVisionEffect"))
    full = pack_subrecord(b"FULL", pack_zstring("Heat Vision"))

    # MGEF flags (verified against RE::EffectSetting::EffectSettingData::Flag):
    #   1 << 0  (0x00000001) kHostile
    #   1 << 2  (0x00000004) kDetrimental
    #   1 << 9  (0x00000200) kNoDuration
    #   1 << 11 (0x00000800) kNoArea
    #   1 << 12 (0x00001000) kFXPersist
    #   1 << 17 (0x00020000) kNoRecast
    #   1 << 21 (0x00200000) kPowerAffectsMagnitude
    mgef_flags = (
        0x00000001  # kHostile
        | 0x00000004  # kDetrimental
        | 0x00000200  # kNoDuration
        | 0x00000800  # kNoArea
        | 0x00001000  # kFXPersist
        | 0x00020000  # kNoRecast
        | 0x00200000  # kPowerAffectsMagnitude
    )

    # MGEF DATA (152 bytes in Skyrim SE/VR):
    #   0x00 uint32 flags
    #   0x04 float  baseCost
    #   0x08 uint32 associatedItem
    #   0x0C int32  magicSkill        (20 = Destruction, -1 = None)
    #   0x10 int32  resistValue       (-1 = None! Untyped slicing heat!)
    #   0x14 uint16 counterEffectCount
    #   0x16 uint16 pad
    #   0x18 uint32 light
    #   0x1C float  taperWeight
    #   0x20 uint32 hitShader
    #   0x24 uint32 enchantShader
    #   0x28 uint32 minimumSkillLevel
    #   0x2C uint32 spellmakingArea
    #   0x30 float  spellmakingCastingTime
    #   0x34 float  taperCurve
    #   0x38 float  taperDuration
    #   0x3C float  secondAVWeight
    #   0x40 uint32 archetype         (0 = ValueModifier)
    #   0x44 int32  primaryAV         (24 = Health)
    #   0x48 uint32 projectile        (FORM_PROJ_HEAT_VISION)
    #   0x4C uint32 explosion
    #   0x50 uint32 castingType       (2 = Concentration)
    #   0x54 uint32 delivery          (2 = Aimed)
    #   0x58 int32  secondAV          (-1 = None)
    #   0x5C uint32 castingArt
    #   0x60 uint32 hitEffectArt
    #   0x64 uint32 impactDataSet
    #   0x68 float  skillUsageMult
    #   0x6C uint32 dualCastArt
    #   0x70 float  dualCastScale
    #   0x74 uint32 enchantArt
    #   0x78 uint32 unk1
    #   0x7C uint32 unk2
    #   0x80 uint32 equipAbility
    #   0x84 uint32 imageSpaceMod
    #   0x88 uint32 perk
    #   0x8C uint32 castingSoundLevel (1 = Normal)
    #   0x90 float  scriptAIDataScore
    #   0x94 float  scriptAIDataDelayTime
    data_payload = struct.pack(
        "<IfIiiHHIfIIIIffffIiIIIIiIIIfIfIIIIIIIff",
        mgef_flags,
        1.84,  # baseCost (~138 magicka/sec at magnitude 75, overridden live by INI)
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
        0,     # archetype = ValueModifier
        24,    # primaryAV = Health
        FORM_PROJ_HEAT_VISION,  # projectile
        0,     # explosion
        2,     # castingType = Concentration
        2,     # delivery = Aimed
        -1,    # secondAV = None
        0,     # castingArt
        0,     # hitEffectArt
        0,     # impactDataSet
        1.0,   # skillUsageMult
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
    dnam = pack_subrecord(
        b"DNAM",
        pack_zstring(
            "Projects twin crimson heat-vision beams dealing <mag> slicing damage per second. "
            "Cuts through enemies and triggers Dismembering Framework."
        ),
    )

    return pack_record(b"MGEF", FORM_MGEF_HEAT_VISION, edid + full + data + dnam)


def build_spel_record() -> bytes:
    """Build SPEL record (36-byte Skyrim SE SPIT + EFID/EFIT).

    1-handed (EitherHand), instant (chargeTime = 0.0), Concentration Aimed spell
    dealing 75 damage/sec (matches Lightning Storm DPS).
    """
    edid = pack_subrecord(b"EDID", pack_zstring("HV_HeatVisionSpell"))
    obnd = pack_subrecord(b"OBND", struct.pack("<6h", 0, 0, 0, 0, 0, 0))
    full = pack_subrecord(b"FULL", pack_zstring("Heat Vision"))
    etyp = pack_subrecord(b"ETYP", struct.pack("<I", FORM_EITHER_HAND))
    desc = pack_subrecord(
        b"DESC",
        pack_zstring("Twin beams of searing crimson heat vision that slice through foes."),
    )

    # SPIT (36 bytes):
    #   uint32 baseCost        : 138 (overridden live by HeatVisionVR.ini)
    #   uint32 flags           : 0x00000001 (ManualCostCalc) so INI cost works predictably
    #   uint32 type            : 0 (Spell)
    #   float  chargeTime      : 0.0 (instant!)
    #   uint32 castType        : 2 (Concentration)
    #   uint32 delivery        : 2 (Aimed)
    #   float  castDuration    : 0.0
    #   float  range           : 4096.0
    #   uint32 halfCostPerk    : 0
    spit_payload = struct.pack(
        "<IIIfIIffI",
        138,     # baseCost
        0x0001,  # flags: ManualCostCalc
        0,       # type: Spell
        0.0,     # chargeTime: instant
        2,       # castType: Concentration
        2,       # delivery: Aimed
        0.0,     # castDuration
        4096.0,  # range
        0,       # halfCostPerk
    )
    assert len(spit_payload) == 36, f"SPIT must be 36 bytes, got {len(spit_payload)}"
    spit = pack_subrecord(b"SPIT", spit_payload)

    efid = pack_subrecord(b"EFID", struct.pack("<I", FORM_MGEF_HEAT_VISION))
    # EFIT: float magnitude (75.0 = vanilla Lightning Storm DPS), uint32 area (0), uint32 duration (0)
    efit = pack_subrecord(b"EFIT", struct.pack("<fII", 75.0, 0, 0))

    return pack_record(b"SPEL", FORM_SPEL_HEAT_VISION, edid + obnd + full + etyp + desc + spit + efid + efit)


def build_plugin() -> bytes:
    proj = build_proj_record()
    mgef = build_mgef_record()
    spel = build_spel_record()

    grup_proj = pack_grup(b"PROJ", proj)
    grup_mgef = pack_grup(b"MGEF", mgef)
    grup_spel = pack_grup(b"SPEL", spel)

    # num_records in HEDR counts records + GRUPs (3 records + 3 GRUPs = 6)
    tes4 = build_tes4_header(num_records=6, next_object_id=0x00000803)
    return tes4 + grup_proj + grup_mgef + grup_spel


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
            subs = []
            while sub_off < sub_end:
                stag, ssize = struct.unpack_from("<4sH", data, sub_off)
                sub_off += 6 + ssize
                subs.append((stag, ssize))
            assert sub_off == sub_end, f"Subrecord length mismatch in {rtag!r}"
            found_records[(rtag, rfid)] = subs
            rec_off = sub_end
        offset = gend

    assert offset == total, f"Trailing bytes after last GRUP: {total - offset}"
    assert (b"PROJ", FORM_PROJ_HEAT_VISION) in found_records
    assert (b"MGEF", FORM_MGEF_HEAT_VISION) in found_records
    assert (b"SPEL", FORM_SPEL_HEAT_VISION) in found_records
    print(f"[OK] Verified SkyrimVRHeatVision.esp ({total} bytes, ESL FormVersion {FORM_VERSION}):")
    for (rtag, rfid), subs in found_records.items():
        sub_summary = ", ".join(f"{t.decode()}({s}B)" for t, s in subs)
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
