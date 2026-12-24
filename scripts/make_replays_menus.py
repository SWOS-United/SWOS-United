#!/usr/bin/env python3
"""The search of MATCH REPLAYS (src/replays_menu.c, docs/SAVE_DATA.md "Match replays"):
bin/data_json/menus/openswos/searchReplaysMenu.json. The entries' order is the enum's of
src/replays_menu.c; texts, colours and most neighbours are set there. The list's own menu,
matchReplaysMenu.json, is edited by hand."""
import json
import os

OUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "bin", "data_json", "menus", "openswos")
ROWS, PLAYERS = 14, 12
LEFT, RIGHT = "0x8000", "0x4000"


def entry(name, x, y, w, h, text=None, back=None, frame=0, flags="0x0", func=None, sprite=None, own_text=False):
    c = []
    if func:
        c.append({"op": "nav", "left": -1, "right": -1, "up": -1, "down": -1})
    if back is not None:
        c.append({"op": "colors", "frame_color": frame, "background_color": back})
    if text == "EXIT":                  # (the right mouse button's way back, src/menu_mouse.c)
        c.append({"op": "text", "flags": flags, "str": "_aExit"})
    elif text is not None:
        c.append({"op": "text", "flags": flags, "literal": text})
    elif own_text:
        c.append({"op": "text_no_ptr", "flags": flags})
    if sprite:
        c.append({"op": "sprite_fg", "index": sprite})
    if func:
        c.append({"op": "onselect_fire", "func": func})
    return {"kind": "entry", "name": name, "coords": {"x": x, "y": y, "w": w, "h": h}, "commands": c}


def save(name, prefix, items, default):
    menu = {"name": name, "menu_flags": {"dos_redraw": True}, "onInit": prefix + "_OnInit",
            "onReturn": None, "onDraw": prefix + "_OnDraw", "defaultEntry": default, "exports": {}, "items": items}
    with open(os.path.join(OUT, name + ".json"), "w", newline="\n") as f:
        json.dump(menu, f, indent=2)
        f.write("\n")


def search_menu():
    items = [entry("header", 72, 0, 160, 15, "SEARCH REPLAYS", 7, 1),
             entry("textLabel", -4, 24, 140, 9, "PLAYER, TEAM OR COMPETITION"),
             entry("text", -4, 36, 140, 12, " ", 13, func="searchReplays_Text"),
             entry("showLabel", -4, 54, 140, 9, "SHOW")]
    for i, name in enumerate(("ALL", "RANKED", "LEAGUE / CUP", "FRIENDLY", "OFFLINE", "SWOS 2020")):
        items.append(entry("kind_%d" % i, -4 + 72 * (i % 2), 66 + 16 * (i // 2), 68, 13, name, 4, func="searchReplays_Kind"))
        if not i:
            items[-1]["state_colors"] = {"selected": 14}        # the chosen one's, of all six
    items.append(entry("playersLabel", 156, 24, 140, 9, own_text=True))
    items += [entry("player_%02d" % i, 156, 36 + 11 * i, 108, 10, " ", 5, flags=LEFT, func="searchReplays_Player")
              for i in range(PLAYERS)]
    items += [entry("games_%02d" % i, 265, 36 + 11 * i, 30, 10, " ", 9) for i in range(PLAYERS)]
    items += [entry("up", 300, 36, 8, 14, sprite=183, func="searchReplays_Up"),
              entry("down", 300, 36 + 11 * PLAYERS - 15, 8, 14, sprite=184, func="searchReplays_Down"),
              entry("exit", 16, 180, 84, 15, "EXIT", 10, func="SetExitMenuFlag"),
              entry("all", 110, 180, 84, 15, "ALL REPLAYS", 13, func="searchReplays_All"),
              entry("search", 204, 180, 84, 15, "SEARCH NOW", 14, func="searchReplays_Now")]
    save("searchReplaysMenu", "searchReplays", items, 2)


search_menu()
