#!/usr/bin/env python3
"""Turn a recording of the Xbox 360 game into the `.swr` the replay rig reads.

The Xbox 360 game (Sensible World of Soccer, Xbox Live Arcade 2007) runs as a
native recompilation with a recorder in it (not part of this tree). One match
is a folder with two files:

    first.bin   the game's whole data range, 0x82490000..0x826E4B4C, as the
                match begins (record 0): the setup is read from it
    frames.bin  "XGDR", u32 version (2), u32 range count, the ranges (u32 lo,
                hi each), then per record: u32 number, 12 + 12 bytes of pad
                state (users 0 and 1), and the ranges' bytes. Header numbers
                little-endian; the game's memory as it is, big-endian.

Record 0 is the state the match starts from, record k the state after k frames
of the match loop. The rig compares after each of its own frames, so frame k of
the `.swr` is record k + 1 and the pad state of record k is the input of it.

That game is the DOS release's code and data, recompiled for a big-endian
machine: its structs are OURS field for field (Sprite 110 bytes in a 112 byte
slot, TeamGeneralInfo, TeamGame 1704), so the DOS frame layout in
rgd_schema.py describes it too. Only where a thing lives differs, and that is
this file's one table: ADDRESSES. Same output as rgd_convert.py --emit
(docs/TESTS.md section 6a), with two more setup values the rig knows:

    gameplay    "xbla": the style the recording is replayed in
    rand        seed, xor_index, xor_key: Rand's state at record 0 -- the
                game's own random numbers are played, not a pinned one
"""

import argparse
import json
import os
import struct
import sys

import rgd_schema as S
from rgd_convert import MAGIC, SWR_HEADER_SIZE, PACK

DATA_LO = 0x82490000

# ---- where things live in the Xbox 360 game ------------------------------
SPRITE_SLOT = 112
TEAM1_SPRITES = 0x824A6BB0          # 22 players, team 1's eleven first
# The recording's 33 sprites, in rgd_schema's order (the game's own list of
# all sprites, at 0x824AF288, has the same order as our allSpritesArray).
SPRITES = ([0x824A75C0, 0x824A7550, 0x824A78D0, 0x824A7940]                 # shadow, ball, goals
           + [TEAM1_SPRITES + SPRITE_SLOT * i for i in range(22)]
           + [0x824A6A60, 0x824A6AD0, 0x824A6980, 0x824A6B40]              # numbers, mark, booked
           + [0x824A5B88, 0x824A57A8, None])                              # referee, corner flag, name
TOP_INFO, BOTTOM_INFO = 0x824F1F98, 0x824F2030      # TeamGeneralInfo
TOP_GAME, BOTTOM_GAME = 0x8253A560, 0x8253AC08      # TeamGame
TOP_STATS, BOTTOM_STATS = 0x824F1F78, 0x824F1F88
SPRITES_TABLES = (0x82678160, 0x8267818C)
CAMERA_X, CAMERA_Y = 0x82539C50, 0x82539C58         # 16.16
# The clock: the units, the tens and the hundreds of the minute upwards from 0x824F1E64
# (0x824F1E61 counts something else: 59 through a minute). Ours: [1] hundreds, [2] tens, [3] units.
GAME_TIME = (0x824F1E61, 0x824F1E66, 0x824F1E65, 0x824F1E64)
TEAM1_GOALS, TEAM2_GOALS = 0x8253B4A0, 0x8253B4A4   # u16
GAME_STATE, GAME_STATE_PL = 0x824F20F0, 0x824F20EC  # u16
GAME_TICK = 0x824F1D10                              # u32, counts the match's frames
RAND_INDEX, RAND_SEED, RAND_KEY = 0x824F12FC, 0x824F12FD, 0x824F11DE    # u8 each
SELECTED_TEAMS = 0x82509E50                         # 2 x TeamFile (684): a friendly's two
MATCH_TEAMS = 0x8266B70C                            # 2 x pointer: the TeamFiles the match was given
PITCH_TYPE = 0x825433C0                             # its low byte (0x825433C1)
MIN_SUBSTITUTES, MAX_SUBSTITUTES = 0x8253B300, 0x8253B304   # u16: "3 from 5", the friendly's
PAD_FIRE_COUNTERS = (0x82539C8C, 0x82539C98)        # s16, pad 1 and pad 2 (0x8218D720 reads them)

