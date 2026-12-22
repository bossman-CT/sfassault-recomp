# The second pass on other threads

A study for issue #195: can the second pass (`docs/dev/second-pass.md`) run on other CPU
threads, so that draw distance 8x costs less time on the guest thread? This note holds the
design, the prototype and its results.

**Status, 2026-12-21: stopped.** With 3 workers the pass takes 2.1 ms less of the guest thread
(mean), and the limit to go on was 3 ms. Pictures are also not exact on one route ("Open
fault"). Both options are off by default, and the default build is as before.

## The problem

At 8x in Corneria (mission 7, recording `20261218-150808`, frames 14,400-21,000), the second
pass takes 12-15 ms of guest-thread time a frame. Almost all of it is in the marked objects'
callbacks: the game's own model code, run again for about 57 objects. The GPU is idle there
(2.4 ms a frame). Ten objects make 76% of the pass's display lists, and one object takes 3.3 ms.

The rules: 60 and 120 fps are real game updates, never interpolated. Input lag must not grow.
Original stays exact. The game's state must stay bit-identical for replays, regress and
netplay.

## 1. Can recompiled code run on a second host thread?

Not today. The generated code and the runtime keep the machine's state in process-wide
globals. A second thread that runs guest code at the same time as the guest thread breaks each
of these:

| State | Where | What blocks a second thread | What a worker would need |
|---|---|---|---|
| Memory base | `g_mem` (Windows), or the constant `GCN_MEM_BASE` (Android), in `HOST()` in `runtime/recomp.h` | Every load and store of every thread goes to the same guest RAM. A worker's writes are seen by the game, and the game's writes are seen by the worker. | Its own view of RAM at a different host address, so a base per thread or per CPU in the generated code (`c->mem` in place of `g_mem`). On Windows a load from `c` costs the same as the load of `g_mem`. A `thread_local` base costs a TLS lookup at every access. |
| Virtual clock | `g_vcount`, `g_vlimit` (volatile), `IRQ_CHECK()` at every back-edge | A worker's back-edges add to the game's count. That changes the guest's time and breaks replays. `clock_uncounted_begin()` does not help: the guest thread runs counted code at the same time. | A counter of its own that never polls (per CPU, or a second build of the code without `IRQ_CHECK`). |
| Interrupts | `irq_poll()` from `IRQ_CHECK()` | A worker could deliver the game's interrupts on the wrong thread. | Never poll (as above). |
| Write journal | `mem_journal_begin` / `mem_journal_end_undone` in `runtime/cpu.cpp` | One journal for the process. It makes all of RAM read-only and saves a page at the first write fault from any thread. It is not thread-safe. | None, if the worker writes only its own copy of RAM. It still needs the runs it wrote (the redo runs the walk swaps in): a diff of the pages it wrote against the snapshot. |
| Write-gather pipe and GX diversion | `g_gp_buf`, `g_gp_len` (inline in `gp_store32/16/8`), `g_divert`, `gp_divert_begin` in `runtime/gx/fifo.cpp` | A worker's pipe stores go into the game's line buffer, between the game's own bytes. | A pipe of its own. What it writes goes into a buffer, and the guest thread feeds the buffers to the CP in object order at the join. |
| FIFO and CP | `pi_fifo_wptr()`, `cp_feed`, the skim | Only reached through the pipe. | Covered by a pipe of its own. A worker must never flush into the FIFO. |
| Guest threads | `runtime/threads.cpp`: one baton, one guest thread runs at a time; `cpu_current()` is `thread_local` | A worker host thread has no `t_self`, so `cpu_current()` is null in HLE paths. | A registration as a worker, outside the baton. |
| Runtime services | `call_indirect` (binds module code on first call), `hle_mfspr` (time base), `hle_dcbz`, MMIO reads | Each reads or writes runtime globals. | An audit of each call the callbacks make. Most can stay as they are if the worker only reads them. |
| Game-side state | `s_pass2`, `s_object`, `s_marks` in `src/second_pass.cpp`; the hooks of `src/draw_distance.cpp` and `src/wide_cull.cpp`, which run inside the callbacks and read memory with `mem_r32` (the global base) | Shared statics, and reads of the wrong RAM. | `thread_local` state and accessors that use the worker's base. |

So the minimum in gcn-recomp is a guest memory base and a clock that belong to the CPU (or to a
second build of the generated code), and a pipe per worker. All of these are generic. They
belong in the gcn-recomp fork, behind an option that is off by default.

Two ways to get the same result without a change to the code generator, both worse:

- **A worker process.** The same exe in a worker mode, with its own globals and its own RAM.
  The guest thread sends the dirty pages of RAM, the module bases (`g_rel_base`) and the
  marked objects. It gets back the display lists, the segments, the entries and the redo runs.
  This needs no change to the generated code, but it needs a copy of every runtime and game
  global that the callbacks read, and inter-process transfer of 1-2 MB a frame.
- **The generated code built a second time** into a DLL, loaded once per worker under a
  different file name, so that each copy has its own globals. This doubles the build of the
  generated code, which is already the longest part of the build.

## 2. A copy of guest RAM, and the guest thread goes on

The pass only reads the frame's state: the journal puts back every write. So the workers can
run on a copy of RAM taken when `fn_8003CA20` is done, while the guest thread continues.

**Copy cost.** RAM is 24 MB. Measured with `SFASSAULT_THREAD_STUDY=1` (below), paced, 8x,
Adaptive off, frames 13,800-21,000:

- A full copy at each pass's start: 0.81-0.90 ms of the guest thread (means of 120 frames;
  largest 2.9 ms). At 120 fps a frame is 8.3 ms, so this is too much.
