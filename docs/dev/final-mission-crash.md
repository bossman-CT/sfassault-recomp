# The crash in the final mission's Arwing tunnel (#89)

## What happened

During play, in the final mission's Arwing tunnel, the game closed itself. The replay of
that recording (74 minutes, the fault at submitted frame 285247) stops with
`FAULT: guest memory access at (addr & 0x3FFFFFFF) = 01D59A60`.

## The cause: the game's own read past the end of RAM

The fault is a 16-bit load by the game itself, on its main thread, not something the
renderer does:

- `fn_800D335C` (0x800D3400) reads a u16 from a table at 0x802D3FE0, indexed by its
  fourth argument (r6).
- Its caller, `fn_818E769C` in module m9 (the call at 0x818E79BC), passes r31 as that
  argument. It sets r31 (to 0x252 or 0x253) only when a byte at +622 in its object is 0
  or 1. For any other value r31 is still whatever the function's caller left in it. Here
  that is 0x80D42D40, a heap pointer, so the index runs 0x01A85A80 bytes past the
  table, to physical 0x01D59A60, 5.3 MB past the end of the 24 MB of RAM.

On a GameCube that read is of unmapped physical memory and returns nothing (Dolphin
gives zeros), so the game reads a junk index and carries on unnoticed. The runtime
committed only RAM and a 1 MB guard of zeros past it, so the read was a host fault.

## Not internal scale

The issue noted the crash at internal scale 5 and not at `--scale=1`. With the same
recording, settings and build (main at 46b5665, EFB peeks off as in the build that
crashed), **both scales fault at the same frame and address, with the same registers**,
and their guest-state hashes (`GCN_STATE_HASH=30`) match at every checkpoint through frame
285240. Internal scale does not change the game's state; the scale-1 replay in the issue
must have differed in something else.

What scale does change, with the EFB depth peeks of the lens flare (#87), is the depth a
peek reads, by a little: a few frames' lens-flare display lists (material colour alpha, in
the RAM block at 0x80600000) differ between scales and are written over the next frame.
That leaves no lasting difference in the state.

## The fix (gcn-recomp)

A read of the physical window above RAM's guard, below the page-table window
(0x02000000), maps that page read-only as zeros and runs again, logged once as
`[mem] read of physical ..., past the end of RAM (lr ...)`. That is what the hardware and
Dolphin give, and it is the same in every run, so replays and state hashes still match.
A write there is still a fault. See gcn-recomp's `docs/diagnostics.md`, "Panics and faults".

## How it was checked

The #89 recording, replayed hidden with `--fast` at the player's settings (16:9, 120 fps),
`GCN_STATE_HASH=30`:

- Before the fix (46b5665), scale 5 and `--scale=1` both fault at frame 285247.
- With it, scales 1, 3, 5 (the player's, 2.6875 after Match window) and 8 all play the
  recording to its end, frame 285248, each logging the read once. Their hashes match at the
  last checkpoints (285180, 285210, 285240). Scale 3 matches at every one; 5 and 8 differ
  only at 4 and 6 single checkpoints of lens-flare display lists, which match again 30 frames on.
- `tools/regress.ps1 -Every 600` against a baseline from the previous pin (430be58): fortuna and
  title-short SAME.
- Two later live crashes at the same moment, one at internal scale 5 (11 minutes from the
  mission's save, 46570 frames) and one after lowering it to 1 (2 minutes, 11854 frames), are
  the same read: lr 818E79C0, physical 0x01D56860. On the fixed build each replays to its end
  at scale 1 and at scale 5, with frame dumping (`--dump-every=60`) on one of the two, and
  their state hashes match at every checkpoint. Neither scale nor dumping changes the state.

## The same read, with something there (#259)

At draw distance 8x, a replay of recording `20261218-210948` (missions 7 to 10 in one session)
stopped in the final mission, at guest frame 431,252, with
`FATAL: MMU: access to 1E005000 with no page table`. v0.3.0 stopped there too, with the same
registers.

- It is the same load, 0x800D3400, from a second function with the same mistake: `fn_818ECBBC`
  in module m9 sets the index only while the byte at +622 in its object is 0 or 1. Otherwise it is
  the address of an object, here 0x80D47640, and the load is at physical 0x01D62C60, 5.4 MB past
  the end of RAM.
- The fix above gives zeros there only for a page the runtime has not mapped. Since #127 the second
  pass keeps its room at 0x01900000 (docs/dev/second-pass.md), so the load read the room. It held
  0xF010. The game took that as the effect's number, read a record far outside the effect table, and
  followed the pointer in it.
- The final mission itself fills less than 0.5 MB of a region, and the load lies 1.1 MB into the
  second one. So the value was probably left by an earlier, heavier mission of the same session.
  That also explains why a change in the room's size hides the crash: with the larger regions of
  #258 the same replay reads other bytes, and goes on.

The fix (`src/effect_index.cpp`, a patch at 0x800D3400): past the end of RAM this load gives 0, as on
the console, whatever the port keeps there. With it the replay logs that one read (0xF010 in memory,
0 used) and plays on. Its state hashes (`GCN_STATE_HASH=600`) are the same as those of the replays
without it, at every checkpoint they share.

Any other wild read of the game into the room would have the same problem. None is known.
