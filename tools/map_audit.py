"""Audit all C&C: Generals campaign maps from INI.big + maps.big."""
import os
import re
import struct
from dataclasses import dataclass, field
from typing import Dict, List, Tuple

GAME_DIR = r"F:\CCGenerals\Command and Conquer Generals"
INI_BIG = os.path.join(GAME_DIR, "INI.big")
MAPS_BIG = os.path.join(GAME_DIR, "maps.big")
OUT_MD = r"F:\CCGenerals\_coop_work\generals-coop\campaign_audit.md"


def read_big_index(path: str) -> Dict[str, Tuple[int, int]]:
    out = {}
    with open(path, "rb") as f:
        magic = f.read(4)
        assert magic in (b"BIGF", b"BIG4"), f"Bad BIG magic in {path}: {magic!r}"
        _, num_files, _ = struct.unpack(">III", f.read(12))
        for _ in range(num_files):
            off, sz = struct.unpack(">II", f.read(8))
            name = b""
            while True:
                c = f.read(1)
                if c in (b"\x00", b""):
                    break
                name += c
            out[name.decode("ascii", "replace").lower()] = (off, sz)
    return out


def read_big_file(path: str, index: Dict[str, Tuple[int, int]], entry: str) -> bytes:
    off, sz = index[entry.lower()]
    with open(path, "rb") as f:
        f.seek(off)
        return f.read(sz)


def refpack_decompress(src: bytes) -> bytes:
    if src[:4] != b"EAR\x00":
        return src
    uncomp_size = struct.unpack_from("<I", src, 4)[0]
    pos = 8
    hdr = struct.unpack_from(">H", src, pos)[0]
    pos += 2
    if (hdr & 0x3EFF) == 0x10FB:
        pos += 4 if (hdr & 0x8000) else 3
    out = bytearray()
    while pos < len(src):
        b0 = src[pos]
        pos += 1
        if (b0 & 0x80) == 0:
            b1 = src[pos]
            pos += 1
            lit = b0 & 3
            cl = ((b0 & 0x1C) >> 2) + 3
            off = ((b0 & 0x60) << 3) + b1 + 1
        elif (b0 & 0x40) == 0:
            b1, b2 = src[pos], src[pos + 1]
            pos += 2
            lit = (b1 >> 6) & 3
            cl = (b0 & 0x3F) + 4
            off = ((b1 & 0x3F) << 8) + b2 + 1
        elif (b0 & 0x20) == 0:
            b1, b2, b3 = src[pos], src[pos + 1], src[pos + 2]
            pos += 3
            lit = b0 & 3
            cl = ((b0 & 0x0C) << 6) + b3 + 5
            off = ((b0 & 0x10) << 12) + (b1 << 8) + b2 + 1
        elif b0 < 0xFC:
            lit = ((b0 & 0x1F) + 1) * 4
            cl = 0
            off = 0
        else:
            lit = b0 & 3
            out.extend(src[pos : pos + lit])
            break
        out.extend(src[pos : pos + lit])
        pos += lit
        for _ in range(cl):
            out.append(out[-off])
    assert len(out) == uncomp_size, f"RefPack size mismatch {len(out)} != {uncomp_size}"
    return bytes(out)


def read_dict(buf: bytes, pos: int, labels: Dict[int, str]) -> Tuple[Dict[str, object], int]:
    num_pairs = struct.unpack_from("<H", buf, pos)[0]
    pos += 2
    d: Dict[str, object] = {}
    for _ in range(num_pairs):
        kt = struct.unpack_from("<I", buf, pos)[0]
        pos += 4
        dtype = kt & 0xFF
        key_id = kt >> 8
        key = labels.get(key_id, f"key_{key_id}")
        if dtype == 0:
            val = buf[pos] != 0
            pos += 1
        elif dtype == 1:
            val = struct.unpack_from("<i", buf, pos)[0]
            pos += 4
        elif dtype == 2:
            val = struct.unpack_from("<f", buf, pos)[0]
            pos += 4
        elif dtype == 3:
            slen = struct.unpack_from("<H", buf, pos)[0]
            pos += 2
            val = buf[pos : pos + slen].decode("latin1", "replace")
            pos += slen
        elif dtype == 4:
            slen = struct.unpack_from("<H", buf, pos)[0]
            pos += 2
            val = buf[pos : pos + slen * 2].decode("utf-16-le", "replace")
            pos += slen * 2
        else:
            raise ValueError(f"Unknown Dict dtype={dtype} for {key} at 0x{pos:x}")
        d[key] = val
    return d, pos


def read_ascii(buf: bytes, pos: int) -> Tuple[str, int]:
    slen = struct.unpack_from("<H", buf, pos)[0]
    pos += 2
    return buf[pos : pos + slen].decode("latin1", "replace"), pos + slen


def read_build_list_item(buf: bytes, pos: int, ver: int) -> int:
    # BuildListInfo::parseDataChunk in Generals
    _, pos = read_ascii(buf, pos)  # buildingName
    _, pos = read_ascii(buf, pos)  # templateName
    pos += 12  # Coord3D location (3 floats)
    pos += 4   # angle
    pos += 1   # initiallyBuilt
    pos += 4   # numRebuilds
    if ver >= 2:
        _, pos = read_ascii(buf, pos)  # script
        pos += 4  # health
        pos += 1  # whiner
        pos += 1  # unsellable
        pos += 1  # repairable
    return pos


