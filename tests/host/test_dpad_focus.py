"""The D-pad moving the focus pulses the controller that moved it
(view_dpad_focused, as HBC's other views do; issue #33), a page change
counting as a move (the same widget then holds another item); A in the same
frame does not. One table of the views that do it themselves: the Mii picker
(miipick.c), the Mii playground (miiplay.c), the keyboard playground's boxes
and tabs (kbdplay.c) and the keyboard test's buttons (kbdtest_widgets.c).
These stay checks of the source text: the view loops need GX and libogc's
pads, so no host build of them runs."""

import pathlib
import unittest

SOURCE = pathlib.Path(__file__).resolve().parents[2] / "channel/channelapp/source"


def pulse(var):
    return f"if ((bd & PADS_DPAD) && !(bd & PADS_A))\n\t\t\tview_dpad_focused(v, {var});"


# (file, the function's first line, what it must hold in this order, whether the last of it ends the function)
VIEWS = [
    # the focus before the move, -1 after a page change, the pulse after both
    ("miipick.c", "int show_mii_picker(",
     ["was = v->focus;", "at = move(v, page, bd);", "show_page(v, page);", "was = -1;", pulse("was")], False),
    # ...after the last D-pad move (Down), before A presses a button
    ("miiplay.c", "while (true) {",
     ["at = was = v->focus;", "was = -1;", "if (bd & PADS_DOWN)", pulse("was"),
      "if ((bd & PADS_A) && !(bh & PADS_B))"], False),
    ("kbdplay.c", "static void run(void) {", ["focus_was = v->focus;", "focus_was = -1;", pulse("focus_was")], False),
    # called for D-pad moves only: the pulse is its last statement
    ("kbdtest_widgets.c", "static void move_focus(view *v, int dx, int dy) {",
     ["s8 was = v->focus;", "view_dpad_focused(v, was);"], True),
]


def body(path, head):
    src = (SOURCE / path).read_text(encoding="utf-8")
    start = src.index(head)
    return src[start:src.index("\n}\n", start)]


class DpadFocusTest(unittest.TestCase):
    def test_dpad_focus_pulses(self):
        for path, head, steps, last in VIEWS:
            with self.subTest(path):
                text, at, before = body(path, head), 0, head
                for step in steps:
                    found = text.find(step, at)
                    if found < 0:
                        self.fail(f"no {step!r} after {before!r}")
                    at, before = found + len(step), step
                if last:
                    self.assertEqual(text[at:].strip(), "", "the pulse ends the function")


if __name__ == "__main__":
    unittest.main()
