"""The keyboard SDK's core (sdk/kbd) on a PC: dictionaries, prediction,
learned words, text editing and the keyboard's state.

The dictionaries are built here by a small encoder of the Wii's eZiText
format (no Nintendo files in the repository), with explicit pointers, an
escaped letter index, suffixes, prefixes, a blocklist and multi-tap cycles.
They are then cut short and have bytes flipped: the reader must return an
error or candidates, never read outside the buffer (AddressSanitizer where
the compiler has it) and never run long.
With KBD_EZT (the environment or ~/.wii-tools.env, tests/lib/testenv.py), a
folder of the Wii's .zsd files with words/<NAME>.txt beside them (the word
lists our Python reader made), every word of each is checked."""
import concurrent.futures
import pathlib
import random
import sys
import tempfile
import unittest

root = pathlib.Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / "tests" / "lib"))
import testenv  # noqa: E402
import hostcc  # noqa: E402

SDK = root / "sdk" / "kbd"
EV_NONE, EV_CHANGED, EV_OK, EV_CANCEL = 0, 1, 2, 3

# ---- an eZiText encoder ----

FLAGS = [0x10, 0x01, 0x03, 0x14, 0x05, 0x07, 0x1C, 0x0D, 0x0F, 0x11, 0x13, 0x15, 0x17, 0x1D, 0x1F]
CLASS = {f: c for c, f in enumerate(FLAGS)}
HAS_CHILD, CHILD_PTR, HAS_SIB, SIB_PTR, TERMINAL = 1, 2, 4, 8, 0x10


def trie(words):
    """Nested dicts in insertion order: the walk meets words in this order."""
    t = {}
    for w in words:
        n = t
        for ch in w:
            n = n.setdefault(ch, {})
        n[None] = True
    return t


def dawg(words, alphabet, explicit=()):
    """A DAWG section. The cells of words in `explicit` (prefixes, too) use
    explicit pointers: their child list and their later siblings are put at
    the end of the graph."""
    graph, todo = bytearray(), []

    def put(items, prefix):
        for i, (ch, node) in enumerate(items):
            word, rest = prefix + ch, items[i + 1:]
            kids = [(k, v) for k, v in node.items() if k is not None]
            ex = word in explicit
            child = (HAS_CHILD | CHILD_PTR if ex else HAS_CHILD) if kids else 0
            sib = (HAS_SIB | SIB_PTR if ex else HAS_SIB) if rest else 0
            at, idx = len(graph), alphabet.index(ch)
            graph.append(CLASS[child | sib | (TERMINAL if None in node else 0)] << 4 | min(idx, 15))
            if idx >= 15:
                graph.append(idx - 15)
            if child & CHILD_PTR:
                todo.append((len(graph), at, kids, word))
                graph.extend(b"\0\0")
            if sib & SIB_PTR:
                todo.append((len(graph), at, rest, prefix))
                graph.extend(b"\0\0")
            if child and not child & CHILD_PTR:
                put(kids, word)
            if sib & SIB_PTR:
                return

    put(list(trie(words).items()), "")
    while todo:
        patch, at, items, prefix = todo.pop(0)
        graph[patch:patch + 2] = (len(graph) - at).to_bytes(2, "big")
        put(items, prefix)
    head = bytes([0, 1]) + (3 * len(alphabet)).to_bytes(2, "big")
    head += b"".join(ord(c).to_bytes(2, "big") for c in alphabet) + bytes(ord(c) & 0xFF for c in alphabet)
    return head + bytes(graph)


US_KEYS = {**{c: k for k, cs in enumerate([" 0", ".,'-?!1", "abc2", "def3", "ghi4", "jkl5", "mno6",
                                            "pqrs7", "tuv8", "wxyz9"]) for c in cs},
           "é": 3, "è": 3, "à": 2}


def zsd(words, suffixes=(), prefixes=(), blocked=(), explicit=(), taps=None):
    letters = sorted({c for w in [*words, *suffixes, *prefixes] for c in w}, key=lambda c: (c not in "eaot", c))
    # Pad the alphabet past 15 letters so that escaped indices are used.
    alphabet = "".join(letters) + "".join(c for c in "zyxwvutsrqponmlkjihgfdcb" if c not in letters)
    records = {0: dawg(words, alphabet, explicit)}
    records[1] = len(alphabet).to_bytes(2, "big") + b"".join(
        (0xEFF0 + (US_KEYS.get(c, 1) or 10)).to_bytes(2, "big") for c in alphabet)
    if suffixes:
        records[12] = dawg(suffixes, alphabet)
    if prefixes:
        records[14] = dawg(prefixes, alphabet)
    entries = [*blocked, "zicorp20051208000112128"]
    records[4] = (len(entries), b"".join(bytes([len(w)]) + w.encode("latin-1") for w in entries))
    if taps:
        lower = [taps[k] for k in range(10)]
        records[30] = (bytes(len(t) for t in lower) + b"\0\0" + "".join(lower).encode("utf-16-le")
                       + "".join(lower).upper().encode("utf-16-le"))
    table, body, at = bytearray(b"\x01\0\0\0"), bytearray(), 4 + 6 * 32
    for i in range(32):
        data = records.get(i)
        size, data = data if isinstance(data, tuple) else (len(data) if data else 0, data or b"")
        table += size.to_bytes(3, "big") + ((at + len(body)) if data else 0).to_bytes(3, "big")
        body += data
    return bytes(table + body)


def znd(words):
    count, table, body = len(words), bytearray(), bytearray()
    start = 4 + 4 * count
    for w in words:
        table += (start + len(body)).to_bytes(4, "big")
        body += w.encode("utf-16-be") + b"\0\0"
    return count.to_bytes(4, "big") + bytes(table) + bytes(body)


# A trie keeps the words in this order within a first letter, so "4663" gives
# good, gone (under g), then home, hood. (The Wii's own files repeat first
# letters to interleave them: good, home, gone, hood.)
WORDS = ["good", "home", "gone", "hood", "the", "tie", "they", "them", "then", "theory", "john",
         "a", "an", "and", "resume", "résumé", "homme", "il", "ils", "ass", "cool", "cook", "book"]
