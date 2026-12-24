"""Host logic tests for the v27 SRS falling-blocks game (g_action.c compiled natively, hub services stubbed).

usage: python tests/test_tetris_host.py          (from games/; needs cc)

Independent SRS reference (guideline tables, y up, converted here) vs the real C code:
spawn state 0 / centred, 28 states = true clockwise turns about a fixed box centre, O unchanged,
CW+CCW = id, 4xCW = id, 4xCCW = id, wall/floor kicks incl. I, blocked rotation, 5000-step fuzz
(C == reference, never out of bounds or overlapping), gravity, lock delay, hard/soft drop, line clear,
score, level-up, game over on a blocked spawn.
"""
import ctypes, os, random, subprocess, sys, tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BW, BH = 12, 20
KEY = dict(UP=0x01, DOWN=0x02, LEFT=0x03, RIGHT=0x04, K1=0x08, K2=0x09, K4=0x0B, K5=0x0C, K6=0x0D, K8=0x0F, OK=0x16)


class Blocks(ctypes.Structure):
    _fields_ = [("board", (ctypes.c_uint8 * 14) * 22), ("ox", ctypes.c_int8), ("oy", ctypes.c_int8),
                ("type", ctypes.c_uint8), ("orient", ctypes.c_uint8), ("has", ctypes.c_uint8), ("next", ctypes.c_uint8),
                ("next_orient", ctypes.c_uint8), ("grounded", ctypes.c_uint8), ("lock_resets", ctypes.c_uint8),
                ("flash", ctypes.c_uint8), ("level", ctypes.c_uint16), ("rows", ctypes.c_uint16), ("total", ctypes.c_uint16),
                ("timeout", ctypes.c_int16), ("acc", ctypes.c_int16), ("lock_acc", ctypes.c_int16)]


def load():
    out = os.path.join(tempfile.gettempdir(), f"libtetris_{os.getpid()}.dylib")
    subprocess.check_call(["cc", "-shared", "-fPIC", "-O1", "-Wall", "-Wextra", "-Werror", "-Wno-unused-function",
                           "-I", os.path.join(HERE, ".."), os.path.join(HERE, "host_tetris.c"), "-o", out])
    lib = ctypes.CDLL(out)
    lib.h_bl.restype = ctypes.POINTER(Blocks)
    lib.h_kpos.restype = ctypes.POINTER(ctypes.c_uint8)
    lib.h_score.restype = ctypes.c_uint32
    return lib


L = load()
ok = fail = 0


def check(name, cond, info=""):
    global ok, fail
    if cond: ok += 1; print("PASS", name)
    else: fail += 1; print("FAIL", name, info)


# ---------------- independent SRS reference ----------------
SPAWN = {"O": [(1, 0), (2, 0), (1, 1), (2, 1)], "I": [(0, 1), (1, 1), (2, 1), (3, 1)], "T": [(1, 0), (0, 1), (1, 1), (2, 1)],
         "S": [(1, 0), (2, 0), (0, 1), (1, 1)], "Z": [(0, 0), (1, 0), (1, 1), (2, 1)], "L": [(2, 0), (0, 1), (1, 1), (2, 1)],
         "J": [(0, 0), (0, 1), (1, 1), (2, 1)]}
TYPES = ["O", "I", "T", "S", "Z", "L", "J"]
KICK_JLSTZ = {"0R": [(0, 0), (-1, 0), (-1, 1), (0, -2), (-1, -2)], "R0": [(0, 0), (1, 0), (1, -1), (0, 2), (1, 2)],
              "R2": [(0, 0), (1, 0), (1, -1), (0, 2), (1, 2)], "2R": [(0, 0), (-1, 0), (-1, 1), (0, -2), (-1, -2)],
              "2L": [(0, 0), (1, 0), (1, 1), (0, -2), (1, -2)], "L2": [(0, 0), (-1, 0), (-1, -1), (0, 2), (-1, 2)],
              "L0": [(0, 0), (-1, 0), (-1, -1), (0, 2), (-1, 2)], "0L": [(0, 0), (1, 0), (1, 1), (0, -2), (1, -2)]}
KICK_I = {"0R": [(0, 0), (-2, 0), (1, 0), (-2, -1), (1, 2)], "R0": [(0, 0), (2, 0), (-1, 0), (2, 1), (-1, -2)],
          "R2": [(0, 0), (-1, 0), (2, 0), (-1, 2), (2, -1)], "2R": [(0, 0), (1, 0), (-2, 0), (1, -2), (-2, 1)],
          "2L": [(0, 0), (2, 0), (-1, 0), (2, 1), (-1, -2)], "L2": [(0, 0), (-2, 0), (1, 0), (-2, -1), (1, 2)],
          "L0": [(0, 0), (1, 0), (-2, 0), (1, -2), (-2, 1)], "0L": [(0, 0), (-1, 0), (2, 0), (-1, 2), (2, -1)]}
SN = "0R2L"


def ref_state(p, r):
    c = SPAWN[p]
    for _ in range(r):
        if p != "O":
            n = 4 if p == "I" else 3
            c = [(n - 1 - y, x) for x, y in c]          # 90 deg clockwise, y down
    return sorted(c)