# What the DOS recordings do not hold and this game's do, compared like the rest (the rig
# knows the names): Rand's state and the two timers a restart waits on.
EXTRA = (("rand_seed", "u8", RAND_SEED), ("rand_xor_index", "u8", RAND_INDEX),
         ("stoppage_timer_total", "u16", 0x824F20E4), ("stoppage_timer_active", "u16", 0x824F20E8),
         ("frame_count", "u16", 0x82539C0C), ("advert_index", "u16", 0x824F1E70),
         ("advert_slide_timer", "u16", 0x824F1E74), ("advert_line", "u16", 0x824F1E78))

TEAM_FILE = 684
# XINPUT_GAMEPAD buttons -> the recording's control bits (rgd_schema: up 1,
# down 2, left 4, right 8, fire 32, bench 64). The bench is the right shoulder button.
PAD_BITS = ((0x0001, 1), (0x0002, 2), (0x0004, 4), (0x0008, 8), (0x1000, 32), (0x0200, 64))

READ_BE = {"u8": ">B", "s8": ">b", "u16": ">H", "s16": ">h", "u32": ">I", "s32": ">i"}


class Recording:
    def __init__(self, folder):
        self.first = open(os.path.join(folder, "first.bin"), "rb").read()
        f = self.f = open(os.path.join(folder, "frames.bin"), "rb").read()
        if f[:4] != b"XGDR":
            raise SystemExit("frames.bin: not an XGDR file")
        version, n = struct.unpack_from("<II", f, 4)
        if version != 2:
            raise SystemExit("frames.bin: version %d, expected 2" % version)
        self.ranges = [struct.unpack_from("<II", f, 12 + 8 * i) for i in range(n)]
        self.head = 12 + 8 * n
        self.size = 28 + sum(hi - lo for lo, hi in self.ranges)
        self.count = (len(f) - self.head) // self.size

    def off(self, addr):
        o = 28
        for lo, hi in self.ranges:
            if lo <= addr < hi:
                return o + addr - lo
            o += hi - lo
        raise KeyError("0x%08X is not in the recorded ranges" % addr)

    def read(self, rec, addr, ftype):
        return struct.unpack_from(READ_BE[ftype], self.f, self.head + rec * self.size + self.off(addr))[0]

    def pad(self, rec, user):
        return struct.unpack_from(">H", self.f, self.head + rec * self.size + 4 + 12 * user)[0]

    def stick(self, rec, user):
        """The left stick of the pad state: x, y (up is positive)."""
        return struct.unpack_from(">hh", self.f, self.head + rec * self.size + 4 + 12 * user + 4)

    def first_read(self, addr, fmt):
        return struct.unpack_from(fmt, self.first, addr - DATA_LO)[0]


def random_table():
    """The game's table of random bytes (the same in every release), from our source."""
    src = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src",
                            "swos_data_bulk_imports.c")).read()
    body = src[src.index("_kRandomTable[257] = {") + 22:]
    return [int(v) & 0xFF for v in body[:body.index("}")].split(",")]


# The left stick is a direction too, each axis on its own, from about 3/8 of its way
# (measured on a recording: the step lies between 12734 and 12976; the game takes its
# dead zone 1029 off first, 0x824A9F2C, and 1029 + 3/8 * (32767 - 1029) is 12931).
STICK_STEP = 12931


def controls(buttons, stick=(0, 0)):
    bits = sum(bit for mask, bit in PAD_BITS if buttons & mask)
    x, y = stick
    if y >= STICK_STEP:
        bits |= 1
    if y <= -STICK_STEP:
        bits |= 2
    if x <= -STICK_STEP:
        bits |= 4
    if x >= STICK_STEP:
        bits |= 8
    return bits


