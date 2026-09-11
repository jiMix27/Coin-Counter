# Mechanical Coin Sorter Notes

This project relies on a mechanical pre-sort stage to route each coin to the correct
electrical lane *before* any sensor sees it — the electronics in this doc set has no
way to distinguish coins by size/weight on its own except via the sensor that is
physically dedicated to that lane. Getting this mechanical stage right is as important
to overall accuracy as any firmware tuning.

## Requirement

5 physical outlets, each feeding one sensor lane:

| Lane | Coin | Approx. Diameter* |
|------|------|--------------------|
| 1 | New ₱1 | ~19–20 mm |
| 2 | Old ₱1 | ~24 mm |
| 3 | New ₱5 | ~23–24 mm |
| 4 | Old ₱5 | ~25 mm |
| 5 | ₱10 (Old+New) | ~26–27 mm |

*Verify against physical samples of your actual coin stock with calipers before cutting
any chute — BSP coin dimensions have changed across series, and the numbers above are
indicative only, not a substitute for measuring your own coins.

## Design Approach

A **graduated-slot sorter** (the classic mechanical coin-sorter approach) works well
here:

1. Coins enter a single inlet and travel along a slightly tilted rail/track.
2. The track has a sequence of slots or edge-drop steps, narrowest/shortest-drop first,
   ordered by increasing diameter.
3. Each coin falls through the first slot/step whose width matches its diameter
   (smaller coins drop earlier; larger coins ride further along before falling), each
   slot funneling into one of the 5 sensor lanes below.

## Key Risk: Overlapping Diameters

New ₱5 (~23–24 mm) and Old ₱1 (~24 mm) are close enough that a size-only sorter may
occasionally misroute between these two lanes. Mitigations, in order of preference:

1. **Mechanical:** tune slot width empirically with real coin samples — a 0.3–0.5 mm
   slot width difference is often enough if the sorter is well-machined; test with at
   least 50 coins of each denomination and measure the misroute rate before finalizing.
2. **Thickness-based secondary sort:** if diameter alone isn't reliable, add a
   thickness-gated step (most simple DIY sorters are diameter-only; thickness sorting
   needs a different mechanical stage and adds complexity — only pursue if step 1's
   empirical misroute rate is unacceptable).
3. **Accept the error rate**, document it, and rely on the accuracy test in
   [09-calibration-testing.md](09-calibration-testing.md#5-accuracy-test-validates-nfr-1)
   to quantify it — a small, known misroute rate between two ₱5-valued channels
   (New ₱5 vs Old ₱5 sharing the same PHP value) doesn't affect the **total**, only the
   per-variant breakdown, which may be an acceptable tradeoff depending on why you need
   the old/new split at all.

Note that a misroute between ₱1 and ₱5 lanes *does* affect the total (different
values), so diameter separation between "New ₱5" and "Old ₱1" specifically is the
highest-priority mechanical tolerance to get right.

## Fabrication Notes

- 3D-printed sorters work but are prone to warping/tolerance drift with PLA in humid
  environments; if misroute rates drift over time/weather, consider a PETG reprint or
  a laser-cut acrylic/plywood version for dimensional stability.
- Keep all lane exits gravity-fed directly in front of each HW-201's beam gap (a few mm
  clearance) — too much clearance lets a coin tumble/bounce through the beam,
  increasing the risk of the double-count / mechanical-bounce issue flagged in
  [09-calibration-testing.md](09-calibration-testing.md#3-hw-201-beam-break-timing).
- The ₱10 lane feeds into the coin acceptor's own coin-shaped intake slot (most
  acceptors have their own internal accept/reject mechanism) — the mechanical sorter
  only needs to route ₱10-sized coins toward that intake, not replicate the
  acceptor's internal validation.
