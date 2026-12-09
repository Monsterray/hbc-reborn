# The standard-drawing plan for sdk/mii (old, partly done)

**Not the sdk/mii 2.0.0 release.** This is an older plan for a larger
rewrite of the Mii drawing API. It was called "sdk/mii 2.0" when it was
written (HBC 1.11.2, October 2026), before the version numbers reached
2.0.0. The 2.0.0 of `mii.h` and `miidraw.h` (HBC 1.16.5) is a different
change: the 2026-12-08 clean-up (sdk/mii/README.md, "Versions").

It makes the right way to draw a Mii the easy way, for every app
(WiiStation first). Status: steps 1 and 1b are done and shipped as the
drawing versions 1.1.0 to 1.5.1 (HBC 1.11.3 to 1.12.5); steps 2 to 6, the
new drawing API, were never started. Begun on branch `mii-sdk-2` from HBC
1.11.1; the work since is on master. Where the text below says "2.0", it
means this plan, not a version number.

## What "standard" means here

These patterns come from Nintendo's own Mii library (RFL, in the Wii Menu
decompilation: docs/mii/rendering.md, sections 1.5 and 1.6) and
from NW4R's model drawing:

- **The app owns the camera.** The library draws into the app's frame with
  the app's matrices, lights and blending (`RFLSetMtx`,
  `RFLLoadDrawSetting`).
- **Two passes.** The opaque pass (`RFLDrawOpa`) and the translucent pass
  (`RFLDrawXlu`) are separate calls, so an app draws all its opaque objects,
  then all its translucent ones.
- **Static geometry.** Display lists are built once; each frame only the
  matrices change.
- **Bodies skinned on the GPU.** The Mii Channel's MDL0 display lists carry
  per-vertex matrix indexes. Each frame the app loads about 20 bone matrices
  and a few weighted ones; the GPU poses the vertices.
- **Icons offscreen, once.** `RFLMakeIcon` uses a tight camera (near 500,
  far 700) and draws the translucent pass twice so the copied alpha is right.

## Where 1.1.x differs, and what the plan does