def pointer_identity(kind, value):
    """A pointer as rgd_schema's identity (its module docstring)."""
    if kind == "team":
        return {TOP_INFO: 0, BOTTOM_INFO: 1}.get(value, -1)
    if kind == "teamgame":
        return {TOP_GAME: 0, BOTTOM_GAME: 1}.get(value, -1)
    if kind == "stats":
        return {TOP_STATS: 0, BOTTOM_STATS: 1}.get(value, -1)
    if kind == "sprites_table":
        return {SPRITES_TABLES[0]: 0, SPRITES_TABLES[1]: 1}.get(value, -1)
    if kind == "sprite":
        return SPRITES.index(value) if value in SPRITES else -1
    return -1


def source(field):
    """Where a schema field is read from: ("mem", address) or ("const", value)."""
    o = field["off"]
    name = field["name"]
    if name == "frame_no":
        return ("frame", 0)
    if name in ("p1_controls", "p2_controls"):
        return ("pad", 0 if name[1] == "1" else 1)
    if name in ("top_bench_button", "bottom_bench_button"):
        return ("bench", name.split("_")[0] + "_info.player_number")
    if name == "user_key":
        return ("key", 0)
    for base, addr, size in ((S.OFF_TOP_INFO, TOP_INFO, 144), (S.OFF_BOTTOM_INFO, BOTTOM_INFO, 144),
                             (S.OFF_TOP_GAME, TOP_GAME, 1704), (S.OFF_BOTTOM_GAME, BOTTOM_GAME, 1704),
                             (S.OFF_TOP_STATS, TOP_STATS, 14), (S.OFF_BOTTOM_STATS, BOTTOM_STATS, 14)):
        if base <= o < base + size:
            return ("mem", addr + o - base)
    if S.OFF_SPRITES <= o < S.OFF_SPRITES + S.NUM_SPRITES * S.SPRITE_STRIDE:
        slot, within = divmod(o - S.OFF_SPRITES, S.SPRITE_STRIDE)
        return ("mem", SPRITES[slot] + within) if SPRITES[slot] else ("const", 0)
    c = o - S.OFF_CAMERA
    if c == 0:
        return ("camera", (CAMERA_X, CAMERA_X - 4))   # the whole pixel, and its fraction: a word
    if c == 4:                                        # of its own, 4 below
        return ("camera", (CAMERA_Y, CAMERA_Y - 4))
    if c in (8, 9):
        return ("const", 0)                 # the camera's velocities: not found yet
    if 10 <= c < 14:
        return ("mem", GAME_TIME[c - 10])
    # the four below are 16 bit in the game and a byte in the recording: the low one
    if c == 14:
        return ("mem", TEAM1_GOALS + 1)
    if c == 15:
        return ("mem", TEAM2_GOALS + 1)
    if c == 16:
        return ("mem", GAME_STATE + 1)
    if c == 17:
        return ("mem", GAME_STATE_PL + 1)
    raise SystemExit("no source for %s (offset %d)" % (name, o))


