import os
import re
import struct

BIG_PATH = r"F:\CCGenerals\Command and Conquer Generals\Window.big"
OUT_PATHS = [
    r"F:\CCGenerals\_coop_work\generals-coop\assets\Window\Menus\CoopLobbyMenu.wnd",
    r"F:\CCGenerals\Command and Conquer Generals\Window\Menus\CoopLobbyMenu.wnd",
]


def read_wnd_from_big(big_path: str, wnd_suffix: str) -> str:
    with open(big_path, "rb") as f:
        magic, size, count, first = struct.unpack(">4sIII", f.read(16))
        entries = []
        for _ in range(count):
            off, sz = struct.unpack(">II", f.read(8))
            name = bytearray()
            while True:
                b = f.read(1)
                if b == b"\x00" or not b:
                    break
                name.append(b[0])
            entries.append((name.decode("latin1"), off, sz))
        for name, off, sz in entries:
            if name.lower().endswith(wnd_suffix.lower()):
                f.seek(off)
                return f.read(sz).decode("latin1", errors="replace")
    raise FileNotFoundError(wnd_suffix)


def extract_window_block(wnd_text: str, exact_name: str) -> str:
    """Extract a full WINDOW ... END block (including nested CHILD blocks) by NAME."""
    marker = f'NAME = "{exact_name}";'
    idx = wnd_text.find(marker)
    if idx == -1:
        raise ValueError(f"Widget not found: {exact_name}")
    # Find enclosing WINDOW line before idx
    start = wnd_text.rfind("\n", 0, idx)
    while start > 0:
        prev_nl = wnd_text.rfind("\n", 0, start)
        line = wnd_text[prev_nl + 1 : start].strip()
        if line == "WINDOW":
            start = prev_nl + 1
            break
        start = prev_nl
    # Walk forward counting WINDOW / END nesting
    pos = start
    depth = 0
    end_pos = -1
    for m in re.finditer(r"(?m)^\s*(WINDOW|END)\s*$", wnd_text[start:]):
        tok = m.group(1)
        if tok == "WINDOW":
            depth += 1
        else:
            depth -= 1
            if depth == 0:
                end_pos = start + m.end()
                break
    if end_pos == -1:
        raise ValueError(f"Unbalanced WINDOW/END for {exact_name}")
    return wnd_text[start:end_pos]


def patch_widget(
    block: str,
    new_name: str,
    rect: tuple[int, int, int, int],
    *,
    text: str | None = None,
    status: str | None = None,
    font_size: int | None = None,
    header_template: str | None = None,
    centered: int | None = None,
    enabled_color: str | None = None,
    enabled_border: str | None = None,
    text_color_enabled: str | None = None,
    strip_text: bool = False,
) -> str:
    x1, y1, x2, y2 = rect
    # Replace only the FIRST (outer) NAME and SCREENRECT
    out = re.sub(
        r'NAME\s*=\s*"[^"]+";',
        f'NAME = "CoopLobbyMenu.wnd:{new_name}";',
        block,
        count=1,
    )
    out = re.sub(
        r"SCREENRECT\s*=\s*UPPERLEFT:\s*-?\d+\s+-?\d+,\s*BOTTOMRIGHT:\s*-?\d+\s+-?\d+,\s*CREATIONRESOLUTION:\s*\d+\s+\d+;",
        f"SCREENRECT = UPPERLEFT: {x1} {y1},\n"
        f"                   BOTTOMRIGHT: {x2} {y2},\n"
        f"                   CREATIONRESOLUTION: 800 600;",
        out,
        count=1,
    )
    # Also rename any child widget names so they don't collide across cloned comboboxes/listboxes
    parts = out.split("\n")
    first_name_seen = False
    fixed_lines = []
    child_idx = 0
    for line in parts:
        if 'NAME = "' in line:
            if not first_name_seen:
                first_name_seen = True
                fixed_lines.append(line)
            else:
                child_idx += 1
                fixed_lines.append(
                    re.sub(
                        r'NAME\s*=\s*"[^"]+";',
                        f'NAME = "CoopLobbyMenu.wnd:{new_name}_c{child_idx}";',
                        line,
                    )
                )
        else:
            fixed_lines.append(line)
    out = "\n".join(fixed_lines)

    if strip_text:
        out = re.sub(r'(?m)^\s*TEXT\s*=\s*"[^"]*";\r?\n?', "", out, count=1)
    elif text is not None:
        if re.search(r'(?m)^\s*TEXT\s*=', out):
            out = re.sub(r'TEXT\s*=\s*"[^"]*";', f'TEXT = "{text}";', out, count=1)
        else:
            out = re.sub(
                r"(TOOLTIPDELAY\s*=\s*-?\d+;)",
                rf'\1\n      TEXT = "{text}";',
                out,
                count=1,
            )

    if status is not None:
        out = re.sub(r"STATUS\s*=\s*[^;]+;", f"STATUS = {status};", out, count=1)

    if font_size is not None:
        out = re.sub(
            r'FONT\s*=\s*NAME:\s*"[^"]+",\s*SIZE:\s*\d+,\s*BOLD:\s*\d+;',
            f'FONT = NAME: "Arial", SIZE: {font_size}, BOLD: 0;',
            out,
            count=1,
        )

    if header_template is not None:
        out = re.sub(
            r'HEADERTEMPLATE\s*=\s*"[^"]+";',
            f'HEADERTEMPLATE = "{header_template}";',
            out,
            count=1,
        )

    if centered is not None:
        out = re.sub(
            r"STATICTEXTDATA\s*=\s*CENTERED:\s*\d+;",
            f"STATICTEXTDATA = CENTERED: {centered};",
            out,
            count=1,
        )

    if enabled_color is not None and enabled_border is not None:
        out = re.sub(
            r"ENABLEDDRAWDATA\s*=\s*IMAGE:\s*[A-Za-z0-9_-]+,\s*COLOR:\s*\d+\s+\d+\s+\d+\s+\d+,\s*BORDERCOLOR:\s*\d+\s+\d+\s+\d+\s+\d+,",
            f"ENABLEDDRAWDATA = IMAGE: NoImage, COLOR: {enabled_color}, BORDERCOLOR: {enabled_border},",
            out,
            count=1,
        )

    if text_color_enabled is not None:
        out = re.sub(
            r"TEXTCOLOR\s*=\s*ENABLED:\s*\d+\s+\d+\s+\d+\s+\d+,",
            f"TEXTCOLOR = ENABLED:  {text_color_enabled},",
            out,
            count=1,
        )

    return out