DICT = zsd(WORDS, suffixes=["'s", "'ll", ".com"], prefixes=["l'", "qu'"], blocked=["ass", "darn"],
           explicit={"go", "th", "the", "re", "c"},
           taps={0: " 0", 1: ".,?!1", 2: "abc2àç", 3: "def3é", 4: "ghi4", 5: "jkl5", 6: "mno6",
                 7: "pqrs7", 8: "tuv8", 9: "wxyz9"})


@hostcc.requires_cc
class KbdTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.tmp = tempfile.TemporaryDirectory()
        cls.dir = pathlib.Path(cls.tmp.name)
        cls.exe = hostcc.build("kbd_host", ["-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                            "-D_CRT_SECURE_NO_WARNINGS", "-I", SDK,
                                            root / "tests/host/kbd_host/main.c", *sorted(SDK.glob("*.c"))],
                               asan=True)
        cls.zsd = cls.dir / "test.zsd"
        cls.zsd.write_bytes(DICT)
        cls.znd = cls.dir / "test.znd"
        cls.znd.write_bytes(znd(["wii", "wiiconnect24", "Zelda", "good"]))

    @classmethod
    def tearDownClass(cls):
        cls.tmp.cleanup()

    def host(self, *args, stdin="", ok=True, timeout=60):
        r = hostcc.run(self, [self.exe, *args], input=stdin.encode("utf-8"), ok=ok, timeout=timeout)
        return r.stdout.decode("utf-8").replace("\r\n", "\n")

    def predict(self, *queries, keys=False, extra=True, blocked=False, learned=None, max=8):
        args = ["predict", "--dict", self.zsd, "--max", max]
        if extra:
            args += ["--extra", self.znd]
        if keys:
            args.append("--keys")
        if blocked:
            args.append("--blocked")
        if learned:
            args += ["--learned", learned]
        out = self.host(*args, stdin="".join(q + "\n" for q in queries))
        lines = [x for x in out.split("\n")[:-1] if not x.startswith(("dict", "learned"))]
        self.assertEqual(len(lines), len(queries))
        return [[c.rsplit("/", 3) for c in line.split("\t") if c] for line in lines]

    def words(self, *queries, **kw):
        return [[c[0] for c in line] for line in self.predict(*queries, **kw)]

    # ---- prediction ----

    def test_t9_ranks_in_dictionary_order(self):
        self.assertEqual(self.words("=4663", keys=True), [["good", "gone", "home", "hood"]])
        self.assertEqual(self.words("=2665", keys=True), [["cool", "cook", "book"]])
        self.assertEqual(self.words("=843", keys=True), [["the", "tie"]])

    def test_exact_before_completions_shortest_first(self):
        self.assertEqual(self.words("the"), [["the", "they", "them", "then", "theory"]])
        got = self.predict("th")[0]
        self.assertEqual([c[0] for c in got], ["the", "they", "them", "then", "theory"])
        self.assertEqual({c[1] for c in got}, {"0"})

    def test_no_word_shorter_than_typed(self):
        self.assertEqual(self.words("goo"), [["good"]])
        self.assertEqual(self.words("=an"), [["an"]])

    def test_accents_fold_and_both_spellings(self):
        self.assertEqual(self.words("=resume"), [["resume", "résumé"]])
        self.assertEqual(self.words("=résumé"), [["resume", "résumé"]])

    def test_suffixes_and_prefixes(self):
        self.assertEqual(self.words("=john's", "=john.com"), [["john's"], ["john.com"]])
        self.assertEqual(self.words("john'"), [["john's", "john'll"]])
        self.assertEqual(self.words("=l'homme", "=qu'il", "l'ho"), [["l'homme"], ["qu'il"], ["l'home", "l'hood", "l'homme"]])

    def test_extra_words_and_duplicates(self):
        self.assertEqual(self.words("wi"), [["wii", "wiiconnect24"]])
        self.assertEqual(self.words("=good"), [["good"]])   # in both lists, once
        self.assertEqual(self.words("zel"), [["Zelda"]])
        self.assertEqual(self.words("wi", extra=False), [[]])

    def test_profanity_filter(self):
        self.assertEqual(self.words("=ass", "=darn"), [[], []])   # in the graph (ass) or not (darn)
        on = self.predict("=ass", "=darn", blocked=True)
        self.assertEqual([[c[0] for c in line] for line in on], [["ass"], ["darn"]])
        self.assertEqual(on[1][0][2], "3")   # KBD_FROM_BLOCKED

    def test_learned_words_rank_first(self):
        path = self.dir / "learned.txt"
        path.write_text("5 9 gone\n2 8 goodness\n1 7 Gonzo\nbad line\n0 1 zero\n9 9 two words\n", "utf-8")
        got = self.predict("=4663", "go", keys=False, learned=path)
        self.assertEqual(got[0], [])                       # "=4663" is letters here, not keys
        self.assertEqual([c[0] for c in got[1]][:3], ["gone", "goodness", "Gonzo"])
        self.assertEqual(got[1][0][3], "5")
        t9 = self.predict("=4663", keys=True, learned=path)[0]
        self.assertEqual([c[0] for c in t9], ["gone", "good", "home", "hood"])

    def test_taps(self):
        self.assertEqual(self.host("taps", "--dict", self.zsd, 2, 0).split()[2:], ["%04x" % ord(c) for c in "abc2àç"])
        self.assertEqual(self.host("taps", "--dict", self.zsd, 3, 1).split()[2:], ["%04x" % ord(c) for c in "DEF3É"])
        self.assertEqual(self.host("taps", 7, 0).split(), ["%04x" % ord(c) for c in "pqrs7"])   # built-in US

    # ---- the keyboard ----

    def script(self, *lines, args=()):
        out = self.host("script", "--dict", self.zsd, *args, stdin="".join(x + "\n" for x in lines))
        states = []
        for line in out.split("\n"):
            if not line or line.startswith(("dict", "learned", "save", "label", "layer", "hits")):
                continue
            ev, rest = line.split(" ", 1)
            text, cands = rest[1:].split("\" ", 1)
            states.append((int(ev), text, [c for c in cands.split("\t") if c]))
        return states

    def test_qwerty_typing_shift_and_candidates(self):
        s = self.script("do shift", "press 15", "press 26", "press 13", "do space", "do caps", "press 21",
                        "press 36", "do caps", "press 23")
        self.assertEqual(s[4][1], "The |")
        self.assertEqual(s[3][2][0], "The/1/0/0")     # the case of what was typed
        self.assertEqual(s[-1][1], "The ANd|")
        self.assertEqual(s[-1][2][0], "And/1/0/0")

    def test_pick_replaces_the_word(self):
        s = self.script("type 74", "type 68", "pick 2")
        self.assertEqual(s[1][2][:3], ["the/0/0/0", "they/0/0/0", "them/0/0/0"])
        self.assertEqual(s[-1][1], "them |")

    def test_pick_at_the_limit(self):
        """kbd_pick into a text at its limit: the word goes in and the text changed, though the space after it does
        not fit ("th", "them" at 4 is "them|"); a word longer than the room is cut to the limit ("the|" at 3). The
        limit counts its hits (sdk/kbd's limit_hits: the cut word and the space)."""
        for limit, text, hits in ((4, "them|", 1), (3, "the|", 2)):
            lines = ("type 74", "type 68", "pick 2")
            s = self.script(*lines, args=("--max-chars", limit))
            self.assertEqual(s[1][2][2], "them/0/0/0", limit)
            self.assertEqual((s[-1][0], s[-1][1]), (EV_CHANGED, text), limit)
            self.assertEqual(self.hits(*lines, args=("--max-chars", limit)), hits, limit)

    def test_over_hook_refuses_with_the_option(self):
        """kbd_text.over (kbdui's row limit; here the characters past 3): under refuse_past_limit a change that takes
        the text further past it is refused, at the end and mid-text, and counted in limit_hits; without the option
        the hook is not asked."""
        lines = ("type 61", "type 62", "type 63", "type 64", "do left", "type 78")
        s = self.script(*lines, args=("--refuse", "--over", 3))
        self.assertEqual([(x[0], x[1]) for x in s[3:]], [(EV_NONE, "abc|"), (EV_CHANGED, "ab|c"), (EV_NONE, "ab|c")])
        self.assertEqual(self.hits(*lines, args=("--refuse", "--over", 3)), 2)
        self.assertEqual(self.script(*lines[:4], args=("--over", 3))[-1][1], "abcd|")

    def test_over_hook_pick_keeps_the_word(self):
        """kbd_pick under the over hook: the word fits, its space does not: the word stays, the space is refused."""
        lines = ("type 74", "type 68", "pick 2")
        s = self.script(*lines, args=("--refuse", "--over", 4))
        self.assertEqual((s[-1][0], s[-1][1]), (EV_CHANGED, "them|"))
        self.assertEqual(self.hits(*lines, args=("--refuse", "--over", 4)), 1)

    def test_refused_key_uses_up_shift(self):
        """A QWERTY key the limit refuses still uses up Shift, as one that goes in (kbdui's refuse_past_limit is off
        in every preset); so does a letter typed (kbd_type, a USB keyboard's)."""
        for key in ("press 11", "type 71"):
            s = self.script("type 61", "type 62", "type 63", "do shift", key, "do backspace", key,
                            args=("--refuse", "--over", 3))
            self.assertEqual([(x[0], x[1]) for x in s[4:]],
                             [(EV_NONE, "abc|"), (EV_CHANGED, "ab|"), (EV_CHANGED, "abq|")], key)

    def test_utf8_rule(self):
        """kbd's one UTF-8 rule (kbd.h): any Unicode scalar value goes in, a 4-byte one typed too (kbd_utf8_put); a
        surrogate or a code past U+10FFFF is refused (lytgx draws bad bytes as U+FFFD: test_lytgx)."""
        s = self.script("type 1f600", "type 61", "type d800", "type 110000", "do backspace", "do backspace")
        self.assertEqual([(x[0], x[1]) for x in s],
                         [(EV_CHANGED, "\U0001f600|"), (EV_CHANGED, "\U0001f600a|"), (EV_NONE, "\U0001f600a|"),
                          (EV_NONE, "\U0001f600a|"), (EV_CHANGED, "\U0001f600|"), (EV_CHANGED, "|")])

    def test_set_lexicon(self):
        """Another dictionary (kbdui's dialog behind the Eng key): the candidates are found again from it, and a T9
        word being formed stays as it stands, as ordinary text."""
        s = self.script("type 74", "type 68", "lexicon none", "lexicon dict")
        self.assertTrue(s[1][2])
        self.assertEqual((s[2][0], s[2][1], s[2][2]), (EV_CHANGED, "th|", []), "no word list, nothing learned")
        self.assertEqual(s[3][2], s[1][2])
        s = self.script("do phone", "press 3 0", "press 5 0", "press 5 0", "press 2 0", "lexicon none")
        self.assertEqual(s[4][1], "[Good|")
        self.assertEqual((s[5][1], s[5][2]), ("Good|", []))

    def test_multitap(self):
        """A multi-tap letter ends KBD_TAP_MS (1500 ms, the Wii Menu's 90 frames) after its last press, not 1 ms
        sooner; the same key after that starts a new letter."""
        s = self.script("do phone", "do predict", "press 1 0", "press 1 100", "press 1 200", "tick 1699",
                        "tick 1700", "press 1 1800", "press 1 3299", "press 1 4799", "do backspace")
        self.assertEqual(s[2][1], "[A|")                # the phone pad starts in Abc
        self.assertEqual(s[4][1], "[C|")
        self.assertEqual(s[5][0], EV_NONE)
        self.assertEqual(s[6][1], "C|")
        self.assertEqual(s[7][1], "C[a|")
        self.assertEqual(s[8][1], "C[b|")               # 1499 ms after: the same letter goes on
        self.assertEqual(s[9][1], "Cb[a|")              # 1500 ms after: a new letter
        self.assertEqual(s[10][1], "Cb|")

    def test_multitap_tap_end(self):
        """kbd_tap_end ends the letter at once (the Menu's pointer leaving the key), and the same key then starts
        a new one; with none being formed it does nothing."""
        s = self.script("do phone", "do predict", "press 1 0", "press 1 100", "tapend", "press 1 200", "tapend",
                        "tapend")
        self.assertEqual(s[3][1], "[B|")
        self.assertEqual((s[4][0], s[4][1]), (EV_CHANGED, "B|"))
        self.assertEqual(s[5][1], "B[a|")
        self.assertEqual((s[6][0], s[6][1]), (EV_CHANGED, "Ba|"))
        self.assertEqual(s[7][0], EV_NONE)

    def test_t9_word_next_and_space(self):
        s = self.script("do phone", "press 3 0", "press 5 0", "press 5 0", "press 2 0", "do next", "do next",
                        "press 10 0", "do backspace")
        self.assertEqual(s[4][1], "[Good|")             # Abc: the first letter in capitals
        self.assertEqual(s[5][1], "[Gone|")
        self.assertEqual(s[6][1], "[Home|")
        self.assertEqual(s[7][1], "Home |")
        self.assertEqual(s[8][1], "Home|")

    def test_t9_key_refused_at_the_limit(self):
        """T9 under refuse_past_limit: a key whose longer word does not fit is refused (KBD_EV_NONE) and not kept,
        so the next Backspace takes off the last key that went in (before kbd 0.4.0 it took off the refused one: no
        change)."""
        s = self.script("do phone", "press 3 0", "press 5 0", "press 5 0", "press 2 0", "do backspace",
                        args=("--max-chars", 3, "--refuse"))
        self.assertEqual((s[4][0], s[4][1]), (EV_NONE, s[3][1]))
        self.assertEqual(s[5][1], s[2][1])

    def test_t9_partial_and_unknown(self):
        s = self.script("do phone", "press 3 0", "press 5 0", "do backspace", "do backspace", "press 7 0",
                        "press 7 0", "press 7 0")
        self.assertEqual(s[2][1], "[Go|")               # what the best longer word starts with
        self.assertEqual(s[3][1], "[I|")                # (il, the shortest word on key 4)
        self.assertEqual(s[4][1], "|")
        self.assertEqual(s[7][1], "[Ttt|")              # no word: each key's first letter

    def test_learning_and_its_file(self):
        path = self.dir / "saved.txt"
        self.script("type 7a", "type 6f", "type 72", "type 6b", "do space", "type 7a", "do ok",
                    args=("--save", path))
        self.assertEqual(path.read_text("utf-8"), "1 1 zork\n")
        s = self.script("type 7a", args=("--learned", path))
        self.assertEqual(s[0][2], ["zork/0/2/1"])
        self.script("type 70", "type 77", "do ok", args=("--no-learn", "--save", path))
        self.assertEqual(path.read_text("utf-8"), "")

    def test_full_table_fits_its_file(self):
        """A full table of the longest lines (uses 65535, a 10-digit clock, 32 three-byte letters) saves and loads
        whole, at the default KBD_LEARNED_MAX and at 1024 words: kbd 0.5.0's fixed 64 KB file buffer cut a larger
        table's load short and refused its save (KBD_E_IO)."""
        for words in (256, 1024):
            with self.subTest(words=words):
                exe = self.exe if words == 256 else hostcc.build(
                    "kbd_host_1024", ["-std=c99", "-O1", "-g", "-Wall", "-Wextra", "-Werror",
                                      "-D_CRT_SECURE_NO_WARNINGS", "-DKBD_LEARNED_MAX=1024", "-I", SDK,
                                      root / "tests/host/kbd_host/main.c", *sorted(SDK.glob("*.c"))], asan=True)
                text = "".join(f"65535 {4000000000 + i} {chr(0x4E00 + i)}{chr(0x4E01) * 31}\n" for i in range(words))
                src, out = self.dir / f"full{words}.txt", self.dir / f"full{words}-saved.txt"
                src.write_bytes(text.encode("utf-8"))
                r = hostcc.run(self, [exe, "script", "--learned", src, "--save", out], input=b"")
                self.assertEqual(r.stdout.decode().split(), ["learned", "0", "save", "0"])
                self.assertEqual(out.read_bytes(), text.encode("utf-8"))

    def test_delete_refused_keeps_the_cursor(self):
        """kbd_text_delete refused by the over hook (here a limit a deletion takes the text further past): the text
        and the cursor stay. Before kbd 0.5.1 the cursor moved past the character it had not deleted."""
        s = self.script("type 61", "type 62", "type 63", "type 64", "do left", "do left", "do delete",
                        args=("--refuse", "--under", 4))
        self.assertEqual(s[-1][1], "ab|cd")
        self.assertEqual(self.script("type 61", "type 62", "do left", "do delete", args=("--refuse",))[-1][1], "a|")

    def test_enter_and_limits(self):
        self.assertEqual(self.script("type 61", "do enter")[-1][0], EV_OK)
        self.assertEqual(self.script("type 61", "do enter", args=("--multiline",))[-1][1], "a\\n|")
        s = self.script("type 61", "type e9", "type 62", args=("--max-chars", 2))
        self.assertEqual([x[1] for x in s], ["a|", "aé|", "aé|"])
        s = self.script("type 61", "type e9", "type 62", args=("--cap", 4))
        self.assertEqual([x[1] for x in s], ["a|", "aé|", "aé|"])

    def typed(self, text):
        return ["type %x" % ord(c) for c in text]

    def hits(self, *lines, args=()):
        out = self.host("script", "--dict", self.zsd, *args, stdin="".join(x + "\n" for x in lines) + "hits\n")
        return int(out.split("hits ")[-1])

    def test_limit_mid_text_cuts_the_end(self):
        """The Wii Menu's rule (kbd_text.refuse_past_limit 0, the default): a character typed into a full text goes
        in and the end is cut back to the limit. Mid-text the new character stays, the cursor after it, and the last
        one falls off (the Menu's Console Nickname in Dolphin: "dolphinabc", caret left 5, z: "dolphzinab"); at the
        end the text stays as it was (KBD_EV_NONE). limit_hits counts both."""
        lines = (*self.typed("dolphinabc"), *["do left"] * 5, "type 7a", "do end", "type 78")
        s = self.script(*lines, args=("--max-chars", 10))
        self.assertEqual(s[15][1], "dolphz|inab")
        self.assertEqual(s[15][0], EV_CHANGED)
        self.assertEqual((s[-1][0], s[-1][1]), (EV_NONE, "dolphzinab|"))
        self.assertEqual(self.hits(*lines, args=("--max-chars", 10)), 2)
        self.assertEqual(self.hits(*self.typed("dolphinabc"), args=("--max-chars", 10)), 0, "reaching it is no hit")

    def test_limit_refused_whole_with_the_option(self):
        """kbd_text.refuse_past_limit 1 (kbdui's old rule): the character is refused, mid-text too, the text and the
        cursor as they were; limit_hits counts it."""
        lines = (*self.typed("dolphinabc"), *["do left"] * 5, "type 7a", "do end", "type 78")
        s = self.script(*lines, args=("--max-chars", 10, "--refuse"))
        self.assertEqual((s[15][0], s[15][1]), (EV_NONE, "dolph|inabc"))
        self.assertEqual(s[-1][1], "dolphinabc|")
        self.assertEqual(self.hits(*lines, args=("--max-chars", 10, "--refuse")), 2)

    def test_limit_refuse_lets_a_text_past_it_shrink(self):
        """A text already past max_chars (set so, as a prefilled field's) under refuse_past_limit: a change that
        leaves it no longer goes in uncut, so Backspace deletes it back under the limit; one that makes it longer is
        refused (limit_hits counts only those). Under the Menu's rule the first change cuts it to the limit."""
        lines = (*self.typed("dolphinabcxy"), "limit 10", "do backspace", "type 7a", "do backspace", "type 7a",
                 "do left", "do backspace")
        s = self.script(*lines, args=("--refuse",))
        self.assertEqual([(x[0], x[1]) for x in s[13:]],
                         [(EV_CHANGED, "dolphinabcx|"), (EV_NONE, "dolphinabcx|"), (EV_CHANGED, "dolphinabc|"),
                          (EV_NONE, "dolphinabc|"), (EV_CHANGED, "dolphinab|c"), (EV_CHANGED, "dolphina|c")])
        self.assertEqual(self.hits(*lines, args=("--refuse",)), 2)
        s = self.script(*self.typed("dolphinabcxy"), "limit 10", "do backspace")
        self.assertEqual(s[-1][1], "dolphinabc|")

    def test_limit_cuts_whole_characters(self):
        """The cut never splits a UTF-8 character: by bytes (a 7-byte buffer holds 6), "abéé" with x after the a
        drops the whole last é; by characters (3), an arrow (3 bytes) after the a drops the last é; a 2-byte é typed
        at the end of a buffer with one byte left changes nothing."""
        s = self.script(*self.typed("abéé"), *["do left"] * 3, "type 78", args=("--cap", 7))
        self.assertEqual(s[-1][1], "ax|bé")
        s = self.script(*self.typed("aéé"), *["do left"] * 2, "type 2192", args=("--max-chars", 3))
        self.assertEqual(s[-1][1], "a→|é")
        s = self.script(*self.typed("ab"), "type e9", args=("--cap", 4))
        self.assertEqual((s[-1][0], s[-1][1]), (EV_NONE, "ab|"))

    def test_limit_phone_letters_mid_text(self):
        """The phone pad mid-text in a full text: a multi-tap letter's first press cuts the last character, its next
        presses change it in place and cut nothing more; each key of a T9 word cuts one more."""
        tap = ("type 61", "type 62", "type 63", "do left", "do phone", "do predict", "press 1 0", "press 1 100")
        s = self.script(*tap, args=("--max-chars", 3))
        self.assertEqual([x[1] for x in s[-2:]], ["ab[A|", "ab[B|"])
        self.assertEqual(self.hits(*tap, args=("--max-chars", 3)), 1)
        t9 = (*self.typed("xyzw"), "do left", "do left", "do phone", "press 3 0", "press 5 0", "press 5 0", "press 2 0")
        s = self.script(*t9, args=("--max-chars", 6))
        self.assertEqual([x[1] for x in s[-4:]], ["xy[I|zw", "xy[Go|zw", "xy[Goo|z", "xy[Good|"])

    def test_number_field_takes_only_digits(self):
        """kbd_text.digits (kbdui's NUMERIC and PIN): a letter, a space, a line feed and a full-width digit stay
        out; the digits board's keys, the 0-9 characters and backspace work."""
        s = self.script("type 31", "type 61", "do space", "do enter", "type ff12", "do digits", "press 9 0",
                        "press 4 0", "do backspace", "type 37", args=("--digits", "--multiline"))
        self.assertEqual([x[1] for x in s], ["1|", "1|", "1|", "1|", "1|", "1|", "10|", "105|", "10|", "107|"])
        self.assertEqual([x[0] for x in s[1:5]], [EV_NONE] * 4)

    def test_cursor_moves_by_character(self):
        s = self.script("type e9", "type 2192", "do left", "do left", "do left", "do right", "do delete",
                        "do end", "type 21", "do home", "do backspace")
        self.assertEqual([x[1] for x in s], ["é|", "é→|", "é|→", "|é→", "|é→", "é|→", "é|", "é|", "é!|",
                                             "|é!", "|é!"])

    def test_cursor_moves_by_line(self):
        """Up and down (the Wii Menu's D-pad in a letter): the line before or after, the same column in characters,
        the line's end when it is shorter; nothing on the first or last line."""
        s = self.script("type e9", "type 62", "do enter", "type 63", "type 64", "type 65", "do enter", "type 66",
                        "do up", "do up", "do up", "do down", "do right", "do right", "do up", "do down", "do down",
                        "do down", args=("--multiline",))
        self.assertEqual([x[1] for x in s[8:]],
                         ["éb\\nc|de\\nf", "é|b\\ncde\\nf", "é|b\\ncde\\nf", "éb\\nc|de\\nf", "éb\\ncd|e\\nf",
                          "éb\\ncde|\\nf", "éb|\\ncde\\nf", "éb\\ncd|e\\nf", "éb\\ncde\\nf|", "éb\\ncde\\nf|"])

    def test_set_cursor_and_cut(self):
        """kbd_set_cursor (kbdui's Up and Down by displayed rows) puts the cursor at a byte, back to a character's
        start, the end when past it, and reports no change when the cursor stays (Up on the first row at the start);
        kbd_cut (the Menu's setLength, kbdui's row limit) cuts the text's end at a character, the cursor coming back
        with it, and does nothing when the text is no longer. Either settles a letter or T9 word being formed."""
        s = self.script("type e9", "type 62", "type 63", "cursor 1", "cursor 3", "cursor 99", "cut 3", "cut 9",
                        "cursor 0", "cursor 0", "cursor 1", "cut 1")
        self.assertEqual([(x[0], x[1]) for x in s[3:]],
                         [(1, "|ébc"), (1, "éb|c"), (1, "ébc|"), (1, "éb|"), (0, "éb|"), (1, "|éb"), (0, "|éb"),
                          (0, "|éb"), (1, "|")])
        s = self.script("do phone", "press 1 0", "cursor 0")
        self.assertEqual([x[1] for x in s[1:]], ["[A|", "|A"])
        # A letter being formed settles even where the cursor stays (a change), then the same place is none.
        s = self.script("do phone", "press 1 0", "cursor 99", "cursor 99")
        self.assertEqual([(x[0], x[1]) for x in s[2:]], [(1, "A|"), (0, "A|")])
        s = self.script("do phone", "press 0 0", "press 1 100", "cut 1")
        self.assertEqual([x[1] for x in s[2:]], ["[.a|", ".|"])
        self.assertEqual(self.hits("type 61", "type 62", "cut 1", "cut 9"), 1, "limit_hits counts a cut, not a no-op")

    def test_press_back_steps_backward(self):
        """kbd_press_back (the Wii Menu's B on a phone key): a multi-tap key starts at its last character and steps
        back, round at the start; A (kbd_press) steps forward from there; another key starts at its last. A key of
        any other board, and a T9 key, do what kbd_press does."""
        cycle = "".join(chr(int(c, 16)) for c in self.host("taps", "--dict", self.zsd, 2, 1).split()[2:])
        self.assertEqual(cycle[:4], "ABC2")
        s = self.script("do phone", "do predict", "back 1 0", "back 1 100", "press 1 200", "press 1 300",
                        "back 1 400", "back 2 500")
        last3 = self.host("taps", "--dict", self.zsd, 3, 0).split()[-1]   # Abc: small letters after the first
        self.assertEqual([x[1] for x in s[2:]], ["[%s|" % cycle[-1], "[%s|" % cycle[-2], "[%s|" % cycle[-1],
                                                 "[A|", "[%s|" % cycle[-1], "%s[%s|" % (cycle[-1], chr(int(last3, 16)))])
        self.assertEqual(self.script("back 11", "back 12")[-1][1], "qw|")
        t9 = [x[1] for x in self.script("do phone", *[f"back {k} 0" for k in (3, 5, 5, 2)])]
        self.assertEqual(t9[-1], "[Good|")

    def test_held_shift(self):
        """kbd_hold_shift (the Wii Menu's B held on QWERTY): the Shift layer while held, for every key; its release
        turns Shift off, the Shift key's too. Off QWERTY it does nothing."""
        lines = ("hold 1", "layer", "press 11", "press 1", "hold 1", "hold 0", "layer", "press 12",
                 "do shift", "hold 1", "hold 0", "press 13", "do caps", "hold 1", "layer", "press 14")
        out = self.host("script", "--dict", self.zsd, stdin="".join(x + "\n" for x in lines))
        self.assertEqual([x for x in out.split("\n") if x.startswith("layer")], ["layer 2", "layer 0", "layer 3"])
        s = self.script(*lines)
        self.assertEqual([x[0] for x in s[3:5]], [EV_NONE, EV_CHANGED], "held again: nothing; released: a change")
        self.assertEqual([x[1] for x in s if x[1] != s[0][1]][:2], ["Q|", "Q\\|"], "every key from the Shift layer")
        self.assertEqual(s[-1][1], "Q\\wer|", "Shift off at the release; with Caps, the Shift-Caps layer")
        s = self.script("do phone", "hold 1", "do qwerty", "press 11")
        self.assertEqual((s[1][0], s[-1][1]), (EV_NONE, "q|"), "held on the phone pad: no Shift")

    # ---- the boards of the US Wii Menu (wii-ipl tiPkData.cpp, tiSwData.cpp) ----

    def board(self, b, layer=0, page=0):
        keys = []
        for line in self.host("board", b, layer, page).split("\n")[:-1]:
            ch, act, phone = line.split()
            keys.append((int(ch, 16), int(act), int(phone)))
        return keys

    def chars(self, b, layer=0, page=0):
        return "".join(chr(c) if c else "." for c, _, _ in self.board(b, layer, page))

    # The Wii Menu's csUSKeyboard (src/keyboard/tiPkData.cpp), its four columns a key: plain, Caps, Shift,
    # Shift with Caps (KBD_LAYER_* 0-3). "." is an empty key (T_key_41-43).
    US_QWERTY = [
        "1234567890-qwertyuiopasdfghjkl:zxcvbnm,.=...[]'`/@",
        "1234567890-QWERTYUIOPASDFGHJKL:ZXCVBNM,.=...[]'`/@",
        "!\\#$%^&*()_QWERTYUIOPASDFGHJKL;ZXCVBNM<>+...{}\"?~|",
        "!\\#$%^&*()_qwertyuiopasdfghjkl;zxcvbnm<>+...{}\"?~|",
    ]

    # The Wii Menu's csSignKeyUS (src/keyboard/tiSwData.cpp): 10 pages of 20.
    US_SIGNS = [
        ".,\u2018:;\u201e\u201c\u201d'\"?!()_\u00bf\u00a1\u00ab\u00bb&",
        "[]{}\u00b7<>+-\u00d7\u00f7=\u00b1\u221e%\\/|\u00a7@",
        "^~\u2122\u00a9\u00ae\u00ba\u00aa\u266d\u266a*\u2190\u2192\u2191\u2193#$\u00a2\u20ac\u00a3\u00a5",
        "\u00e0\u00e1\u00e2\u00e4\u00e5\u00e6\u00e3\u00e7\u00e8\u00e9\u00ea\u00eb\u00ec\u00ed\u00ee\u00ef\u00f1"
        "\u00f2\u00f3\u00f4",
        "\u00f6\u0153\u00f8\u00f5\u00df\u00f9\u00fa\u00fb\u00fc\u00fd\u00ff\u00c0\u00c1\u00c2\u00c4\u00c5\u00c6"
        "\u00c3\u00c7\u00c8",
        "\u00c9\u00ca\u00cb\u00cc\u00cd\u00ce\u00cf\u00d1\u00d2\u00d3\u00d4\u00d6\u0152\u00d8\u00d5\u00d9\u00da"
        "\u00db\u00dc\u00dd",
        "\u0178\u03b1\u03b2\u03b3\u03b4\u03b5\u03b6\u03b7\u03b8\u03b9\u03ba\u03bb\u03bc\u03bd\u03be\u03bf\u03c0"
        "\u03c1\u03c3\u03c4",
        "\u03c5\u03c6\u03c7\u03c8\u03c9\u0391\u0392\u0393\u0394\u0395\u0396\u0397\u0398\u0399\u039a\u039b\u039c"
        "\u039d\u039e\u039f",
        "\u03a0\u03a1\u03a3\u03a4\u03a5\u03a6\u03a7\u03a8\u03a9\u037e\u0384\u0385\u0386\u0387\u0388\u0389\u038a"
        "\u038c\u038e\u038f",
        "\u0390\u03aa\u03ab\u03ac\u03ad\u03ae\u03af\u03b0\u03c2\u03ca\u03cb\u03cc\u03cd\u03ce\u25ce\u2606\u25cb"
        "\u25c7\u25a1\u25b3",
    ]

    def test_us_qwerty_layers(self):
        """Every key of the four layers is the Wii Menu's: Caps changes the letters only, Shift with Caps gives
        small letters and the shifted punctuation; an out of range layer shows the plain one."""
        self.assertEqual([self.chars(0, layer) for layer in range(4)], self.US_QWERTY)
        self.assertEqual(self.chars(0, 4), self.US_QWERTY[0])
        self.assertEqual([k[1:] for k in self.board(0)[41:44]], [(0, -1)] * 3)

    def test_shift_and_caps_pick_the_layer(self):
        """Shift is used up by one key, Caps stays: the keys 2, q and ` under each of the four layers (Shift with
        Caps by B held, the Wii Menu's one way to both)."""
        s = self.script("press 1", "press 11", "press 47",
                        "do caps", "press 1", "press 11", "press 47",
                        "hold 1", "press 1", "press 11", "press 47", "hold 0",
                        "do caps", "do shift", "press 1", "do shift", "press 11", "do shift", "press 47", "press 11")
        self.assertEqual(s[-1][1], "2q`2Q`\\q?\\Q?q|")
        self.assertEqual(self.script("do shift", "do shift", "press 11")[-1][1], "q|", "Shift again: off")

    def test_shift_and_caps_turn_each_other_off(self):
        """The Wii Menu's Shift and Caps keys (onKey): each turns the other off first."""
        self.assertEqual(self.script("do caps", "do shift", "press 11", "press 11")[-1][1], "Qq|", "Shift: Caps off")
        self.assertEqual(self.script("do shift", "do caps", "press 11", "press 11")[-1][1], "QQ|", "Caps: Shift off")

    def test_qwerty_starts_without_the_phone_case(self):
        """The phone pad's ABC is its case, no Shift: QWERTY reached through the symbols types small letters."""
        self.assertEqual(self.script("do phone", "mode 2", "do symbols", "do qwerty", "press 11")[-1][1], "q|")

    def test_phone_case_is_no_qwerty_shift(self):
        """QWERTY's Shift and the phone pad's case are apart: Abc and ABC leave the QWERTY layer plain, and Shift
        does not take Abc's capital (before kbd 0.4.0 one field held both)."""
        out = self.host("script", "--dict", self.zsd, stdin="do phone\nlayer\nmode 2\nlayer\n")
        self.assertEqual([x for x in out.split("\n") if x.startswith("layer")], ["layer 0", "layer 0"])
        self.assertEqual(self.script("do phone", "do shift", "press 1")[-1][1], "[A|")

    def test_symbols_from_the_phone_pad_take_qwerty_shift(self):
        """A letter typed (kbd_type, a USB keyboard's) with the symbols window open from the phone pad follows
        QWERTY's Shift, not Abc's capital: small, then a capital after Shift."""
        self.assertEqual(self.script("do phone", "do symbols", "type 61", "do shift", "type 62")[-1][1], "aB|")

    def test_symbol_pages(self):
        pages = [self.chars(1, 0, p) for p in range(10)]
        self.assertEqual(pages, self.US_SIGNS)
        self.assertEqual(self.chars(1, 0, 10), pages[0])     # out of range shows page 1

    def labels(self, *lines):
        out = self.host("script", "--dict", self.zsd, stdin="".join(x + "\n" for x in lines))
        return [x[6:] for x in out.split("\n") if x.startswith("label ")]

    def test_symbol_page_wraps_and_count(self):
        got = self.labels("do symbols", "label 0", "do prevpage", "label 0", "do prevpage", "label 0",
                          "do page", "do page", "label 0")
        self.assertEqual(got, [". page 1/10", "\u0390 page 10/10", "\u03a0 page 9/10", ". page 1/10"])
        self.assertEqual(self.host("board", 1, 0, 0).count("\n"), 20)

    def test_symbol_page_stays_across_boards(self):
        """The symbols window opens again on the page it was left on (the Wii Menu keeps it as MemoSetting's
        uSignPage), from the QWERTY board and the phone pad alike."""
        got = self.labels("do symbols", "do page", "do page", "label 0", "do qwerty", "do symbols", "label 0",
                          "do phone", "do symbols", "label 0")
        self.assertEqual([x.split(" ", 1)[1] for x in got], ["page 3/10"] * 3)

    def test_digits_board(self):
        keys = self.board(3)
        self.assertEqual("".join(chr(c) for c, _, _ in keys[:10]), "1234567890")
        self.assertEqual((keys[10][0], keys[10][1]), (0, 1))     # KBD_BACKSPACE
        self.assertEqual((len(keys), chr(keys[11][0])), (12, "."))   # W_CPkey_11, the IP address dot
        s = self.script("do digits", "press 0", "press 9", "press 8", "press 10", "press 2", "press 12")
        self.assertEqual([x[1] for x in s[1:]], ["1|", "10|", "109|", "10|", "103|", "103|"])
        self.assertEqual(s[-1][0], EV_NONE)

    def test_digits_field_takes_a_dot_only_when_asked(self):
        """kbd_text.digits refuses the dot key's '.' unless kbd_text.dot is set too (an IP address)."""
        typed = ("do digits", "press 0", "press 11", "press 1")
        self.assertEqual(self.script(*typed, args=("--digits",))[-1][1], "12|")
        self.assertEqual(self.script(*typed, args=("--digits", "--dot"))[-1][1], "1.2|")

    # ---- the phone pad's tabs ----

    def test_phone_mode_abc_capitalises_each_word(self):
        s = self.script("do phone", "do predict", "mode 0", "press 1 0", "tick 2000", "press 1 3000", "tick 5000",
                        "do space", "press 1 6000")
        self.assertEqual([x[1] for x in s[3:]], ["[A|", "A|", "A[a|", "Aa|", "Aa |", "Aa [A|"])

    def test_phone_modes_lower_upper_digits(self):
        s = self.script("do phone", "do predict", "mode 1", "press 1 0", "tick 2000", "mode 2", "press 1 3000",
                        "mode 3", "press 0", "press 10", "press 8")
        self.assertEqual([x[1] for x in s[3:]], ["[a|", "a|", "a|", "a[A|", "aA|", "aA1|", "aA10|", "aA109|"])
        self.assertEqual(self.script("mode 4")[0][0], EV_NONE)

    def test_phone_labels(self):
        def lab(mode, *idx):
            out = self.labels("do phone", f"mode {mode}", *[f"label {i}" for i in idx])
            return [x.split(" page")[0] for x in out]

        self.assertEqual(lab(0, *range(12)), [".,?@", "ABC", "DEF", "GHI", "JKL", "MNO", "PQRS", "TUV", "WXYZ",
                                              "", "_0", ""])
        self.assertEqual(lab(1, 1, 6, 8, 0, 10), ["abc", "pqrs", "wxyz", ".,?@", "_0"])
        self.assertEqual(lab(2, 1, 7), ["ABC", "TUV"])
        self.assertEqual(lab(3, *range(12)), ["1", "2", "3", "4", "5", "6", "7", "8", "9", "", "0", ""])

    # ---- damage ----

    def test_damaged_dictionaries(self):
        """300 cut or scrambled dictionaries and every cut of a word list, in one kbd_host (its fuzz mode): each
        through prediction by letters and by keys and the multi-tap cycle. The first file is the whole dictionary,
        whose counts must be what predict and taps give for it: the fuzz mode predicts as they do."""
        seed = 7
        rng = random.Random(seed)
        queries = ["the", "=4663", "go", "l'ho", "john'", "a", "zz", "w", "z"]
        files = [("zsd", DICT)]
        for i in range(300):
            data = bytearray(DICT)
            if i % 3 == 0:
                data = data[:rng.randrange(len(data))]
            else:
                for _ in range(rng.randrange(1, 8)):
                    data[rng.randrange(len(data))] = rng.randrange(256)
            files.append(("zsd", bytes(data)))
        words = znd(["wii", "zelda"])
        files += [("znd", words[:cut]) for cut in range(0, len(words), 3)]
        listing = []
        for k, (kind, data) in enumerate(files):
            p = self.dir / f"fuzz{k}.{kind}"
            p.write_bytes(data)
            listing.append(f"{kind} {p}\n")
        (self.dir / "fuzz.txt").write_text("".join(listing), encoding="utf-8")
        out = self.host("fuzz", self.dir / "fuzz.txt", stdin="".join(q + "\n" for q in queries), timeout=120)
        lines = out.split("\n")[:-1]
        self.assertEqual(len(lines), len(files), f"seed {seed}: a file ended the run")
        self.assertEqual([x.split()[0] for x in lines], [str(k) for k in range(len(files))])
        by = [sum(len(c) for c in self.predict(*queries, keys=keys, extra=False, blocked=True))
              for keys in (False, True)]
        taps = len(self.host("taps", "--dict", self.zsd, 2, 1).split("\n")[1].split())
        self.assertGreater(by[0], 0)
        self.assertEqual(lines[0], f"0 open 0 cands {by[0]} {by[1]} taps {taps}")

    def test_blocked_list_to_the_last_byte(self):
        """A blocked list whose last word ends on the dictionary's last byte opens and filters; the same file
        with that word's length one byte longer is refused, KBD_E_SHORT (-2), not read one byte past the end."""
        data = zsd(["good", "the"], blocked=["darn"])   # records 0, 1, 4: the blocked list ends the file
        mark = len("zicorp20051208000112128")   # the last entry, zsd()'s watermark
        self.assertEqual(data[-mark - 1], mark)
        long = bytearray(data)
        long[-mark - 1] += 1
        got = []
        for name, d in (("fits.zsd", data), ("long.zsd", bytes(long))):
            (self.dir / name).write_bytes(d)
            got.append(self.host("predict", "--dict", self.dir / name, "--blocked", stdin="=darn\n"))
        self.assertEqual(got, ["dict 0\ndarn/1/3/0\n", "dict -2\n\n"])

    @testenv.needs("KBD_EZT")
    def test_real_dictionaries(self):
        """Each of the Wii's system dictionaries offers every word of its list
        as typed in full (one run per dictionary, all at once)."""
        ezt = pathlib.Path(testenv.data("KBD_EZT"))
        dicts = sorted(ezt.glob("*eZTSystem*.zsd"))
        self.assertTrue(dicts, f"no *eZTSystem*.zsd in {ezt}")

        def run(zsd_path):
            name = zsd_path.stem.split("eZTSystem")[1]
            words = [w for w in (ezt / "words" / (name + ".txt")).read_text("utf-8").split("\n") if w]
            out = self.host("predict", "--dict", zsd_path, "--max", 40, "--blocked",
                            stdin="".join("=" + w + "\n" for w in words), timeout=600)
            return words, out.split("\n")

        with concurrent.futures.ThreadPoolExecutor(len(dicts)) as pool:
            runs = {d: pool.submit(run, d) for d in dicts}
        for zsd_path, run in runs.items():
            with self.subTest(zsd_path.name):
                words, lines = run.result()
                self.assertEqual((lines[0], lines[-1], len(lines) - 2), ("dict 0", "", len(words)))
                missing = [w for w, line in zip(words, lines[1:]) if not any(
                    c.rsplit("/", 3)[:2] == [w, "1"] for c in line.split("\t"))]
                self.assertEqual(missing, [])


if __name__ == "__main__":
    unittest.main()
