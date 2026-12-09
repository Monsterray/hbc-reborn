"""The keyboard playground's fields (channel/channelapp/source/kbdplay_fields.c), on the PC: the table (a preset each,
the secret fields with no sample, only the PIN masked inside its keyboard, one field with kbdui's repeat_typing option
on and one with its refuse_past_limit option, and no preset with either), what a box shows (a secret field's "****"
once it holds text, and never its text), the keyboard's setting for a field (the preset with the field's limits and
hint, a secret field opening empty and with prediction and learning off and no learned words), what the status may
say of a field's focus (a secret field's never its character, and its key only until someone at the Wii uses the
keyboard), the text OK stores (cut whole characters), and the tabs' pages and the D-pad's moves between the boxes
and the tabs. The playground itself is checked on a Wii with tests/wii/wii_kbdplay.py."""

import os
import pathlib
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
CC = os.environ.get("CC") or shutil.which("clang") or shutil.which("gcc") or shutil.which("cc")
SOURCE = ROOT / "channel/channelapp/source"

CHECK = r"""
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "kbdplay_fields.h"
#include "../../../sdk/kbdui/kbdui_debug.h"

static kp_texts t;

static int field(const char *title) {
    int f;
    for (f = 0; f < kp_field_count; ++f)
        if (!strcmp(kp_fields[f].title, title))
            return f;
    assert(!"no such field");
    return -1;
}

static void table(void) {
    int f, tab, n = 0, masked = 0;
    assert(kp_field_count == 16);
    for (tab = 0; tab < KP_TABS; ++tab) {
        assert(kp_tab_names[tab][0]);
        assert(kp_tab_count(tab) > 0);
        n += kp_tab_count(tab);
    }
    assert(n == kp_field_count);   // every field on a tab
    for (f = 0; f < kp_field_count; ++f) {
        const kp_field *k = &kp_fields[f];
        kbdui_options o;
        assert(k->title[0]);
        assert(kbdui_preset_name(k->preset)[0]);
        assert(kbdui_preset_options(k->preset, &o) == KBDUI_OK);
        assert(!k->secret || !k->sample);   // a secret field starts empty
        assert(!k->hint || k->hint[0]);
        masked += o.secret;
        assert(!o.repeat_typing);   // every preset keeps the Menu's rule; only a field turns kbdui's repeat on
        assert(!o.refuse_past_limit);   // the same for the limit's rule
        if (o.secret)
            assert(!strcmp(k->title, "PIN") && k->secret);   // only the PIN is masked inside its keyboard
    }
    assert(masked == 1);
    for (f = 0; f < kp_field_count; ++f)   // one field tries kbdui's repeat_typing: the full keyboard, not secret
        if (kp_fields[f].repeat_typing)
            assert(f == field("Every key repeats") && !kp_fields[f].secret && kp_fields[f].preset == KBDUI_PRESET_DEFAULT);
    for (f = 0; f < kp_field_count; ++f)   // one field tries kbdui's refuse_past_limit: the Wii name's twin, its sample at the limit
        if (kp_fields[f].refuse_past_limit)
            assert(f == field("Full name refuses keys") && kp_fields[f].preset == kp_fields[field("Wii name")].preset &&
                   kp_fields[f].limit == kp_fields[field("Wii name")].limit && kp_length(kp_fields[f].sample) == 10);
    assert(kp_fields[field("Wireless key")].secret && kp_fields[field("Secret answer")].secret);
}

static void shown(void) {
    int pin = field("PIN"), name = field("Wii name"), key = field("Wireless key");
    kp_texts_init(&t);
    assert(!strcmp(kp_shown(&t, name), "Wii"));
    assert(!strcmp(kp_shown(&t, pin), ""));   // empty: nothing to hide
    kp_store(&t, pin, "1234");
    assert(!strcmp(kp_shown(&t, pin), KP_SECRET_SHOWN));
    kp_store(&t, pin, "12");
    assert(!strcmp(kp_shown(&t, pin), KP_SECRET_SHOWN));   // the same whatever its length
    kp_store(&t, key, "a long key of many letters");
    assert(!strcmp(kp_shown(&t, key), KP_SECRET_SHOWN));
    kp_store(&t, name, "Den");
    assert(!strcmp(kp_shown(&t, name), "Den"));
    assert(!strcmp(kp_shown(&t, -1), "") && !strcmp(kp_shown(&t, kp_field_count), ""));
}

static void setting(void) {
    kbdui_setting s;
    int ip = field("IP address"), pin = field("PIN"), mii = field("Mii name"), wn = field("Wii Number");
    int letter = field("Message Board letter");

    kp_texts_init(&t);
    memset(&s, 0, sizeof(s));
    assert(kp_setting(&t, ip, &s) == KBDUI_OK);
    assert(s.opt.base == KBDUI_BASE_NUMBER && s.opt.dot && s.opt.box == KBDUI_BOX_BIG);
    assert(s.opt.limit == 15 && s.opt.rows == 1);
    assert(!strcmp(s.initial, "192.168.1.10") && !strcmp(s.hint, "Enter your IP Address."));

    memset(&s, 0, sizeof(s));
    kp_store(&t, pin, "4321");
    assert(kp_setting(&t, pin, &s) == KBDUI_OK);
    assert(s.opt.secret && s.opt.limit == 4 && s.opt.base == KBDUI_BASE_NUMBER);
    assert(!strcmp(s.initial, ""));   // a secret field opens empty
    assert(!strcmp(s.hint, "Enter your PIN."));

    memset(&s, 0, sizeof(s));
    assert(kp_setting(&t, mii, &s) == KBDUI_OK);
    assert(s.hint == NULL && s.opt.limit == 10 && s.opt.rows == 1 && !s.opt.secret);

    memset(&s, 0, sizeof(s));
    assert(kp_setting(&t, wn, &s) == KBDUI_OK);
    assert(s.opt.separators && s.opt.limit == 16 && s.hint == NULL);

    memset(&s, 0, sizeof(s));
    assert(kp_setting(&t, letter, &s) == KBDUI_OK);
    assert(s.opt.box == KBDUI_BOX_LETTER && s.opt.limit == 256 && s.opt.rows == 16 && s.opt.linefeed);
    assert(strchr(s.initial, '\n'));   // the letter's sample has two lines

    memset(&s, 0, sizeof(s));   // the survey's Proxy server: QWERTY alone, 255 / 16, its hint
    assert(kp_setting(&t, field("Proxy server"), &s) == KBDUI_OK);
    assert(s.opt.base == KBDUI_BASE_TEXT && s.opt.first == KBD_QWERTY && !s.opt.board_switch);
    assert(s.opt.limit == 255 && s.opt.rows == 16 && !kp_fields[field("Proxy server")].secret);
    assert(!strcmp(s.hint, "Enter the name of your proxy server.") && !strcmp(s.initial, "proxy.example.com"));
    assert(kp_tab_field(KP_TAB_TEXT, 5) == field("Proxy server"));

    memset(&s, 0, sizeof(s));   // kbdui's repeat option on for that field alone
    assert(kp_setting(&t, field("Every key repeats"), &s) == KBDUI_OK && s.opt.repeat_typing && s.opt.linefeed);
    memset(&s, 0, sizeof(s));
    assert(kp_setting(&t, letter, &s) == KBDUI_OK && !s.opt.repeat_typing && !s.opt.refuse_past_limit);
    memset(&s, 0, sizeof(s));   // kbdui's limit rule for that field alone
    assert(kp_setting(&t, field("Full name refuses keys"), &s) == KBDUI_OK && s.opt.refuse_past_limit &&
           s.opt.limit == 10 && !strcmp(s.initial, "Playground"));
    memset(&s, 0, sizeof(s));
    assert(kp_setting(&t, field("Wii name"), &s) == KBDUI_OK && !s.opt.refuse_past_limit);

    s.hint = "kept";
    assert(kp_setting(&t, -1, &s) == KBDUI_E_UNSUPPORTED && !strcmp(s.hint, "kept"));
    assert(kp_setting(&t, kp_field_count, &s) == KBDUI_E_UNSUPPORTED);
}

// A secret field teaches this Wii's learned words nothing: prediction and learning off and the caller's learned
// words dropped, whatever its preset says; a field that is not secret keeps the caller's.
static void secret_learns_nothing(void) {
    static kbd_learned learned;
    int f;

    kp_texts_init(&t);
    for (f = 0; f < kp_field_count; ++f) {
        kbdui_setting s;
        kbdui_options e;

        memset(&s, 0, sizeof(s));
        s.learned = &learned;
        assert(kp_setting(&t, f, &s) == KBDUI_OK);
        if (!kp_fields[f].secret) {
            assert(s.learned == &learned);
            continue;
        }
        assert(s.learned == NULL && !s.opt.predict && !s.opt.dictionary && !s.opt.learn);
        assert(kbdui_options_effective(&s.opt, &e) == KBDUI_OK && !e.predict && !e.learn);
    }
}

// The status's focus: a field that is not secret, all of it; a secret one, the key without its character while
// only the PC has driven it, then nothing; a field out of range, nothing.
static void focus_shown(void) {
    int f;

    for (f = 0; f < kp_field_count; ++f) {
        if (kp_fields[f].secret) {
            assert(kp_focus_show(f, false) == KP_FOCUS_PLACE);
            assert(kp_focus_show(f, true) == KP_FOCUS_NONE);
        } else {
            assert(kp_focus_show(f, false) == KP_FOCUS_ALL && kp_focus_show(f, true) == KP_FOCUS_ALL);
        }
    }
    assert(kp_focus_show(-1, false) == KP_FOCUS_NONE && kp_focus_show(kp_field_count, false) == KP_FOCUS_NONE);
}

static void store(void) {
    static char big[1200];
    int f = field("Photo letter"), i;
    size_t n;

    for (i = 0; i < 599; ++i)
        memcpy(big + 2 * i, "\xc3\xa9", 2);   // e acute, two bytes
    big[1198] = 0;
    kp_store(&t, f, big);
    n = strlen(t.text[f]);
    assert(n < KP_TEXT_BYTES && n % 2 == 0 && n >= KP_TEXT_BYTES - 2);   // whole characters only
    assert(kp_length(t.text[f]) == (int) n / 2);
    assert(kp_length("") == 0 && kp_length("abc") == 3 && kp_length("a\xc3\xa9\xe2\x82\xac") == 3);
    kp_store(&t, -1, "x");   // out of range: nothing
}

static void pages(void) {
    assert(kp_pages(KP_TAB_NAMES, 4) == 1);
    assert(kp_pages(KP_TAB_TEXT, 4) == 2);
    assert(kp_pages(KP_TAB_NUMBERS, 4) == 1);
    assert(kp_pages(KP_TAB_TEXT, 1) == 8 && kp_pages(KP_TAB_TEXT, 0) == 1);
    assert(kp_tab_field(KP_TAB_NAMES, 0) == field("Wii name"));
    assert(kp_tab_field(KP_TAB_NUMBERS, 3) == field("PIN"));
    assert(kp_tab_field(KP_TAB_NUMBERS, 4) == -1 && kp_tab_field(KP_TAB_NUMBERS, -1) == -1);
}

static void nav(void) {
    kp_nav n = { .per_page = 4 };
    int i;

    kp_nav_open(&n, KP_TAB_TEXT);
    assert(n.page == 0 && !n.on_tabs && n.at == 0 && kp_nav_field(&n) == field("Message Board letter"));
    assert(kp_nav_boxes(&n) == 4);
    for (i = 0; i < 3; ++i)
        kp_nav_step(&n, KP_DOWN);
    assert(!n.on_tabs && n.at == 3 && kp_nav_field(&n) == field("Network name (SSID)"));
    kp_nav_step(&n, KP_DOWN);   // off the last box: the tabs, on the one shown
    assert(n.on_tabs && n.at == KP_TAB_TEXT && kp_nav_field(&n) == -1);
    kp_nav_step(&n, KP_DOWN);   // and round to the first box
    assert(!n.on_tabs && n.at == 0);
    kp_nav_step(&n, KP_UP);
    assert(n.on_tabs && n.at == KP_TAB_TEXT);
    kp_nav_step(&n, KP_UP);   // up from the tabs: the last box
    assert(!n.on_tabs && n.at == 3);
    kp_nav_step(&n, KP_RIGHT);   // the next page has four boxes: the focus keeps its slot
    assert(n.page == 1 && n.at == 3 && kp_nav_boxes(&n) == 4 && kp_nav_field(&n) == field("Every key repeats"));
    assert(kp_nav_slot_field(&n, 1) == field("Proxy server") && kp_nav_slot_field(&n, 4) == -1);
    kp_nav_step(&n, KP_RIGHT);   // round to the first page, the slot kept
    assert(n.page == 0 && n.at == 3);
    kp_nav_step(&n, KP_LEFT);
    assert(n.page == 1 && n.at == 3);
    kp_nav_step(&n, KP_DOWN);
    kp_nav_step(&n, KP_RIGHT);   // on the tabs, Right goes to the next tab, which is not opened
    assert(n.on_tabs && n.at == KP_TAB_NUMBERS && n.tab == KP_TAB_TEXT && n.page == 1);
    kp_nav_step(&n, KP_RIGHT);
    assert(n.at == KP_TAB_NAMES);
    kp_nav_step(&n, KP_LEFT);
    kp_nav_step(&n, KP_LEFT);
    assert(n.at == KP_TAB_TEXT);
    n.per_page = 5;   // the Text tab's 8 boxes as 5, then 3
    kp_nav_open(&n, KP_TAB_TEXT);
    for (i = 0; i < 4; ++i)
        kp_nav_step(&n, KP_DOWN);
    kp_nav_step(&n, KP_RIGHT);   // a page with fewer boxes: the focus on its last
    assert(n.page == 1 && n.at == 2 && kp_nav_boxes(&n) == 3 && kp_nav_field(&n) == field("Every key repeats"));
    n.per_page = 4;
    kp_nav_open(&n, KP_TAB_NUMBERS);
    assert(n.tab == KP_TAB_NUMBERS && n.page == 0 && !n.on_tabs && n.at == 0);
    kp_nav_step(&n, KP_LEFT);   // one page: Left and Right keep it
    assert(n.page == 0 && n.at == 0);
    kp_nav_open(&n, 99);
    assert(n.tab == 0);
}

int main(void) {
    table();
    shown();
    setting();
    secret_learns_nothing();
    focus_shown();
    store();
    pages();
    nav();
    puts("ok");
    return 0;
}
"""