def ref_fits(board, p, r, ox, oy):
    for x, y in ref_state(p, r):
        X, Y = ox + x, oy + y
        if X < 0 or X >= BW or Y < 0 or Y >= BH or board[Y][X]: return False
    return True


def ref_rotate(board, p, r, ox, oy, cw):
    to = (r + (1 if cw else 3)) & 3
    tests = [(0, 0)] if p == "O" else (KICK_I if p == "I" else KICK_JLSTZ)[SN[r] + SN[to]]
    for dx, dy_up in tests:
        if ref_fits(board, p, to, ox + dx, oy - dy_up): return to, ox + dx, oy - dy_up
    return r, ox, oy


# ---------------- C access ----------------
def bl(): return L.h_bl().contents
def empty(): return [[0] * BW for _ in range(BH)]


def new():
    L.h_init()


def set_board(rows):
    b = bl()
    for y in range(22):
        for x in range(14):
            b.board[y][x] = 0xFF if (y in (0, 21) or x in (0, 13)) else (rows[y - 1][x - 1] if 1 <= y <= BH and 1 <= x <= BW else 0)


def board():
    b = bl(); return [[b.board[y + 1][x + 1] for x in range(BW)] for y in range(BH)]


def place(t, r, ox, oy):
    b = bl(); b.type, b.orient, b.has, b.ox, b.oy = t, r, 1, ox, oy
    b.grounded = b.lock_resets = 0; b.lock_acc = b.acc = 0


def piece(): b = bl(); return b.type, b.orient, b.ox, b.oy
def key(*ks):
    for k in ks: L.h_key(KEY[k])


def spawn(t):
    b = bl(); b.has = 0; b.next = t; b.acc = b.timeout - 50; L.h_step()


