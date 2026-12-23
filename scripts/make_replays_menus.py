#!/usr/bin/env python3
"""The MATCH REPLAYS screen's two menus (src/replays_menu.c, docs/SAVE_DATA.md "Match replays"):
bin/data_json/menus/openswos/matchReplaysMenu.json and searchReplaysMenu.json. The entries' order
is the enums' of src/replays_menu.c; texts, colours and most neighbours are set there."""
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


def list_menu():
    y0 = 22
    items = [entry("header", 32, 0, 240, 15, " ", 7, 1)]
    # a row's own entry has no background: the cursor is a frame round the whole row
    items += [entry("row_%02d" % i, -5, y0 - 1 + i * 10, 304, 11, func="matchReplays_Row") for i in range(ROWS)]
    for i in range(ROWS):
        y = y0 + i * 10
        # what it was on the left, the day on the right (the order of the entries is replays_menu.c's)
        items += [entry("date_%02d" % i, 238, y, 60, 9, " ", 5, flags=RIGHT), entry("one_%02d" % i, 55, y, 78, 9, " ", 5, flags=RIGHT),
                  entry("score_%02d" % i, 134, y, 24, 9, " ", 4), entry("two_%02d" % i, 159, y, 78, 9, " ", 5, flags=LEFT),
                  entry("kind_%02d" % i, -4, y, 58, 9, " ", 9, flags=LEFT)]
        if not i:                       # the texts' colours by what the match was (the first row's: all rows')
            for cell in items[-5:-1]:
                cell["state_colors"] = {k + "_text": 2 for k in ("ranked", "league", "cup", "friendly", "swos2020",
                                                                 "local", "unknown", "damaged")}
            items[-1]["state_colors"] = {"ranked_text": 6, "league_text": 15, "cup_text": 15, "friendly_text": 1,
                                         "swos2020_text": 13, "local_text": 2, "unknown_text": 2, "damaged_text": 10}
    items += [entry("info", -8, 164, 320, 8, own_text=True),
              entry("exit", 2, 180, 68, 15, "EXIT", 10, func="SetExitMenuFlag"),
              entry("sort", 76, 180, 74, 15, " ", 13, func="matchReplays_Sort"),
              entry("search", 156, 180, 68, 15, "SEARCH", 13, func="matchReplays_Search"),
              entry("delete", 230, 180, 68, 15, "DELETE", 4, func="matchReplays_Delete"),
              entry("up", 301, y0, 8, 14, sprite=183, func="matchReplays_Up"),
              entry("down", 301, y0 + 10 * ROWS - 15, 8, 14, sprite=184, func="matchReplays_Down")]
    save("matchReplaysMenu", "matchReplays", items, 1)


def search_menu():
    items = [entry("header", 72, 0, 160, 15, "SEARCH REPLAYS", 7, 1),
             entry("textLabel", -4, 24, 140, 9, "PLAYER, TEAM OR COMPETITION"),
             entry("text", -4, 36, 140, 12, " ", 13, func="searchReplays_Text"),
             entry("showLabel", -4, 54, 140, 9, "SHOW")]
    for i, name in enumerate(("ALL", "RANKED", "LEAGUE / CUP", "FRIENDLY", "OFFLINE", "SWOS 2020")):
        items.append(entry("kind_%d" % i, -4 + 72 * (i % 2), 66 + 16 * (i // 2), 68, 13, name, 4, func="searchReplays_Kind"))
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


list_menu()
search_menu()
