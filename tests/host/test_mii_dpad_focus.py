"""The D-pad moving the focus in the Mii picker (miipick.c) and the Mii
playground (miiplay.c) pulses the controller that moved it
(view_dpad_focused, as HBC's other views do; issue #33), a page change
counting as a move (the same widget then holds another Mii or item); A in
the same frame does not."""

import pathlib
import unittest

SOURCE = pathlib.Path(__file__).resolve().parents[2] / "channel/channelapp/source"
PULSE = "if ((bd & PADS_DPAD) && !(bd & PADS_A))\n\t\t\tview_dpad_focused(v, was);"


def body(path, head):
    src = (SOURCE / path).read_text(encoding="utf-8")
    start = src.index(head)
    return src[start:src.index("\n}\n", start)]


class MiiDpadFocusTest(unittest.TestCase):
    def test_picker(self):
        loop = body("miipick.c", "int show_mii_picker(")
        # The focus before the move, -1 after a page change, the pulse after both.
        before = loop.index("was = v->focus;")
        self.assertLess(before, loop.index("at = move(v, page, bd);"))
        page = loop.index("was = -1;")
        self.assertLess(loop.index("show_page(v, page);", before), page)
        self.assertLess(page, loop.index(PULSE))

    def test_playground(self):
        loop = body("miiplay.c", "while (true) {")
        before = loop.index("at = was = v->focus;")
        page = loop.index("was = -1;")
        pulse = loop.index(PULSE)
        self.assertLess(before, page)
        self.assertLess(page, pulse)
        # After the last D-pad move (Down), before A presses a button.
        self.assertLess(loop.index("if (bd & PADS_DOWN)"), pulse)
        self.assertLess(pulse, loop.index("if ((bd & PADS_A) && !(bh & PADS_B))"))


if __name__ == "__main__":
    unittest.main()