def main():
    new()
    raw = L.h_kpos()
    fw = [[sorted((raw[t * 16 + r * 4 + i] >> 4, raw[t * 16 + r * 4 + i] & 15) for i in range(4)) for r in range(4)] for t in range(7)]
    check("k_pos == SRS reference (7 pieces x 4 states)", all(fw[t][r] == ref_state(TYPES[t], r) for t in range(7) for r in range(4)))
    for t in range(7):
        p = TYPES[t]; n = 4 if p == "I" else 3
        okc = all(p == "O" or sorted((n - 1 - y, x) for x, y in ref_state(p, r)) == ref_state(p, (r + 1) & 3) for r in range(4))
        check(f"{p}: every state is a 90 deg clockwise turn about the fixed box centre", okc)

    new(); b = bl()
    check("init: level 1, speed 800 ms, next state 0", b.level == 1 and b.timeout == 800 and b.next_orient == 0)
    for t in range(7):
        set_board(empty()); spawn(t)
        check(f"spawn {TYPES[t]}: state 0, centred x=4, y=0", bl().has == 1 and piece() == (t, 0, 4, 0), piece())

    for t in range(7):
        p = TYPES[t]; set_board(empty())
        place(t, 0, 4, 8); seq = []
        for _ in range(4): key("K5"); seq.append(piece())
        check(f"{p}: 4 x CW in open space: box fixed, states 1,2,3,0", [s[1] for s in seq] == [1, 2, 3, 0] and all(s[2:] == (4, 8) for s in seq), seq)
        place(t, 0, 4, 8); key("K5", "K1")
        check(f"{p}: CW then CCW = no change", piece() == (t, 0, 4, 8), piece())
        place(t, 0, 4, 8); key("K1", "K1", "K1", "K1")
        check(f"{p}: 4 x CCW = no change", piece() == (t, 0, 4, 8), piece())
        place(t, 2, 4, 8); key("OK")
        check(f"{p}: OK rotates clockwise like 5", piece() == (t, 3, 4, 8), piece())

    cases = [("I vertical (R) at the right wall, CW", 1, 1, 9, 8, True), ("I vertical (L) at the left wall, CW", 1, 3, -1, 8, True),
             ("I vertical (R) at the right wall, CCW", 1, 1, 9, 8, False), ("I vertical (L) at the left wall, CCW", 1, 3, -1, 8, False),
             ("I flat on the floor, CW", 1, 0, 4, 18, True), ("I flat (2) on the floor, CW", 1, 2, 4, 17, True),
             ("T (R) at the left wall, CCW", 2, 1, -1, 8, False), ("T (L) at the right wall, CW", 2, 3, 10, 8, True),
             ("L (2) on the floor, CW", 5, 2, 4, 17, True), ("J (R) at the left wall, CCW", 6, 1, -1, 8, False),
             ("S (L) at the right wall, CW", 3, 3, 10, 8, True), ("Z (R) at the left wall, CCW", 4, 1, -1, 8, False)]
    for name, t, r, ox, oy, cw in cases:
        if not ref_fits(empty(), TYPES[t], r, ox, oy): check(f"case valid: {name}", False, (t, r, ox, oy)); continue
        set_board(empty()); place(t, r, ox, oy); key("K5" if cw else "K1")
        exp = ref_rotate(empty(), TYPES[t], r, ox, oy, cw); got = piece()[1:]
        check(f"kick: {name} -> rotates, == SRS {exp}", got == exp and exp[0] != r, got)

    bd = empty()
    for y in range(6, 12):
        for x in range(2, 9): bd[y][x] = 3
    for x in (4, 5, 6): bd[8][x] = 0
    bd[7][5] = 0
    set_board(bd); place(2, 0, 4, 7); before = piece(); key("K5", "K1")
    check("boxed-in T: rotation refused, piece unchanged", piece() == before, (before, piece()))

    rnd = random.Random(27); bad = []
    for it in range(5000):
        if it % 100 == 0:
            bd = empty()
            for y in range(7, BH):
                for x in range(BW):
                    if rnd.random() < 0.4: bd[y][x] = 1 + rnd.randrange(7)
            set_board(bd)
            while True:
                t, r, ox, oy = rnd.randrange(7), rnd.randrange(4), rnd.randrange(-2, BW), rnd.randrange(0, 16)
                if ref_fits(bd, TYPES[t], r, ox, oy): break
            place(t, r, ox, oy)
        t, r, ox, oy = piece(); cw = rnd.random() < 0.5
        exp = ref_rotate(bd, TYPES[t], r, ox, oy, cw); key("K5" if cw else "K1"); got = piece()[1:]
        if got != exp: bad.append(("rot", TYPES[t], r, ox, oy, cw, exp, got))
        k = rnd.choice(["K4", "K6", "LEFT", "RIGHT"])
        t, r, ox, oy = piece(); dx = -1 if k in ("K4", "LEFT") else 1
        exp_m = (r, ox + dx, oy) if ref_fits(bd, TYPES[t], r, ox + dx, oy) else (r, ox, oy)
        key(k)
        if piece()[1:] != exp_m: bad.append(("move", k, exp_m, piece()))
        if not ref_fits(bd, TYPES[t], *piece()[1:]): bad.append(("overlap", piece()))
        if len(bad) > 5: break
    check("fuzz 5000 rotations + moves: C == SRS reference, never out of bounds / overlapping", not bad, bad[:3])

    # gravity, soft drop, lock delay
    new(); set_board(empty()); spawn(2); y0 = bl().oy; bl().acc = bl().timeout - 50; L.h_step()
    check("gravity: one row down after the timeout", bl().oy == y0 + 1)
    s0 = L.h_score(); key("K8")
    check("soft drop (8): one row + 1 point", bl().oy == y0 + 2 and L.h_score() == s0 + 1)
    set_board(empty()); place(0, 0, 4, 18); n = 0
    while bl().has and n < 50: L.h_step(); n += 1
    check("lock delay: grounded piece locks after 450 ms (9 ticks)", n == 9 and board()[19][5] and board()[19][6], n)
    set_board(empty()); place(2, 0, 4, 18)
    for _ in range(5): L.h_step()
    key("K4"); resets = bl().lock_resets
    check("move while grounded resets the lock timer (max 8)", bl().lock_acc == 0 and resets == 1, (bl().lock_acc, resets))

    # hard drop, line clear, score, level
    new(); bd = empty()
    for y in (18, 19):
        for x in range(BW):
            if x not in (4, 5, 6, 7): bd[y][x] = 2
    set_board(bd); b = bl(); b.total = 3; b.level = 1; place(1, 0, 4, 2); L.h_set_score(0)
    key("K2")
    bb = board()
    check("hard drop (2): I falls 16 rows, bottom row cleared", bb[19] == [2, 2, 2, 2, 0, 0, 0, 0, 2, 2, 2, 2] and not any(bb[18]), bb[18:])
    check("lines total 3 -> 4", bl().total == 4, bl().total)
    check("score = 16 x 2 x level + 1 line x 10", L.h_score() == 16 * 2 + 10, L.h_score())
    bd = empty()
    for y in range(16, 20):
        for x in range(1, BW): bd[y][x] = 4
    set_board(bd); b = bl(); b.total = 4; b.level = 1; place(1, 1, -2, 0); L.h_set_score(0)
    key("UP")
    check("4 lines at once (I in column 0): total 8, level 2", bl().total == 8 and bl().level == 2, (bl().total, bl().level))
    check("4-line score = 16 x 2 x 1 + 1 x 16 x 10", L.h_score() == 32 + 160, L.h_score())
    check("board empty after the clear", not any(any(r) for r in board()))
    check("speed after 8 lines: 800 - 8 x 18 = 656 ms", bl().timeout == 656, bl().timeout)

    # game over: spawn area blocked
    new(); bd = empty()
    for x in range(BW): bd[0][x] = bd[1][x] = 5
    set_board(bd); spawn(2)
    check("blocked spawn -> game over (g_finish)", L.h_finished() == 0 and bl().has == 0, L.h_finished())

    print(f"\n{ok}/{ok + fail} passed")
    sys.exit(1 if fail else 0)


if __name__ == "__main__":
    main()