- Only the pages that changed since the last pass: 92-300 pages of 4 KB a frame (0.36-1.16 MB;
  on foot in the city 250-300). To find them by comparing all of RAM with a copy costs as much
  as the full copy (0.76-0.97 ms), so the comparison is no help. To find them with
  `MEM_WRITE_WATCH` on the RAM reservation and `GetWriteWatch` costs almost nothing, and the
  copy of 1.2 MB is then about 0.05 ms (from the full copy's rate). Pages that are written but
  do not change are not counted here, so `GetWriteWatch` can report more.
- Copy-on-write: RAM as a section, mapped a second time for each worker with `FILE_MAP_COPY`.
  The worker's writes become private pages. The guest thread's writes still reach the workers'
  views, so the guest thread must save a page before its first write (a fault per page, as the
  journal does today, about 2 us each). The journal's "hot pages" method (copy the pages the
  game writes every frame up front) keeps the faults down.

**Where the guest thread must wait (the join).** The pass's results are used twice in the same
guest frame:

1. At the next return of the game's flush (`fn_80176C74`, 80176D4C): the second flush links
   the pass's sort-list entries. This is soon after the pass.
2. At the walk of the queues (8017522C): the segments are spliced in, and the redo runs are
   swapped in.

Measured: the game's next flush comes 0.001-0.002 ms after the pass's end, in every frame. So
with the second flush where it is, the guest thread must wait at once, and the workers can
only split the pass, not run beside the game.

`SFASSAULT_FLUSH2_AT_WALK=1` moves the second flush to the start of the walk (8017522C, where
the hook now gets the CPU). The flush records it needs (`s_flushes`) are all known there. Its
entries go to the half they were drawn for; the walk was of that half in every frame measured.
Checked on frames 0-21,000 of the recording, unpaced, fixed 8x: the 37 `GCN_STATE_HASH` lines
(every 600 frames) are the same, and the 220 frames dumped from 14,400 to 20,970 (every 30th)
are byte-identical with the flush in either place.

It costs nothing: paced, 4K, 8x, Adaptive off, frames 14,400-21,000, 69.2 frames/s presented,
p99 27.4 ms, pass 5.57 ms a frame (mean; largest 11.9) with the flush in its old place, and
69.3/s, 27.2 ms and 5.57 ms with it at the walk.

