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
   journal (gcn-recomp's `mem_journal_begin` / `mem_journal_end_undone`) that puts back every
   write to the game's memory. The pass draws into a room of its own, in gcn-recomp's host
   block past the console's RAM (`mem_host_block`): a region per half of the display-list
   buffer, whose next list and lowest node go in the game's write state and queue table while
   the pass runs. So the game's own lists and nodes after it go where they go on the console.
   Its GX commands are diverted (`gp_divert_begin`): they go to the GPU without passing through
   the FIFO in the game's memory, whose bytes and write pointer stay as the game left them.
   While the pass runs, `second_pass::running()` is true, and the feature's hooks make the
   callbacks draw only what the game's own pass didn't.
3. **The queues.** The nodes the pass hangs in the game's four queues lie in its room, but the
   links to them would lie in the game's memory (the link word of a queue's last node, a
   queue's head). So after each object's callback, the nodes it added to each queue are kept
   as a segment (from the first to the last, and the node they hang from: its anchor), and
   at the pass's end the journal puts the queues back. The anchor is where that queue ended
   when the game's own pass had run the same callback (noted at 8003CA64 for each marked
   object), or its head if it was empty then: the walk comes to the object's nodes where it
   would have come to the game's. When the walk of the queues begins (8017522C), every
   segment is spliced in at its anchor, before whatever the game has hung from the anchor
   since; when the walk is done (80175260), the links are put back. Segments with the same
   anchor are one run, in the order they were made.