| | 1.1.x | The plan |
|---|---|---|
| Body | CPU skinning (0.8 ms), 54 KB of vertices through the FIFO a frame | the MDL0's own display lists, matrix palette on the GPU: about 1 KB a frame, no per-vertex CPU work. CPU skinning stays as the host tests' reference (done: HBC 1.11.3) |
| Passes | `mii_draw` does both | `mii_draw_opa` and `mii_draw_xlu`; `mii_draw` = both, in order |
| GX state | about 15 changes the app must undo | `mii_draw_setup` / `mii_draw_done`: one documented state, set and handed back |
| Depth | the app must know to give a wide range | `mii_view` reports the range the Mii needs; documented and checked |
| A Mii in a UI rectangle | each app works it out (HBC's avatar) | `mii_draw_in_rect`, with the render mode the app chooses (below) |
| Icons | `mii_icon` / `mii_capture` | match `RFLMakeIcon`: tight camera, two-pass translucent alpha, RGB5A3 or RGBA8 |

## Render modes for a Mii in a rectangle

The app picks one:

- **`MII_RECT_IN_PLACE`**: drawn into the frame being built, with the whole
  depth range in front of the rectangle's depth, which is then put back.
  - Cheapest; hard edges (the EFB has no supersampling).
- **`MII_RECT_SUPERSAMPLED`**: drawn at twice the size into the EFB's
  corner, copied out box-filtered (smooth edges) as an RGBA8 texture, then
  drawn as a sprite.
  - Costs about 0.3 ms of GPU time a frame, an RGBA6 pass, and the GX state
    to restore after.
  - Call it before the frame, as `mii_capture` is called today.
  - The hangs 1.10.21 blamed on capturing were HBC's GX FIFO in MEM2, not
    the copy (docs/history/1.10.md, 1.10.26).

HBC will offer both modes, with a setting.

## Steps

1. **GPU body.** Done (HBC 1.11.3): avatar CPU time 0.73 ms to 0.13 ms a
   frame, FIFO 54 KB to under 2 KB; the palette matches CPU skinning to
   0.00024 (positions) on both bodies; 5 minutes on the bench Wii. Also
   cross-fades between animations (`mii_pose.from_*`, `mii_fade_weight`),
   which the avatar uses into and out of its wave.
   - Keep the MDL0 objects' display lists and their position and normal
     arrays.
   - Each frame, build the bone and weighted matrices; GX loads them
     through the lists' own indexed matrix loads, from
     `GX_SetArray(GX_POSMTXARRAY/GX_NRMMTXARRAY)`.
   - Host test: posed by the palette, every vertex matches CPU skinning
     within 0.01.
   1b. **Crowds.** Done (HBC 1.11.6 to 1.11.8; docs/history/1.11.md has the numbers):
   - Memory: the GPU's copies only, textures RGB5A3 and shapes packed s16
     as RFL keeps them, only the expressions asked for
     (`mii_model_opts`), parts shared through a `mii_cache`. A Mii went
     from 1.36 MB to 12-67 KB; the bench Wii held 5,855.
   - CPU: one pose a draw (it was two), poses shared by Miis at the same
     frame (the body's memo), `mii_pose.reuse` for Miis far off.
   - Levels of detail made on the Wii from the user's own body
     (`mii_body_make_lods`), and faces by distance
     (`mii_model_set_mask_size`).
   - Coarser heads (`mii_model_opts.lods`) and faces drawn by the GPU as
     RFL's `RFLiMakeTexture` does (`mii_model_opts.gpu_faces`,
     `mii_model_make_faces`): HBC 1.11.9. 200 walking Miis hold 60 fps;
     the CPU's posing is now the limit.
   - Levels by likeness (half a pixel where drawn), a fourth level, strips,
     paired-single posing, head display lists: HBC 1.11.10; a far Mii costs
     the CPU about 16 us.
   - The SDK's audit, `mii_pixels_tall`: HBC 1.12.0. With levels chosen by
     a Mii's real height on screen, 200 walking Miis at 60 fps, 400 at 38.
   - Switch points chosen by eye on the bench Wii (`mii_app parade`: 90,
     39, 30.5 and 25 pixels), the hair at half the tolerance: HBC 1.12.1.
   1c. **The Mii Channel's look and effects.** Done (HBC 1.12.2 to 1.12.5):
   - Animations that loop or play once (`mii_anim_frame`, 1.3.0); the
     body's own shading, its shadow and faces for the animations (1.4.0);
     the particle effects (`miifx.c`, 1.4.0).
   - The bones by libogc's C matrix product (1.4.1): its paired-single one
     reads a word at `r13` with the stock linker scripts (libogc issue
     devkitPro/libogc#281), which drew HBC's avatar as a sliver.
   - `mii_fx_place_in`, `mii_fx_state.replaced`, and `pose.reuse` for
     placing effects; Z writes on at the app's copy, or the Miis leave the
     last frame's depth behind (1.5.0).
   - `mii_app party`: each Mii doing something different, with effects.
     150 hold 60 fps and 300 hold 30 on the bench Wii; posing (about 70 us
     a Mii) is the limit.
2. **API:** `mii_draw_opa`, `mii_draw_xlu`, `mii_draw_setup`,
   `mii_draw_done`, `mii_draw_in_rect` with the two modes; `mii_view`'s
   depth needs.
3. **Icons** rebuilt as `RFLMakeIcon` does.
4. **Proof every time:**
   - Bench grabs of the face compared automatically with a clean icon
     render. That check would have caught the 1.11.0 face.
   - FIFO bytes and CPU time per Mii per frame, recorded.
   - Both render modes run for 5 minutes on the bench Wii.
5. **HBC moved onto it**, with a setting for the avatar's render mode.
   Docs; a new major `MIIDRAW_VERSION` (the plan said 2.0.0, which the
   2026-12-08 clean-up has since taken).
6. **WiiStation** integrates against the new API.

## Not changing

- The face models stay the user's own (Save Wii Menu art).
- `mii_res_*`, `mii_db_*`, `mii_remote_*` and the `mii` struct stay as
  they are.