def emit(folder, out_path, level, last, args, rec=None):
    rec = rec or Recording(folder)
    schema = S.build_schema(1, 2, level)
    # Every field by name, whatever the level: the setup reads the teams' info from them.
    named = {f["name"]: dict(f, src=source(f)) for f in S.build_schema(1, 2, "sprites")}
    if level != "sprites":
        # The sprites' onScreen is taken from the recording (ReplayTest_RecordedOnScreen):
        # carried, not compared, when the sprites themselves are not.
        schema += [dict(named["sprite[%d].on_screen" % i], level=0, cmp="na")
                   for i in range(S.NUM_SPRITES) if SPRITES[i]]
    for f in schema:
        f["src"] = source(f)
        if f["name"] in ("camera_x_vel", "camera_y_vel") or f["cmp"] == "ptr:shotchance":
            f["cmp"] = "na"                 # not found in the game yet
        if f["name"] == "game_time[0]":
            f["cmp"] = "na"                 # the byte before the three digits is not the clock's
    if not any(f["name"] == "user_key" for f in schema):
        # (the schema of this version has no key field; the rig reads one by name)
        schema.append(dict(name="user_key", type="u8", off=-1, level=0, cmp="in", src=("key", 0)))
    for name, ftype, addr in EXTRA:
        schema.append(dict(name=name, type=ftype, off=-1, level=0, cmp="eq", src=("mem", addr)))
    frame_size = sum(S.TYPE_SIZE[f["type"]] for f in schema)
    shift = args.shift
    total = rec.count - shift
    count = min(total, last) if last else total

    def recorded_at(j, name):
        f = named[name]
        return rec.read(j, f["src"][1], f["type"])

    def recorded(name):
        return recorded_at(shift, name)

    side = {recorded(n + ".team_number"): n for n in ("top_info", "bottom_info")}
    blob = bytearray()
    teams = []
    for i in range(2):
        # (a friendly's are the two at SELECTED_TEAMS; a league's or a career's lie elsewhere)
        a = struct.unpack_from(">I", rec.first, MATCH_TEAMS + 4 * i - DATA_LO)[0] - DATA_LO
        if not 0 <= a <= len(rec.first) - TEAM_FILE:
            a = SELECTED_TEAMS + i * TEAM_FILE - DATA_LO
        t = rec.first[a:a + TEAM_FILE]
        teams.append(dict(name=t[5:22].split(b"\0")[0].decode("latin-1"),
                          country_number=t[0], team_ordinal=t[1],
                          global_team_number=struct.unpack_from(">h", t, 2)[0],
                          team_controls=t[4], tactics=t[24],
                          blob_off=len(blob), blob_len=TEAM_FILE))
        blob += t
    setup = dict(
        source=os.path.basename(os.path.abspath(folder)),
        version=[1, 2], level=level, first_frame=0, last_frame=count - 1,
        gameplay="xbla",
        # Our frame 1 starts from record `shift`, and takes its Rand from there: frame 0
        # is ours (it draws more numbers than the game's first frame does).
        rand=dict(frame=1, seed=rec.read(shift, RAND_SEED, "u8"),
                  xor_index=rec.read(shift, RAND_INDEX, "u8"), xor_key=rec.read(shift, RAND_KEY, "u8")),
        # The frame that takes record j to record j + 1 runs on tick(record j) + 1.
        tick=((rec.read(max(shift - 1, 0), GAME_TICK, "u32") + 1) & 0xFFFF) if args.tick is None else args.tick,
        fixed_random_value=-1,
        # drawn before the kick-off: the number the players' form is rolled with, the
        # team playing up, the team kicking off
        game_rand_value=rec.first_read(0x8266B714, ">H"),
        team_playing_up=rec.first_read(0x824F212C, ">H"),
        team_starting=rec.first_read(0x824F2128, ">H"),
        pitch_type_or_season=args.pitch_type_or_season,
        pitch_type=rec.first_read(PITCH_TYPE, ">H") & 0xFF if args.pitch_type is None else args.pitch_type,
        # the type the match is played on (its bounce factors are that row of the tables)
        pitch_pin=rec.first_read(PITCH_TYPE, ">H") & 0xFF if args.pitch_type is None else args.pitch_type,
        game_length=args.game_length, auto_replays=0, all_player_teams_equal=0,
        season=args.season,
        min_substitutes=(rec.first_read(MIN_SUBSTITUTES, ">H") if args.min_substitutes < 0
                         else args.min_substitutes),
        max_substitutes=rec.first_read(MAX_SUBSTITUTES, ">H"),
        training_game_career_size=0,
        sprite_index_offset=S.DOS_SPRITE_INDEX_OFFSET,
        view_width=args.view_width, view_height=args.view_height,
        input_controls=0, initial_frame=0,
        # a competition's match: not a friendly, the tie rules, the pitch flag of the skill
        # roll (signed), and the computer team's price rank offset (found by trying)
        extra_time=rec.first_read(0x82543370, ">H"), penalty_shootout=rec.first_read(0x82543374, ">H"),
        friendly=rec.first_read(0x82543340, ">H"),
        pitch_flag=rec.first_read(0x8254333C, ">h") if rec.first_read(0x8254333C, ">H") < 0x80 else -1,
        competition_cards=rec.first_read(0x8254334C, ">H"),   # (the match's third parameter)
        price_rank_offset=args.price_rank_offset,
        top_team_marked_player=-1, bottom_team_marked_player=-1,
        # which pad plays which team (0: the computer). The setup's "top" is team 1, which
        # the match may have put at the bottom: taken from the side that holds team 1.
        top_team_coach_no=recorded(side[1] + ".player_coach_number"),
        top_team_player_no=recorded(side[1] + ".player_number"),
        bottom_team_coach_no=recorded(side[2] + ".player_coach_number"),
        bottom_team_player_no=recorded(side[2] + ".player_number"),
        teams=teams,
        tactics=[],                         # the user tactics: not found yet, ours are kept
    )
    # The frame counter goes up by two on the frame after the game's replay of a goal
    # (the recording does not carry the replay): the rig is told on which frames.
    setup["frame_count_extra"] = [
        j - shift for j in range(max(shift, 1), shift + count)
        if (rec.read(j, 0x82539C0C, "u16") - rec.read(j - 1, 0x82539C0C, "u16")) & 0xFFFF == 2]

    # A replay cut short with the fire button blocks the teams for the frame after it:
    # neither of them has its turn on it.
    def turns(j):
        return [recorded_at(j, n + ".update_player_index") for n in ("top_info", "bottom_info")]
    setup["fire_blocked"] = [k for k in setup["frame_count_extra"]
                             if turns(k + shift) == turns(k + shift - 1)]

    # The pad of a record is the last state the game was given before the record was
    # written -- by the pause check at the top of the loop, a moment after the frame's own
    # read. Where the pad changed in between, the frame saw the state of the record
    # before: told from the direction the team of that pad took on the frame.
    DIRECTION = {0: -1, 1: 0, 9: 1, 8: 2, 10: 3, 2: 4, 6: 5, 4: 6, 5: 7}

    def seen_pad(j, user):
        """The control bits the frame of record j saw from the pad of `user`."""
        now = controls(rec.pad(j, user), rec.stick(j, user))
        before = controls(rec.pad(max(j - 1, 0), user), rec.stick(max(j - 1, 0), user))
        if now == before:
            return now
        for side in ("top_info", "bottom_info"):
            if recorded_at(j, side + ".player_number") == user + 1:
                took = recorded_at(j, side + ".direction")
                if DIRECTION.get(now & 15, -1) != took and DIRECTION.get(before & 15, -1) == took:
                    return before
        return now

    frames = bytearray()
    for k in range(count):
        for f in schema:
            kind, v = f["src"]
            if kind == "mem":
                v = rec.read(k + shift, v, f["type"])
                if f["cmp"].startswith("ptr:"):
                    v = pointer_identity(f["cmp"][4:], v & 0xFFFFFFFF)
            elif kind == "pad":
                v = seen_pad(k + shift, v)
            elif kind == "camera":
                v = (rec.read(k + shift, v[0], "s16") << 16) | rec.read(k + shift, v[1], "u16")
            elif kind == "key":
                # Y shows the statistics, the PC game's 'S'. The key is taken on one frame,
                # the screen goes up at that frame's end and then holds the next one in a
                # loop of its own (0x8216F944) until fire -- so the recording has no frame
                # of the screen itself: the pad is seen with Y before the held frame and
                # without it after (the button that closed the screen is down by then).
                # The key goes to the frame before the held one.
                y = [bool((rec.pad(j, 0) | rec.pad(j, 1)) & 0x8000) for j in (k + shift, k + shift + 1)
                     if j < rec.count]
                v = ord("S") if len(y) == 2 and y[0] and not y[1] else 0
                # BACK is the PC game's 'R', a replay on demand: taken when it goes down,
                # by the frame that reads the pads of that record.
                if not v and k + shift >= 1:
                    j = k + shift
                    if (rec.pad(j, 0) | rec.pad(j, 1)) & 0x0020 and not (rec.pad(j - 1, 0) | rec.pad(j - 1, 1)) & 0x0020:
                        v = ord("R")
            elif kind == "bench":
                # the bench button of the pad that plays this side now (the sides swap)
                owner = recorded_at(k + shift, v)
                v = 1 if owner in (1, 2) and rec.pad(k + shift, owner - 1) & 0x0200 else 0
            elif kind == "frame":
                v = k
            frames += struct.pack(PACK[f["type"]], v)

    # Rand before the match's first draw: Rand is a table read at a counter, xored with a
    # key, so the counter is the place below the first record's whose value is the first
    # number drawn (the players' form number).
    table = random_table()
    key, first = rec.read(0, RAND_KEY, "u8"), rec.read(0, RAND_SEED, "u8")
    # The counter is a byte and wraps. A draw AT counter 0 moves the index on and takes a
    # new key, so a place on the far side of 0 was read with the key before: the table's
    # at the index before -- or, the counter standing at 0 with nothing drawn there yet
    # (a career's first match: entering the competition sets counter and index from a
    # frame count, 0x821ABEE0), with the key as it is.
    index = rec.read(0, RAND_INDEX, "u8")
    for back in range(1, 256):
        c = (first - back) & 0xFF
        if c < first or first == 0:
            k, i = key, index
        else:
            i = (index - 1) & 0xFF
            k = table[i] if i else 0
        if (table[c] ^ k) & 0xFF == setup["game_rand_value"] & 0xFF:
            # (one draw earlier still: the chance of a card comes before the form number)
            setup["rand_before"] = dict(seed=(c - 1) & 0xFF, xor_index=i, xor_key=k)
            break
    else:
        print("  Rand before the kick-off: not found, the rig keeps its own")

    # The pads' fire counters as the menus left them: -1 is a button that went down and
    # has not been seen released, so the match's first poll makes a short press of it.
    setup["fire_counter_start"] = [struct.unpack_from(">h", rec.first, a - 0x82490000)[0]
                                   for a in PAD_FIRE_COUNTERS]

    setup_js = json.dumps(setup, indent=1).encode()
    schema_js = "".join("%s\t%s\t%d\t%s\n" % (f["name"], f["type"], f["level"], f["cmp"]) for f in schema).encode()
    setup_off = SWR_HEADER_SIZE
    schema_off = setup_off + len(setup_js)
    blob_off = schema_off + len(schema_js)
    frames_off = blob_off + len(blob)
    hdr = bytearray(SWR_HEADER_SIZE)
    hdr[0:8] = MAGIC
    struct.pack_into("<10I", hdr, 8, 1, setup_off, len(setup_js), schema_off, len(schema_js),
                     blob_off, len(blob), frames_off, count, frame_size)
    os.makedirs(os.path.dirname(os.path.abspath(out_path)), exist_ok=True)
    with open(out_path, "wb") as fp:
        for part in (hdr, setup_js, schema_js, blob, frames):
            fp.write(part)
    print("%s: %s v %s, %d of %d frames, level %s, %d fields a frame"
          % (out_path, teams[0]["name"], teams[1]["name"], count, total, level, len(schema)))
    print("  rand %s  pitch %d  max subs %d" % (setup["rand"], setup["pitch_type"], setup["max_substitutes"]))
    return 0


