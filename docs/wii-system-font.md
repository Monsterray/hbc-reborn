# The Wii's system font: what is in it, for app makers

The Wii keeps two system fonts in its shared contents (/shared1, content
00000003): `wbf1.brfna` and `wbf2.brfna`, NW4R fonts with Huffman-packed
sheets. Apps cannot read /shared1 themselves (IOS refuses it without the
lifted NAND check), so HBC copies both to the SD card with HOME > HBC >
Save Wii Menu art (1.16.2):

    sd:/wiimenu/font/wbf1.brfna
    sd:/wiimenu/font/wbf2.brfna

We don't ship the font: it is Nintendo's. An app that finds it on the card can
draw text in the Wii's own lettering, and should fall back to its own font
when it is missing.

Found on the dev Wii on 2026-11-22, by drawing every glyph.

## The font

- 7,361 glyphs; both fonts cover the same characters.
- Cell 30x36 pixels, baseline 30, line feed 38, ascent 31; sheets 128x1024,
  GX format 0 (I4: the intensity is the alpha).
- The glyph for a missing character is glyph 362.

| Block | Glyphs | |
|---|---:|---|
| ASCII and Latin-1 | 190 | all of U+0020-007E and U+00A0-00FF |
| Latin Extended-A | 7 | only Œ œ Š š Ÿ Ž ž: no Polish, Czech or Turkish letters |
| Greek, Cyrillic | 74, 66 | the basic alphabets, no accented Greek |
| Punctuation | 21 | ‐ – — ― ‘ ’ ‚ “ ” „ † ‡ • ‥ … ‰ ′ ″ ‹ › ※ |
| Euro, letterlike | 6 | € ℃ № ℡ ™ Å |
| Roman numerals | 20 | Ⅰ-Ⅹ, ⅰ-ⅹ |
| Arrows | 6 | ← ↑ → ↓ ⇒ ⇔ (no ⇄, ◀ or ▶) |
| Technical | 1 | ⌒ |
| Math | 36 | ∀ ∂ ∃ ∇ ∈ ∋ ∑ √ ∝ ∞ ∠ ∧ ∨ ∩ ∪ ∫ ≠ ≡ ≦ ≧ ≪ ≫ ⊂ ⊃ ... |
| Circled numbers | 20 | ① to ⑳ |
| Box drawing | 32 | ─ ━ │ ┃ and the corners, tees and crosses in both weights |
| Shapes | 12 | ■ □ ▲ △ ▼ ▽ ◆ ◇ ○ ◎ ● ◯ |
| Symbols | 7 | ★ ☆ ♀ ♂ ♪ ♭ ♯ |
| Japanese | 6,755 | kana, CJK punctuation, 6,356 kanji, full-width forms, squared units (㌢ ㍍ ㎏ ...) |
| Private use | 108 | U+E000-E06B: the Wii's own icons (below) |

## The private-use icons (U+E000-E06B)

Put these in text like any other character (UTF-8 `\xEE\x80\x80` for
U+E000, or `L""`). The names are ours; Nintendo's are not known.

| Code | Icon | Code | Icon |
|---|---|---|---|
| E000-E005 | GameCube-style A, B, X, Y, L, R buttons (filled) | E040 | power button |
| E006 | + Control Pad (filled) | E041 | + Control Pad (outline) |
| E007 | alarm clock | E042 | Wii Remote A (Ⓐ) |
| E008-E00B | faces: happy, angry, sad, blank | E043 | Wii Remote B (the trigger) |
| E00C-E00F | weather: sun, cloud, umbrella, snowman | E044 | HOME button |
| E010, E011 | boxed ! and ? | E045, E046 | + and − buttons |
| E012 | letter (mail) | E047, E048 | 1 and 2 buttons |
| E013 | mobile phone | E049 | Nunchuk Control Stick |
| E014 | boxed plus | E04A, E04B | Nunchuk C and Z |
| E015-E018 | card suits ♠ ♦ ♥ ♣ (filled) | E04C-E04F | Classic Controller a, b, x, y |
| E019-E01C | thick arrows right, left, up, down | E050, E051 | Classic L, R (round) |
| E01D-E01F | empty (a crossed box) | E052, E053 | Classic L, R (flat) |
| E020-E027 | dot patterns (probably signal or level bars) | E054, E055 | Classic ZL, ZR |
| E028 | large × | E056 | Enter (↵) |
| E029-E02E | boxed letters A B C D A M | E057 | space (␣) |
| E02F | empty | E058 | pointer hand |
| E030-E035 | letter parts P I C T H A (a wide logo split into pieces) | E059-E05C | pointer hand, players 1-4 |
| E036-E03F | empty or crossed boxes | E05D | grabbing hand |
| | | E05E-E061 | grabbing hand, players 1-4 |
| | | E062 | open hand |
| | | E063-E066 | open hand, players 1-4 |
| | | E067 | the "Wii" logo |
| | | E068-E06A | superscript "er", "re", "e" (French 1er, 1re, 2e) |
| | | E06B | boxed ? |

The ones most apps want: **Ⓐ E042, B E043, HOME E044, + E045, − E046,
① E047, ② E048, D-pad E041, power E040, Wii E067, ↵ E056, and the pointer
hands E058-E066**. A help line such as "Ⓐ Select  B Back  HOME Menu" is
`" Select   Back   Menu"`.

## The Wii Menu's clock font

The Wii Menu's `font/font.ash` is not a text font: its 91 glyphs are the
clock's and calendar's digits, the letters of the day and month names, and the
kanji 年 月 日 and the weekdays. Use wbf1 for text.

## See also

- [mii/README.md](mii/README.md): the Mii faces, saved the same way.
- [sdk/wiifmt](../sdk/wiifmt/README.md) reads the font in place
  (`wf_font_open`, `wf_font_glyph`, `wf_font_sheet` unpacks a sheet for GX),
  and [sdk/lytgx](../sdk/lytgx/README.md) draws text in it (`lg_font_load`);
  [sdk/kbdui](../sdk/kbdui/README.md)'s keyboard labels its keys with it.
