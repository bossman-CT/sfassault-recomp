# The second pass

`src/second_pass.h`, `src/second_pass.cpp`. A way to draw objects the game leaves out without
changing the game's timing, so a recording replays the same with the feature on or off. Draw
distance (#76, `src/draw_distance.cpp`) is its first user; the widescreen side culling (#94) is
meant to be the second.

## Why a second pass

The game's timing follows the guest's CPU time on the virtual clock: every backward branch adds
to the count (`IRQ_CHECK`), and interrupts are polled from it. Drawing more in the game's own
pass is more branches, so in heavy scenes a frame ends past its retrace and the run parts from
the console (and from its recordings).

gcn-recomp's uncounted regions (`clock_uncounted_begin()` / `clock_uncounted_end()`, its
`docs/diagnostics.md`) take extra work off the clock. Wrapping each extra object or joint in a
region inside the game's own pass is not enough, though: the count stays right but the extra
drawing leaves state the game reads later (flags in the object, the model's records, GX library
state, allocators, where the display-list buffer is, the sort lists), and the next frames run
differently. That was tried for #76 and failed.

So the game's own pass runs exactly as on the console, and the extra objects are drawn in a
second pass after it, off the clock, under a write journal that puts back everything except the
draws themselves.

## How it works

1. **Marking.** In the game's own pass, while an object's draw callback runs under the game's
   callback list (`fn_8003CA20`, hooked at 8003CA20, 8003CA64 and 8003CB3C), the feature calls
   `second_pass::mark()` for an object it wants drawn more of. It must not change anything the
   game sees; draw distance decides by running the game's pure share function on a copy of the
   CPU (`sfassault_share_enter`).
2. **The pass.** When `fn_8003CA20` is done, the marked objects' callbacks run again (the
   callback at the object's +44, as the game calls it), in an uncounted region under a write
   journal (gcn-recomp's `mem_journal_begin` / `mem_journal_end_undone`). The journal keeps
   the display-list buffer's free room the pass drew into, its write state, the queue table, the
   queues' heads and the link word of each queue's last node (the pass's nodes hang from it, and
   the game's own nodes added later hang from the pass's); it puts every other write back. While
   the pass runs, `second_pass::running()` is true, and the feature's hooks make the callbacks
   draw only what the game's own pass didn't.
3. **The sort lists.** Most models add an entry to one of two sort lists (0x802FBA80,
   0x802FBAC0), which `fn_80176C74` sorts and links into the queues; the game resets the lists
   (`fn_80176690`) and flushes them many times a frame, between its layers. The callbacks the
   pass runs do the same, but what a flush links in the pass would be half put back by the
   journal (the queues' tails kept, the packets' links not), and the game's next packet would cut
   its queue's chain short. So in the pass the flush links nothing (hooked on entry at 80176C74)
   and a reset (80176690) first keeps the entries: the pass's entries are all kept aside, and
   when the game's own `fn_80176C74` next returns (80176D4C) they are linked by running it again
   on them alone, uncounted, under a journal that keeps only the links.
4. **The walk.** `fn_801751BC` walks the queues at the end of the frame, one back-edge per node.
   Nodes from the pass (the span of the buffer's top it used, per half) run in an uncounted
   region, with the pass's undone writes (lists and vertex data kept with the model) swapped in
   and then out again, and the gather pipe padded so later sync commands land on the same 32-byte
   lines (patches at 80175238, 8017524C, 80175250, 80175260). When the game starts a half afresh
   (`fn_801752CC`, 80175304) its spans and kept writes are dropped.

Extra drawing stops once the frame's half of the display-list buffer has less than half its room
free (`second_pass::room_for_more()`, checked at the feature's reads and before each callback),
so it doesn't take room the game's own drawing needs; the game's heaviest frames use under 40%
of a half. A single callback can still draw far more than that (a model that reads the distance
once and then draws everything within it: one in the final mission wrote 2.1 MB at Unlimited,
past the half's end). So after each callback the pass checks the room again, and if less than
40% is left, or the lists ran into the nodes, the whole pass is undone: the write state, the
queue table, the queues and their last links are put back as they were before it, its entries
and its writes are dropped, and that object is left out of later passes. The frame then draws
only the game's own.

## Adding a second user

A feature uses these calls:

- `second_pass::mark(feature)`: from a hook inside an object's draw callback in the game's own
  pass, draw this object again in the second pass, for that feature (a bit of
  `second_pass::Feature`: `kDrawDistance`, `kWideCull`). Marking twice draws once, for every
  feature that marked it; outside a callback it does nothing. Its decision must not write guest
  state.
- `second_pass::marks()`: in the second pass, the features that marked the object being drawn,
  so a feature's hook can tell an object only it asked for from one another feature asked for.
- `second_pass::running()`: the second pass is drawing. The feature's hooks answer for the parts
  the game's own pass left out (draw them) and for the parts it already drew (leave them out:
  they would be drawn twice).
- `second_pass::current_object()`: the object whose callback is running, in either pass.
- `second_pass::room_for_more()`: whether more may be drawn this frame.

Widescreen culling (#94, `src/wide_cull.cpp`) is the second user. Its hook sits where each
joint's sphere test meets its verdict. In the game's own pass it marks the object when a joint
fails only the 4:3 side planes and lies within the wide frame. In the second pass it draws
exactly those joints for an object only it marked, and the whole object, to the wide frame's
edges, for one draw distance marked (`marks()`), since the game drew that one not at all or
faded.

## Checking it

- `SFASSAULT_SECOND_PASS_LOG=1` prints, every 600 frames, the least free room in the buffer and
  how much the pass did (objects, entries linked, back-edges uncounted, pages put back, bytes
  redone), the frames in which the guard held back extra drawing and the passes undone.
- `SFASSAULT_DRAW_TRACE=<from>:<to>:<file>` writes a line per frame end (F), callback list
  entry and exit (E, X), queue walk (W, with the back-edge count) and second-pass callback (P)
  over those frames, then exits. With the P lines filtered out, two runs at different settings
  must give the same file: the first line that differs is where timing parted.
- `GCN_STATE_HASH=600:<file>` on a replay at two settings: the pad polls and virtual time must
  match at every line.
- `SFASSAULT_PIPE_LOG=<file>` writes, at every frame's end, the back-edge count and how full the
  gather pipe's line is. Two runs at different settings must give the same file; the first line
  that differs is the frame to trace. The trace's lines carry the same count and fill, and it
  also has a line per queue node walked (N: address, half, whether the pass added it), per queue
  end (Q), per flush (C) and per pass (G: the pipe before and after; T: the buffer's top before
  and after).