@unittest.skipUnless(CC, "no C compiler")
class KeyboardPlaygroundFieldsTest(unittest.TestCase):
    def test_fields_masking_and_pages(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp = pathlib.Path(tmp)
            (tmp / "check.c").write_text(CHECK, newline="\n")
            exe = tmp / ("check.exe" if os.name == "nt" else "check")
            subprocess.run([CC, "-std=c11", "-Wall", "-Wextra", "-Werror", "-I", str(SOURCE),
                            str(tmp / "check.c"), str(SOURCE / "kbdplay_fields.c"),
                            str(ROOT / "sdk/kbdui/ku_config.c"), "-o", str(exe)], check=True)
            r = subprocess.run([str(exe)], capture_output=True, text=True)
            self.assertEqual(r.returncode, 0, r.stderr)
            self.assertEqual(r.stdout.strip(), "ok")

    def test_wired(self):
        """HOME > HBC lists it, the PC's HBCB y opens it, HBCS carries its status, and hbc.py sends y."""
        home = (SOURCE / "home.c").read_text(encoding="utf-8")
        devnet = (SOURCE / "devnet.c").read_text(encoding="utf-8")
        main = (SOURCE / "main.c").read_text(encoding="utf-8")
        tool = (ROOT / "tools/hbc.py").read_text(encoding="utf-8")
        self.assertIn('"Keyboard playground", NULL, pick, (void *) HOME_KBDPLAY', home)
        self.assertIn("else if (buf[i] == 'y')\n\t\t\t\tkbdplay_ask();", devnet)
        self.assertIn("kbdplay_status_json(buf + n, size - n)", devnet)
        self.assertIn("if (kbdplay_asked()) {", main)
        self.assertIn("case HOME_KBDPLAY:", main)
        self.assertIn('b"udlrab12+-mpkscy"', tool)

    def test_dpad_focus_pulses(self):
        """The D-pad moving the focus between the playground's boxes and tabs, and between the keyboard test's
        buttons, pulses the controller that moved it (view_dpad_focused, as HBC's other views do), a page change
        counting as a move (the same widget then holds another field); A in the same frame does not."""
        def body(path, head):
            src = (SOURCE / path).read_text(encoding="utf-8")
            start = src.index(head)
            return src[start:src.index("\n}\n", start)]

        run = body("kbdplay.c", "static void run(void) {")
        self.assertIn("focus_was = v->focus;", run)
        self.assertIn("focus_was = -1;", run)
        self.assertIn("if ((bd & PADS_DPAD) && !(bd & PADS_A))\n\t\t\tview_dpad_focused(v, focus_was);", run)
        move = body("kbdtest_widgets.c", "static void move_focus(view *v, int dx, int dy) {")
        self.assertIn("s8 was = v->focus;", move)
        self.assertTrue(move.rstrip().endswith("view_dpad_focused(v, was);"), move)


if __name__ == "__main__":
    unittest.main()
