---
name: canary-promo
description: Update, re-render or extend the Canary promo video (tools/promo/). Use when asked to tweak the promo/demo video, change what it shows (add a page, feature, gesture, custom page, camera), change zooms/captions/timing, re-render it after a firmware UI change, swap in real camera footage or hardware captures, or export a different size. The video is generated from the real firmware page code via a scenario script plus a storyboard, not screen-recorded.
---

# Canary promo video

Read `tools/promo/README.md` first: it has the scenario language, storyboard reference and rules. This is the short operating guide.

## Two files make the video

- `tools/promo/scenarios/promo.txt`: what the board does (robot data, swipes, taps, alerts, CAN). Times in ms. `mark <name>` lines are anchors.
- `tools/promo/storyboard.yaml`: camera keys, callouts, captions, cards. Times in seconds, or `mark+offset`.

## Commands (repo root)

```
python tools/promo/promo.py build --preset draft   # 720p30, ~2 min: iterate with this
python tools/promo/promo.py build                  # 1080p60 -> dist/promo/canary-promo.mp4 (~8 min; run in background)
python tools/promo/promo.py still 12.5 --preset draft   # one composed frame -> build/promo/still.png (view it with Read)
python tools/promo/promo.py peek 5600 7300 --preset draft # raw panel frames, to read coordinates for regions/taps
```

## Workflow for a change

1. Edit the scenario (what happens) and/or storyboard (how it is filmed).
2. `still` the moments you touched and **look at them** (Read the png) before a full build. Check captions do not collide with zoomed UI, and that no two camera keys overlap (compose.py warns).
3. Full draft build, spot-check frames with `ffmpeg -ss T -i dist/promo/canary-promo-draft.mp4 -frames:v 1 x.png`, then the final build.
4. If the firmware UI changed, just re-run: `promo.py` rebuilds `promo_render` and re-renders frames.

## Where the rest is

The portrait (orientation) scene, `gap` pacing, the promo-only smooth lines, `drag` and `autopath` are in
`tools/promo/README.md` ("Scenario language", "The orientation scene"). Two rules worth repeating: the scenario needs
a `page <Key>` line just before the portrait scene, and the portrait render replays on a separate cache
(`promo.py frames --force` rebuilds both). The video looks smoother than the real Board (promo-only antialiased lines); say so if asked.
Do not put API routes (for example `/Canary/...`) on screen; captions describe the behavior instead.

## Gotchas

- Taps go to real widgets at panel coordinates: find them with `peek` (tiles are 2x; halve what you read). A picker row moves if the option list changes.
- Custom pages: add the `custompages` line *after* the lines that create their topics (widget kinds are inferred from the topics' types). Max 9 widgets per page; spans per `docs/custom-pages.md` ("Choose sizes"); a `pose2d` is cramped, use numbers.
- Camera footage is synthetic unless `footage:` points at a recording. Say so if asked whether the video shows real camera output. Systemcore/radio/CAN values are scripted unless captured with `tools/promo/capture.py` (which has not been run against live hardware).
- The `dist/` and `build/` outputs are git-ignored; commit scenario, storyboard, pages, and tool changes only.
- Render and compose are CPU heavy; the final build takes minutes: start it in the background.