The workers then have until the walk. Measured: from the pass's end to the walk, 1.1-3.5 ms of
host time (means of 120 frames), in the heavy stretches 1.9-2.7 ms. Once in each 120 frames it
is 60-78 ms, which includes a pause of the guest thread (not yet found). So the overlap hides
about 2 ms of a pass of 9-12 ms. Most of the gain must come from splitting the pass over
workers (section 3).

**Input lag.** The guest thread waits at the walk of the same frame, if the workers are not
done. The frame's far objects are drawn from that frame's state and camera. Nothing is
interpolated, and no frame is held back. The frame ends earlier than today, so the lag gets
shorter, not longer.

Work past the walk (the next frame's game logic) would need the front end to accept a hole in
its queue that a worker fills later. The walk's nodes run guest code with the redo runs
swapped into RAM, and the front end reads vertex arrays from RAM when it reaches each draw. That
is a much larger change, and not part of this design.

## 3. The marked objects on several workers

Yes, with these parts:

- **Room.** Each worker gets its own part of the pass's region (`kArenaSize`, 2.75 MB a half)
  for its display lists and queue nodes. The guard (`room_for_more`, `kHardFreeBytes`) works
  per part. A worker that runs out undoes only its own objects.
- **Segments.** Each object's queue runs hang from the anchor of that object in the game's own
  pass (`s_placed`). They do not depend on the other objects. Runs with the same anchor are
  joined in object order at the join, as `add_segment` does now.
- **Sort-list entries.** Kept per object and merged in object order before the second flush,
  so the sort sees them in the same order as today.
- **Redo runs.** Per worker. Two workers can write the same game address (for example a
  shared model's matrix cache). The walk swaps in all runs before the nodes run, so the run of
  the later object wins, as in the serial pass. Runs must be applied in object order.
- **Diverted pipe bytes.** Per worker, fed to the CP in object order at the join.
- **Balance.** The cost is very uneven (one object 3.3 ms of about 14 ms). Hand out the objects
  heaviest first, with each object's cost from the last frame (`draw_distance::drawn_in_pass`
  already measures it), to the worker that is free first. With 4 workers the pass then takes
  about 3.5-4.5 ms of wall time in place of 12-15 ms. The user's PC has 8 cores. The guest, the
  front end, two transform workers, the renderer and the audio are already six busy threads,
  so 2-3 workers are realistic. With 2 workers the pass takes about 7 ms.

**A risk to check.** In the serial pass, object 2's callback sees what object 1's callback
wrote (the GX library's record of the state it set, flags in a shared model, caches). On
separate workers, each callback sees the frame's state only. The guest state is not affected
(all of it is thrown away), but the display lists can differ. For example, the GX library
writes a register only when its record says the value changed. On a worker each callback
starts from the game's record, so it can write more registers, not fewer. A test must compare
the frames of a serial pass and a split pass, byte for byte.

## 4. Replays, regress and netplay

The game's state stays bit-identical if these hold:

- The workers never write the game's RAM: they write their own copy and the pass's region,
  which is outside the console's RAM.
- The workers never touch `g_vcount`, `g_vlimit`, interrupts, the pipe or the FIFO of the guest
  thread.
- The guest thread's wait at the join is host time. The virtual clock does not move while it
  waits.
- The second flush, the splices and the walk run on the guest thread, uncounted, as today.

Then `GCN_STATE_HASH`, the pipe log and the draw trace (without its P, Q and G lines) must be
the same with the workers on and off, and the same as at Original. Netplay compares guest
state only, so it is not affected. Regress compares pictures too: at 8x, a split pass could
change pictures (the risk in section 3). With one worker, the pictures must be the same as
today's.

## Why no prototype at first

The first task allowed a prototype if it was safe to build in a few hours. It was not (the
prototype came later, below):

- The first step, a memory base and a clock per CPU, changes the code generator and every
  load, store and back-edge of the generated code of every game that uses gcn-recomp. It must
  be measured for speed on the guest thread before anything else, and it needs a full rebuild.
- The second pass (`src/second_pass.cpp`, about 1,000 lines) must be split into a part that
  prepares the work on the guest thread, a part that runs on a worker, and a join. The second
  flush must move to the walk.
- Each test needs replays of several minutes, and only one heavy process may run at a time.

## Proposed order of work

1. Done: measure the pages the game changes a frame and the host time between the end of
   the pass and the walk (`SFASSAULT_THREAD_STUDY`, section 2).
2. Done, behind `SFASSAULT_FLUSH2_AT_WALK=1` (off by default): move the second flush to the
   start of the walk. Guest state and pictures are the same (section 2).
3. Done, behind gcn-recomp's CMake option `GCN_THREAD_CONTEXT` (off by default): a memory
   base, a clock and a write-gather pipe per host thread, and guest workers (below).
4. Done: one worker, fork-join. The guest thread runs the part itself, on a worker's copy of
   RAM. Guest state and pictures are the same as the pass on the guest thread alone.
5. Done: several workers, the objects split in order by cost (below).
6. Move the join to the walk.

## The prototype (steps 3 to 5)

gcn-recomp, branch `thread-context` (its `docs/diagnostics.md`, "Guest workers"):

- With `GCN_THREAD_CONTEXT` on, the generated code adds the thread's memory base (a
  thread-local block, `t_gcn`), its back-edges count on the thread's clock, and the pipe's
  inline stores fill the thread's buffer. Every thread starts on the shared ones.
- Main RAM is reserved at a fixed address with the Windows write watch on. A worker copies
  only the pages written since its last copy, by the guest or by itself.
- A worker keeps what its pipe sends to the FIFO, and its display lists land in its own memory.
  Any other hardware access does nothing and is counted.

This repository (`src/second_pass.cpp`, `workers`), with `SFASSAULT_PASS_WORKERS=<n>`:

- The pass's objects are split in their order into n parts of about the same cost: each
  object's host time the last time a pass drew it. The room is split after each part's bytes
  then, plus a quarter and 64 KB; the last part gets the rest.
- The guest thread runs the first part and n - 1 threads run the others, each on its own
  worker. Main RAM does not change meanwhile, so no journal is needed.
- When all are done, the guest thread takes the results in order: the room's lists and nodes,
  the segments, the sort-list entries, the writes to redo at the walk, and the pipe's bytes
  (under a journal, as the pass alone sends them).
- The results are thrown away, and the pass runs again on the guest thread alone, when a part
  cannot be used: the guard or the hard limit as the pass alone would have seen them, an object
  with no place noted, a hardware access, or a hook that refuses to run on a worker. The free
  aim's lock-on hook is one: a draw callback can reach it (1 pass in 7,000 in the test below).
- The statics that the pass and the features' hooks change are thread-local in that build
  (`SP_LOCAL`). The other game hooks refuse to run on a worker
  (`SECOND_PASS_REFUSE_ON_WORKER`). In the default build, nothing changes.

Two things a split changes, found with the split check (below), and what is done about them:

- **Draw state.** Some objects do not set all the state they draw with. They use what the
  object before them left: whether there is fog (`802FA094`), and fields of registers, such as
  the texture order, that the GX library's record keeps. A part's first objects found this state as the
  game's own pass left it. Now each part but the first starts with a predicted state: the
  game's record of its draw settings (`802952B8`, 0x1D8 bytes), the GX library's (`802F9AE0`,
  0x5B0 bytes) and the 16 bytes after it, as the object before the part left them the last
  time a pass drew it. After the join, the prediction is compared with what the part before
  left. A difference is counted and logged, and the pass is kept.
- **Lost writes.** A part knows its writes only by what differs from main RAM. A later part
  that puts a word back to its old value shows no write there, and the earlier part's value
  stayed, or a word got bytes from two parts. Now, where a later part changed any of a run of
  bytes that an earlier part wrote, the whole run comes from the later part. The draw state
  comes from the last part alone. A run that a later part puts back completely is still missed.

A later pass in the same frame gets only the last part's room.

**The split check:** `SFASSAULT_PASS_CHECK=<n>` (with `SFASSAULT_PASS_WORKERS=2` or more) runs
every nth frame's pass whole, then in two parts at every place it can be split, each part at
the addresses that the whole pass used. All they write must then be the same. It prints what
is not, and names the words of static data that a split needs and the draw state above lacks.
Nothing of it is drawn.

### Checks

All unpaced, at 8x unless the table says otherwise. "Off" is `GCN_THREAD_CONTEXT` off.

| Run | Against | Result |
|---|---|---|
| Off: regress at Original and 8x (`fortuna`, `title-short`, `katina`) | the build before this work | SAME: 419, 22 and 166 frames byte-identical |
| On, 0, 1, 2 and 3 workers: mission 7, frames 0-21,000 | off | 37 of 37 state hashes and 220 of 220 frames equal, each |
| On, 3 workers: regress `title-short`, `katina` | off | SAME, byte-identical |
| On, 3 workers: regress `fortuna` | off | **CHANGED: 37 of 419 frames differ**, up to 1.9% of the pixels |

With the option off, the generated code is the same as before, section for section (53 of 53
objects). Netplay and input lag were not tested apart from the state hashes.

### Open fault

On `fortuna` with 2 or 3 workers, damaged ships lose their purple glow in some frames (for
example 4,920-5,400). What is known:

- With 1 worker, the 5 frames compared in that stretch are exact.
- The frames that differ change from run to run with the same number of workers.
- The parts run one after the other on the guest thread also give the fault.
- With `GCN_DRAWLOG` on frame 5,280, which makes the run much slower, the frame is exact with
  2 workers and has the same 649 draws.
- The split check, which also compares the sort-list entries and the segments, finds no
  difference in the lists in that stretch.

So the fault depends on timing. A likely place is what another host thread reads while the
results are taken, but the cause is not found.

### Speed

Mission 7, recording `20261218-150808`, paced, 4K, 8x, guest frames 14,400-21,000, one run at a
time on a quiet PC (Ryzen 7 9800X3D). "Pass" is the guest thread's time in the pass: the mean,
and the largest of the 120-frame means. Adaptive off:

| Build | Frames/s | p99 (ms) | Pass mean (ms) | Pass largest (ms) |
|---|---|---|---|---|
| Before this work, run 1 | 62.3 | 33.56 | 6.33 | 12.63 |
| Before this work, run 2 | 63.1 | 30.38 | 6.20 | 12.62 |
| Off, run 1 | 63.6 | 32.97 | 6.10 | 13.48 |
| Off, run 2 | 64.0 | 31.23 | 6.04 | 12.36 |
| On, 0 workers | 57.5 | 35.57 | 7.26 | 15.28 |
| On, 1 worker | 55.2 | 39.62 | 7.67 | 15.35 |
| On, 2 workers | 66.1 | 29.11 | 5.06 | 9.98 |
| On, 3 workers | 71.0 | 26.62 | 4.00 | 7.25 |

- With the option off, the guest thread is not slower than before this work.
- The option itself costs about 1.2 ms of pass time and 10% of the frames/s (0 workers).
- 3 workers save 2.1 ms (mean) against off, and 3.3 ms against the same build with 0 workers.
- Each row with the option on is one run. Second runs with 0 and 3 workers gave 54.3 and
  55.4 frames/s, but other processes ran at the end of both, so they are left out.

Adaptive on, one run each, option on (there is no run with the option off):

| Workers | Frames/s | p99 (ms) | Pass mean (ms) | Mean draw distance |
|---|---|---|---|---|
| 0 | 112.3 | 14.75 | 1.08 | 5.53x |
| 1 | 111.5 | 16.44 | 1.28 | 7.00x |
| 2 | 103.2 | 24.55 | 1.14 | 2.16x |
| 3 | 110.7 | 15.83 | 1.14 | 8.00x |

Workers give no more frames/s here, because Adaptive already keeps the pass near 1 ms. The
draw distance varies too much between single runs to show a gain.

The cheaper options in #195 stay first: adaptive drops the heaviest objects first,
and faster recompiled model code in gcn-recomp helps the game's own pass as well.