4. **The sort lists.** Most models add an entry (a sort key and a packet of queue nodes) to
   one of two sort lists (0x802FBA80, 0x802FBAC0). `fn_80176C74` sorts list 0 by key, smallest
   first, and list 1, largest first, and appends their packets in that order to queue 1. The
   game resets the lists (`fn_80176690`) and flushes them many times a frame, between its
   layers. In the pass the flush links nothing (hooked on entry at 80176C74) and a reset
   (80176690) first keeps the entries: the pass's entries are all kept aside, each with the
   game's flush that would have linked it (the next one after its object's callback in the
   game's own pass). When the game's own `fn_80176C74` next returns (80176D4C), they are
   sorted by the game's own two sorts (`fn_80176D58`, `fn_80176E98`), uncounted, and the pass links
   them itself. A sort writes only its list and its stack. The list lies in the host block, and the
   stack in the gap after the half's region, so this needs no journal (issue #195). Their packets lie
   in the pass's room. Each packet then hangs where the game would have sorted it in its own
   flush: after the last of that flush's packets of the same list it does not come before
   (the game's flushes are recorded at 80176C74 and 80176D4C: where queue 1 ended before and
   after, and the lists as sorted). The links become segments, as above. The pass and the second flush use lists of their own, in host memory after
   the pass's room, with 8,192 entries each. The game's have 2,048, and a model that finds its
   list full is not drawn. The Corneria city at 8x has more than that (issue #195).
5. **The walk.** `fn_801751BC` walks the queues at the end of the frame, one back-edge per node.
   Nodes in the pass's room run in an uncounted region, with the pass's undone writes that they
   read swapped in and then out again ("The walk's swaps", below), and their GX commands diverted
   (patches at 80175238, 8017524C, 80175250, 80175260). When the game starts a half afresh
   (`fn_801752CC`, 80175304), its segments, kept writes and room are dropped.

Why the place matters (issue #175). In mission 4 (Fichina) one flush links the far scenery
and, after it, hundreds of haze billboards near the camera: grey-blue, nearly transparent, and
they write no depth. So the game's far scenery is hazed grey. The game's fog (GX fog, colour
0x00070F, nearly black) is not what makes the haze; it only darkens far models. The pass's
packets used to be linked where queue 1 ended at the next flush, after the haze, and its own
nodes where the queues ended after the callback list. So the scenery the pass added was drawn
over the haze: dark, hard-edged cliffs, towers and the base, and black sky where the game shows
only grey, coming and going as the camera turned. Its fog was the game's: the pass sets the
same GX fog as the game's own pass (type 4, start 53.9, end 161.6 at frame 127603), and the
GPU drew 216 of the 217 added draws with it. Hung where the game would have put them, the
added models are drawn before the haze, and the haze covers them as it covers the game's own.

So nothing the pass leaves is in the game's memory at a frame's end: a replay with the extra
drawing has the same guest state as one without it (#115). Before, the game's lists and nodes
after the pass's moved, and its GX commands moved every later command in the FIFO (0x8039B760,
256 KB), so `GCN_STATE_HASH` differed between 4:3 and 16:9 from the first frame the pass drew,
though the pad polls and virtual time stayed the same.

If the GPU hasn't read the FIFO up to the game's commands when the pass begins, the divert is
refused: the commands then go into the FIFO as before, and the pipe is padded so the game's
own commands after them are still handed over at the same instructions. The log counts how
often (below).

A region is 2.93 MB, with a 0.5 MB gap after it: the two regions, their gaps and the pass's sort
lists fill the 7 MB host block. Extra drawing stops once the pass's region has less than 0.5 MB free
(`second_pass::room_for_more()`, checked at the feature's reads and before each callback; in the
game's own pass it reads the game's half, for the log only). A single callback can still draw
far more than that (a model that reads the distance once and then draws everything within it:
one in the final mission wrote 2.1 MB at Unlimited). So after each callback the pass checks the
room again, and if less than 0.375 MB is left, or the lists ran into the nodes, the whole pass is
undone: its journal puts everything back, its entries, segments and writes are dropped, its
region's room is left as it was before it, and that object is left out of later passes. The
frame then draws only the game's own.

The region used to be the size of the game's half (1.5 MB), with the same margins as shares of
it (half free to go on, 40% to undo), so the pass could use only about 0.75 MB a frame. In
Corneria at 8x that was not enough (issue #190): over frames 0-91,200 of the user's recording
`20261218-210948` (missions 7 and 8, unpaced) the guard held back extra drawing in 45,225
frames and undid 2 passes. A held-back frame skips every object after the point where the room
ran short, and which objects those are changes from frame to frame, so whole far buildings and
smoke columns dropped out and came back. With 2.75 MB the same replay holds back 1,350 frames
and undoes none; the pass uses up to 2.1 MB in the heaviest frames of mission 8.

Where the whole city of mission 7 is in view at 8x, 2 MB a frame was still short (issue #195): the
guard held back 446 frames in a row, and the smoke columns, which the callback list draws last,
were missing. So the region grew to 2.93 MB and the part kept free fell from 0.75 to 0.5 MB.

Checked over recording `20261218-210948`, frames 0-575,000 (missions 7 to 10), unpaced at a fixed 8x
with Adaptive off: no pass is undone. The least room left after a callback, of 3,076,096 bytes:

| Missions | Least left | Most in one callback | Frames held back by the guard |
|---|---|---|---|
| 7 and 8 | 496,756 | 1,305,552 | 442 |
| 9 | 1,903,788 | 416,988 | 0 |
| 10 (the final one) | 2,604,784 | 183,180 | 0 |

One callback now has 1 MB past the guard to run into, 1.25 MB before. The largest one takes more than
that, but it is the scenery's (`fn_80072658`), which asks for the room at each model and so stops at the
guard. The next largest callback in those frames takes 64 KB (`fn_800D6B24`).

The game must not read the room either. On the console there is nothing at those addresses, and a
read gives 0. The game does read there by mistake, at one load in the final mission: that load gives
0 past RAM (`src/effect_index.cpp`, issue #259, docs/dev/final-mission-crash.md).

## The walk's swaps

The pass also writes outside its room: display lists kept with a model, vertices, matrices, the GX
library's record of its state, its stack. The journal puts all of that back, and keeps what the
pass wrote for the walk. A node only calls a display list (`fn_8015BBF0`, GXCallDisplayList). That
reads the GX library's record, writes 9 bytes to the pipe, and the runtime copies the list when it
gets them. So each stretch of the pass's nodes swaps in the record, and each node the part of its
list that lies outside the room. If the record says that state is still to be written, all of the
pass's writes are swapped in, as the library's code then reads more. The writes are laid out as
64-byte lines with a mask, so a swap is a masked copy of a few lines (issue #195).

Before, each stretch swapped in all of them, run by run. In the Corneria city at 8x the walk
switches between the game's nodes and the pass's 80 to 100 times a frame, and the writes are up to
110 KB in short runs: up to 4.5 ms a frame. The log (`SFASSAULT_SECOND_PASS_LOG=1`) counts the
stretches that swapped in everything: 0 so far.

The second flush looks each packet of the sorted lists up in an index of the pass's entries, no
longer in a search through all of them (about 2,300 a frame in the city).

## The token at the end of the frame

The game sends one draw-sync token a frame, at the end of the walk, and its callback
(`fn_80175920`) reads it. The runtime made the guest wait there until its front end had decoded the
whole frame. The callback only reads the clock for the GPU's time and starts the depth reads of the
lens flares, which wait on their own. The game reuses nothing because of the token: it waits for a
draw-done (`fn_80157F44`, from `fn_801759C0`) before the next frame's walk. So `src/draw_sync.cpp`
turns that wait off (`gx::set_draw_sync_wait`, gcn-recomp `docs/graphics.md`). The value read is the
same at the same instruction, so replays stay exact. The second pass writes the game's memory, so
it waits for the token's place itself before its journal starts (`gx::wait_draw_sync`).
`GCN_GX_TOKEN_WAIT=1` brings the wait back.

The renderer now reads a frame's lists, matrices and vertices while the game runs its next
frame. So nothing may write over the pass's room in that time. The versus bots' rays did: they
kept their data in the host block too, and `mem_host_block` gives the same block to every
caller. The first two matrices of the room were then the rays' data, in every second frame.
With the wait nobody saw it, as the frame was read by then. Other code that needs host memory
now takes `second_pass::host_page()`, which lies after the room.

The check for this is a test build in which the front end works only while the guest waits for
it, so it reads each frame as late as it can. Its frames must be the same as with the wait.
That build is not in the repository: normal runs, where the front end is nearly always in time,
do not show such a fault.

## Hidden views

In versus the game draws a view for each player, one after the other in a frame, and
`fn_8003CA20` runs once for each view: so does the pass. While the port shows only player 1's
view (`src/cpu_screens.cpp`, issue #188), the renderer leaves the other views' draws out, the
pass's too. So nothing is marked in a view that is not shown (`cpu_screens::view_hidden()`,
checked by `second_pass::mark()`, the draw-distance share and the widescreen test), and the
pass runs once a frame, for the view that is shown (issue #204). The game's own pass is the
same as before.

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

## What it costs

Measured on mission 2 on foot at the 120 setting, draw distance 2 (issue #142), with the
Windows profiler (`GCN_PROFILE`, gcn-recomp `docs/diagnostics.md`) on an unpaced replay:

- The guest thread sets the pace. It is busy about 90% of the time; the renderer and the GL
  driver are mostly idle, and the internal scale makes no difference.
- The second pass is about a third of the guest thread's time. Almost all of it is the
  game's own model drawing code, run again for about 55 objects a frame. Callbacks that
  draw nothing are 2.5% of the pass.
- Each journal costs about 0.2 ms to make RAM read-only and writable again, and the pass
  opened two a frame then (the pass and the second flush). The second flush has none now: it took
  0.26 ms a frame in a versus match, and takes 0.03 to 0.05 ms (issue #195).
- A journal saves the pages that its last few wrote before it starts, as a write fault costs much more
  than a copy. The bots' rays have a record of their own for that (`mem_journal_begin`'s `user`). With
  one record for all, three bots pushed the pass's pages out of it in every frame.
- The game's PE token interrupt reads the token once a frame. At that moment the front end
  is about 450 KB behind, and the guest waited about 0.6 ms for it (no longer: "The token at the
  end of the frame", above).
- Draw distance Original takes about 30% off the host time of a heavy stretch.

A 4-player versus round on Corneria with three bots and only player 1's view shown (issue
#204, the user's recording `20261220-003536`, frames 20,400-22,300, unpaced, 8x): the pass cost
6.5-7.5 ms a guest frame when it ran for all four views, and 1.7-2.0 ms when it runs for the
shown view only. The guest frame took 18.4-20.8 ms, then 11.0 ms.

The Corneria city on foot at 8x (issue #195, recording `20261218-150808`): the pass draws about
60 objects a frame, 10-15 ms of host time on the guest thread, almost all of it in the generic
model callback (`fn_80072658`). The cost is very uneven: one object (0x80D42640, many buildings
in one) takes 3.3 ms, the ten heaviest take three quarters of it, and about 80 objects each cost
less than 0.1 ms. So adaptive draw distance measures the pass object by object: after each
callback the pass reports the object, its host time and the display-list room it took
(`draw_distance::drawn_in_pass`), and Adaptive chooses with the costs what fits in the frame
(`docs/dev/draw-distance.md`). In an object of the scenery it chooses each model, when the callback
asks for the model's share in the pass. Another object that is held back is drawn as at Original, so
the game's own pass does not mark it, and the second pass does not draw it again (except in the
strips widescreen adds, as at Original). `SFASSAULT_PASS_TIMES=1` also gives the time of the share
functions (`share`), of the callbacks' walk past models held back (`held`) and of the wait for the
front end before the pass (`wait`).

Mission 3 in the Arwing at 8x (issue #165), paced, with `SFASSAULT_PASS_TIMES=1`: the pass costs
0.5-0.9 ms of host time a frame (journal begin about 0.18 ms, journal end 0.17 ms, the callbacks
0.2-0.6 ms, the second flush 0.27 ms, the shadow evaluations about 0.05 ms for 400-700 calls),
and 1.6 ms in the pause menu, where 48 objects are marked. That was not what made the flight
slow: see `docs/dev/draw-distance.md`, "Mission 3".

### The recompiled code itself (issue #221)

A profile (`GCN_PROFILE`) of the Corneria city on foot at 8x (recording `20261218-150808`, from
guest frame 14,400) shows where the time below the model callback goes:

- The callback `fn_80072658` is 50-59% of the guest thread, both passes together.
- 88% of that is recompiled code, and it is flat: `fn_8015CE60` has 9%, `fn_801626CC`,
  `fn_80068C7C` and `fn_8013B2EC` have about 5% each, and more than 50 functions share the rest.
  A faster version of one function does not help much.
- By kind of work: 23% moves guest registers to and from the CPU struct, 19% is compares,
  branches and address checks, 12% is byte swaps, and only 5% is float arithmetic.

So the change is in the recompiler, for all functions (gcn-recomp `docs/diagnostics.md`, "Guest
registers in locals" and "Guest loads and stores"). `GUEST_REGISTERS_LOCAL` in `CMakeLists.txt`
turns the largest part on. Paced replay at 4K, 8x, Adaptive off, guest frames 14,500-21,000, in
a quiet window, three runs of each build in turn (Ryzen 7 9800X3D):

| | Before | After |
|---|---|---|
| Presented frames a second | 67.4, 67.5, 67.0 | 79.1, 78.7, 79.0 |
| Frame time, median | 14.7-14.8 ms | 11.7-11.9 ms |
| Frame time, p99 | 27.7-28.2 ms | 23.0-23.5 ms |
| Second pass, a guest frame | 6.15-6.16 ms | 4.45-4.57 ms |
| Guest thread CPU, a guest frame | 11.8-11.9 ms | 9.3-9.5 ms |

The results are bit-exact: the state hashes (`GCN_STATE_HASH`) of the whole recording are equal.
A register that a patch or a hook reads or writes is still in the CPU struct at that point, so
`recomp/patches.txt` and the code in `src/` need no change.

## Checking it

- `SFASSAULT_SECOND_PASS_LOG=1` prints, every 600 frames, the least free room in the buffer and
  how much the pass did (objects, entries linked, back-edges uncounted, pages put back, bytes
  redone), the frames in which the guard held back extra drawing, the passes undone, the
  segments kept, the splices that found their link changed (0 so far), how often the pipe was
  diverted and the divert refused (0 so far), the most sort-list entries of one frame, the least
  room of the pass's region left after a callback, and the most room that one callback took.
- `SFASSAULT_PASS_TIMES=1` prints, every 120 guest frames, the host time per frame between
  frames and in the pass's parts: the whole pass, making the journal and ending it, the
  callbacks, the second flush, the queue walk and the shadow evaluations of the share
  functions, each with how many times a frame it ran. Then `bots` (the versus bots' map and
  paths, `src/bot_nav.cpp`), and `hidden views` and `shown view` (the game's own callback lists for the
  views that the screen does not show, and for the others).
- `SFASSAULT_DRAW_TRACE=<from>:<to>:<file>` writes a line per frame end (F), callback list
  entry and exit (E, X), queue walk (W, with the back-edge count) and second-pass callback (P)
  over those frames, then exits. Each callback also gets its host time and display-list bytes:
  a G line in the game's own pass, a Q line in the second pass (object, callback, ns, bytes).
  With the P, Q and G lines filtered out, two runs at different settings must give the same
  file: the first line that differs is where timing parted.
- `GCN_STATE_HASH=600:<file>` on a replay at two settings: every line must match, the memory
  hashes too (`gcn-recomp/tools/state_hash_diff.py` compares two logs).
- `SFASSAULT_PIPE_LOG=<file>` writes, at every frame's end, the back-edge count and how full the
  gather pipe's line is. Two runs at different settings must give the same file; the first line
  that differs is the frame to trace. The trace's lines carry the same count and fill, and it
  also has a line per queue node walked (N: address, half, whether the pass added it), per queue
  end (Q), per flush (C) and per pass (G: the pipe before and after; T: the buffer's top before
  and after).