@dataclass
class MapAudit:
    campaign: str
    mission: str
    map_path: str
    next_mission: str
    intro_movie: str
    sides: List[Dict[str, object]] = field(default_factory=list)
    local_player_refs: int = 0
    victory_actions: int = 0
    defeat_actions: int = 0
    quickvictory_actions: int = 0
    player_kill_actions: int = 0


def parse_campaign_ini(text: str) -> List[Tuple[str, str, str, str, str]]:
    missions = []
    cur_camp = None
    cur_miss = None
    fields: Dict[str, str] = {}
    for raw in text.splitlines():
        line = raw.split(";")[0].strip()
        if not line:
            continue
        if line.startswith("Campaign "):
            cur_camp = line.split(None, 1)[1]
        elif line.startswith("Mission "):
            cur_miss = line.split(None, 1)[1]
            fields = {}
        elif line.upper() == "END":
            if cur_miss:
                missions.append((
                    cur_camp or "",
                    cur_miss,
                    fields.get("Map", ""),
                    fields.get("NextMission", ""),
                    fields.get("IntroMovie", ""),
                ))
                cur_miss = None
            else:
                cur_camp = None
        elif cur_miss:
            parts = line.replace("=", " ").split(None, 1)
            if len(parts) == 2:
                fields[parts[0]] = parts[1].strip()
    return missions


def audit_map(raw_map: bytes, campaign: str, mission: str, map_path: str, next_mission: str, intro_movie: str) -> MapAudit:
    dec = refpack_decompress(raw_map)
    assert dec[:4] == b"CkMp", f"Bad CkMp magic in {map_path}"
    pos = 4
    cnt = struct.unpack_from("<I", dec, pos)[0]
    pos += 4
    labels: Dict[int, str] = {}
    for _ in range(cnt):
        nl = dec[pos]
        pos += 1
        lbl = dec[pos : pos + nl].decode("ascii", "replace")
        pos += nl
        lid = struct.unpack_from("<I", dec, pos)[0]
        pos += 4
        labels[lid] = lbl

    audit = MapAudit(campaign, mission, map_path, next_mission, intro_movie)
    while pos + 10 <= len(dec):
        cid, cver, csz = struct.unpack_from("<IHI", dec, pos)
        cname = labels.get(cid, "")
        cstart = pos + 10
        cend = cstart + csz
        if cname == "SidesList":
            p = cstart
            num_sides = struct.unpack_from("<I", dec, p)[0]
            p += 4
            for _ in range(num_sides):
                sdict, p = read_dict(dec, p, labels)
                nb = struct.unpack_from("<I", dec, p)[0]
                p += 4
                for _ in range(nb):
                    p = read_build_list_item(dec, p, cver)
                audit.sides.append(sdict)
            # Remainder of SidesList has Teams + PlayerScriptsList; scan ASCII strings & action types cleanly
            tail = dec[p:cend]
            audit.local_player_refs = tail.count(b"<Local Player")
            # Also parse PlayerScriptsList chunk if located via label id
            psl_id = next((k for k, v in labels.items() if v == "PlayerScriptsList"), None)
            if psl_id is not None:
                idx = tail.find(struct.pack("<I", psl_id))
                if idx != -1:
                    # Walk ScriptAction chunks inside PlayerScriptsList
                    # Format: ScriptAction chunk (id=sa_id, ver, sz) -> int actionType
                    sa_id = next((k for k, v in labels.items() if v == "ScriptAction"), None)
                    sa_af_id = next((k for k, v in labels.items() if v == "ScriptActionFalse"), None)
                    # Note: in Generals ScriptAction::ScriptActionType:
                    # Let's count exact ASCII strings or scan chunk tree
                    pass
        pos = cend
    return audit


def main() -> None:
    ini_idx = read_big_index(INI_BIG)
    maps_idx = read_big_index(MAPS_BIG)
    camp_ini = read_big_file(INI_BIG, ini_idx, r"data\ini\campaign.ini").decode("latin1", "replace")
    missions = parse_campaign_ini(camp_ini)

    lines = [
        "# C&C: Generals Campaign Map Audit",
        "",
        f"Total missions in `Campaign.ini`: **{len(missions)}**",
        "",
        "| Campaign | Mission | Map | Next | IntroMovie | Human Side(s) | AI Sides | `<Local Player>` refs |",
        "|---|---|---|---|---|---|---|---|",
    ]
    for camp, miss, mpath, nxt, mov in missions:
        raw = read_big_file(MAPS_BIG, maps_idx, mpath)
        a = audit_map(raw, camp, miss, mpath, nxt, mov)
        humans = [
            f"`{s.get('playerName') or '<neutral>'}` ({s.get('playerFaction','')})"
            for s in a.sides
            if s.get("playerIsHuman")
        ]
        ais = [
            str(s.get("playerName"))
            for s in a.sides
            if not s.get("playerIsHuman") and s.get("playerName")
        ]
        lines.append(
            f"| {camp} | {miss} | `{mpath}` | {nxt or '-'} | {mov or '-'} | "
            f"{', '.join(humans) or 'NONE'} | {len(ais)} ({', '.join(ais[:4])}{'...' if len(ais)>4 else ''}) | {a.local_player_refs} |"
        )
    with open(OUT_MD, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")
    print("\n".join(lines))


if __name__ == "__main__":
    main()