def main():
    ap = argparse.ArgumentParser(description="Xbox 360 game recording -> .swr")
    ap.add_argument("folder", help="the recording: first.bin and frames.bin")
    ap.add_argument("out", help="OUT.swr")
    ap.add_argument("--level", default="sprites", choices=S.LEVELS)
    ap.add_argument("--frames", type=int, default=0, help="only the first N frames")
    ap.add_argument("--tick", type=int, default=None, help="the game tick of our frame 0 (default: from the recording)")
    ap.add_argument("--shift", type=int, default=1, choices=(0, 1),
                    help="our frame k is record k + SHIFT (default 1)")
    # Not found in the game's memory yet: the options a friendly was played with.
    ap.add_argument("--pitch-type", type=int, default=None)
    ap.add_argument("--price-rank-offset", type=int, default=0)
    ap.add_argument("--pitch-type-or-season", type=int, default=1)
    ap.add_argument("--game-length", type=int, default=0)
    ap.add_argument("--season", type=int, default=-1)
    ap.add_argument("--min-substitutes", type=int, default=-1)
    ap.add_argument("--view-width", type=int, default=320)
    ap.add_argument("--view-height", type=int, default=256)   # the game's view: 320x256
    a = ap.parse_args()
    return emit(a.folder, a.out, a.level, a.frames, a)


if __name__ == "__main__":
    sys.exit(main())