def make_static_box(
    tpl_static: str,
    name: str,
    rect: tuple[int, int, int, int],
    *,
    font_size: int = 10,
    centered: int = 0,
    with_border: bool = False,
    text_color: str = "235 225 190 255",
    header_template: str = "[NONE]",
) -> str:
    status = "ENABLED+BORDER+NOINPUT+NOFOCUS" if with_border else "ENABLED+NOINPUT+NOFOCUS"
    bg = "8 10 14 195" if with_border else "0 0 0 0"
    brd = "198 156 42 220" if with_border else "0 0 0 0"
    return patch_widget(
        tpl_static,
        name,
        rect,
        strip_text=True,
        status=status,
        font_size=font_size,
        header_template=header_template,
        centered=centered,
        enabled_color=bg,
        enabled_border=brd,
        text_color_enabled=text_color,
    )


def main() -> None:
    lan_wnd = read_wnd_from_big(BIG_PATH, "LanGameOptionsMenu.wnd")

    tpl_title = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:StaticTextTitle")
    tpl_btn_start = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:ButtonStart")
    tpl_btn_small = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:ButtonSelectMap")
    tpl_btn_emote = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:ButtonEmote")
    tpl_ready = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:ButtonAccept0")
    tpl_combo = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:ComboBoxPlayerTemplate0")
    tpl_listbox = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:ListboxChatWindowLanGame")
    tpl_textentry = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:TextEntryChat")
    tpl_map = extract_window_block(lan_wnd, "LanGameOptionsMenu.wnd:MapWindow")
    tpl_map = re.sub(r"(?s)\n\s*CHILD\b.*?ENDALLCHILDREN", "", tpl_map)

    children = []

    # 1. Header
    children.append(
        patch_widget(
            tpl_title,
            "StaticTextTitle",
            (54, 46, 440, 78),
            strip_text=True,
        )
    )
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextSteamStatus",
            (446, 52, 746, 74),
            font_size=10,
            centered=0,
            with_border=False,
            text_color="160 215 255 255",
        )
    )

    # 2. Left column: Squad (4 slots)
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextSquadHeader",
            (56, 84, 420, 102),
            font_size=11,
            text_color="255 196 36 255",
        )
    )
    for i in range(4):
        y = 106 + i * 23
        children.append(
            patch_widget(
                tpl_ready,
                f"ButtonReady{i}",
                (56, y + 2, 72, y + 18),
                status="ENABLED+IMAGE+NOINPUT+NOFOCUS",
            )
        )
        children.append(
            make_static_box(
                tpl_title,
                f"StaticPlayerName{i}",
                (78, y, 248, y + 20),
                font_size=10,
                with_border=True,
                text_color="255 255 255 255",
            )
        )
        children.append(
            make_static_box(
                tpl_title,
                f"StaticPlayerRole{i}",
                (252, y, 334, y + 20),
                font_size=10,
                centered=1,
                with_border=True,
                text_color="245 205 80 255",
            )
        )
        children.append(
            make_static_box(
                tpl_title,
                f"StaticPlayerState{i}",
                (338, y, 420, y + 20),
                font_size=10,
                centered=1,
                with_border=True,
                text_color="175 230 165 255",
            )
        )

    # Invite / Copy ID buttons directly below 4th slot
    children.append(
        patch_widget(
            tpl_btn_small,
            "ButtonInvite",
            (56, 204, 234, 232),
            strip_text=True,
            font_size=11,
            header_template="[NONE]",
        )
    )
    children.append(
        patch_widget(
            tpl_btn_small,
            "ButtonCopyId",
            (242, 204, 420, 232),
            strip_text=True,
            font_size=11,
            header_template="[NONE]",
        )
    )

    # 3. Left column bottom: Lobby Settings
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextSettingsHeader",
            (56, 242, 420, 260),
            font_size=11,
            text_color="255 196 36 255",
        )
    )
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextAiLabel",
            (56, 265, 178, 285),
            font_size=10,
            text_color="230 220 190 255",
        )
    )
    children.append(
        patch_widget(
            tpl_btn_small,
            "ButtonAutoScale",
            (56, 292, 234, 316),
            strip_text=True,
            font_size=10,
            header_template="[NONE]",
        )
    )
    children.append(
        patch_widget(
            tpl_btn_small,
            "ButtonBriefings",
            (242, 292, 420, 316),
            strip_text=True,
            font_size=10,
            header_template="[NONE]",
        )
    )
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextAiSummary",
            (56, 320, 420, 344),
            font_size=9,
            with_border=True,
            text_color="195 215 240 255",
        )
    )

    # 4. Right column: Mode tabs + Campaign/Mission/Preview OR Saves List
    children.append(
        patch_widget(
            tpl_btn_small,
            "ButtonTabNewGame",
            (436, 84, 588, 110),
            strip_text=True,
            font_size=11,
            header_template="[NONE]",
        )
    )
    children.append(
        patch_widget(
            tpl_btn_small,
            "ButtonTabLoadSave",
            (594, 84, 746, 110),
            strip_text=True,
            font_size=11,
            header_template="[NONE]",
        )
    )

    # Mode: New Game (Preview placed BEFORE comboboxes so dropdown lists render ON TOP!)
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextCampaignLabel",
            (436, 118, 518, 138),
            font_size=10,
            text_color="230 220 190 255",
        )
    )
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextMissionLabel",
            (436, 146, 518, 166),
            font_size=10,
            text_color="230 220 190 255",
        )
    )
    # Preview frame (dark bordered container) + centered emblem/art inside
    children.append(
        make_static_box(
            tpl_title,
            "WindowPreviewBg",
            (436, 176, 746, 344),
            font_size=10,
            with_border=True,
        )
    )
    children.append(
        patch_widget(
            tpl_map,
            "WindowPreview",
            (515, 184, 667, 336),
            status="ENABLED+IMAGE+NOINPUT+NOFOCUS",
        )
    )

    # Mode: Load Save (hidden initially; shown when ButtonTabLoadSave is active)
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextSavesHeader",
            (436, 118, 746, 136),
            font_size=10,
            text_color="255 196 36 255",
        )
    )
    children.append(
        patch_widget(
            tpl_listbox,
            "ListboxSaves",
            (436, 140, 746, 344),
            status="ENABLED+BORDER",
            font_size=10,
            header_template="[NONE]",
        )
    )

    # 5. Mission Description Box
    children.append(
        make_static_box(
            tpl_title,
            "StaticTextMissionDesc",
            (56, 352, 746, 394),
            font_size=10,
            with_border=True,
            text_color="245 232 185 255",
        )
    )

    # 6. Lobby Chat + Input
    children.append(
        patch_widget(
            tpl_listbox,
            "ListboxChat",
            (56, 400, 746, 474),
            status="ENABLED+BORDER",
            font_size=10,
            header_template="[NONE]",
        )
    )
    children.append(
        patch_widget(
            tpl_textentry,
            "TextEntryChat",
            (56, 480, 702, 502),
            strip_text=True,
            font_size=10,
            header_template="[NONE]",
        )
    )
    children.append(
        patch_widget(
            tpl_btn_emote,
            "ButtonChatSend",
            (708, 480, 746, 502),
        )
    )

    # 7. Footer Start / Back buttons
    children.append(
        patch_widget(
            tpl_btn_start,
            "ButtonStart",
            (56, 512, 260, 548),
            strip_text=True,
        )
    )
    children.append(
        patch_widget(
            tpl_btn_start,
            "ButtonBack",
            (542, 512, 746, 548),
            strip_text=True,
        )
    )

    # 8. Comboboxes LAST in child order so their dropdown lists always render ABOVE every other widget!
    # Also keep original STATUS (with IMAGE) so native black/gold combobox art renders instead of red fallback.
    children.append(
        patch_widget(
            tpl_combo,
            "ComboBoxAiPreset",
            (182, 264, 420, 286),
        )
    )
    children.append(
        patch_widget(
            tpl_combo,
            "ComboBoxMission",
            (522, 145, 746, 167),
        )
    )
    children.append(
        patch_widget(
            tpl_combo,
            "ComboBoxCampaign",
            (522, 117, 746, 139),
        )
    )

    # Assemble complete .wnd file with authentic root + GadgetParent frame
    header = """FILE_VERSION = 2;
STARTLAYOUTBLOCK
  LAYOUTINIT = CoopLobbyMenuInit;
  LAYOUTUPDATE = CoopLobbyMenuUpdate;
  LAYOUTSHUTDOWN = CoopLobbyMenuShutdown;
ENDLAYOUTBLOCK
WINDOW
  WINDOWTYPE = USER;
  SCREENRECT = UPPERLEFT: 0 0,
               BOTTOMRIGHT: 799 599,
               CREATIONRESOLUTION: 800 600;
  NAME = "CoopLobbyMenu.wnd:CoopLobbyMenuParent";
  STATUS = ENABLED+IMAGE+NOFOCUS;
  STYLE = USER;
  SYSTEMCALLBACK = "CoopLobbyMenuSystem";
  INPUTCALLBACK = "CoopLobbyMenuInput";
  TOOLTIPCALLBACK = "[None]";
  DRAWCALLBACK = "[None]";
  FONT = NAME: "Arial", SIZE: 12, BOLD: 0;
  HEADERTEMPLATE = "[NONE]";
  TOOLTIPDELAY = -1;
  TEXTCOLOR = ENABLED:  255 255 255 255, ENABLEDBORDER:  255 255 255 255,
              DISABLED: 255 255 255 255, DISABLEDBORDER: 255 255 255 255,
              HILITE:   255 255 255 255, HILITEBORDER:   255 255 255 255;
  ENABLEDDRAWDATA = IMAGE: MainMenuRuler, COLOR: 0 0 128 255, BORDERCOLOR: 254 254 254 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                    IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255;
  DISABLEDDRAWDATA = IMAGE: NoImage, COLOR: 64 64 64 255, BORDERCOLOR: 254 254 254 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                     IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255;
  HILITEDRAWDATA = IMAGE: NoImage, COLOR: 128 128 255 255, BORDERCOLOR: 254 254 254 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255,
                   IMAGE: NoImage, COLOR: 255 255 255 255, BORDERCOLOR: 255 255 255 255;
  CHILD
  WINDOW
    WINDOWTYPE = USER;
    SCREENRECT = UPPERLEFT: 42 41,
                 BOTTOMRIGHT: 758 558,
                 CREATIONRESOLUTION: 800 600;
    NAME = "CoopLobbyMenu.wnd:GadgetParent";
    STATUS = ENABLED+BORDER;
    STYLE = USER;
    SYSTEMCALLBACK = "PassMessagesToParentSystem";
    INPUTCALLBACK = "[None]";
    TOOLTIPCALLBACK = "[None]";
    DRAWCALLBACK = "[None]";
    FONT = NAME: "Arial", SIZE: 12, BOLD: 0;
    HEADERTEMPLATE = "[NONE]";
    TOOLTIPDELAY = -1;
    TEXTCOLOR = ENABLED:  255 255 255 0, ENABLEDBORDER:  255 255 255 0,
                DISABLED: 255 255 255 0, DISABLEDBORDER: 255 255 255 0,
                HILITE:   255 255 255 0, HILITEBORDER:   255 255 255 0;
    ENABLEDDRAWDATA = IMAGE: NoImage, COLOR: 4 6 10 205, BORDERCOLOR: 214 166 44 255,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                      IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0;
    DISABLEDDRAWDATA = IMAGE: NoImage, COLOR: 0 0 64 255, BORDERCOLOR: 0 0 0 255,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                       IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0;
    HILITEDRAWDATA = IMAGE: NoImage, COLOR: 0 0 255 255, BORDERCOLOR: 0 0 0 255,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0,
                     IMAGE: NoImage, COLOR: 255 255 255 0, BORDERCOLOR: 255 255 255 0;
    CHILD
"""
    body = "\n".join(children)
    footer = """
    ENDALLCHILDREN
  END
  ENDALLCHILDREN
END
"""
    full = (header + body + footer).replace("\r\n", "\n").replace("\r", "\n")
    for out_p in OUT_PATHS:
        os.makedirs(os.path.dirname(out_p), exist_ok=True)
        with open(out_p, "w", encoding="latin1", newline="\r\n") as f:
            f.write(full)
        print(f"Wrote {out_p} ({len(full)} bytes, {len(children)} widgets)")


if __name__ == "__main__":
    main()
