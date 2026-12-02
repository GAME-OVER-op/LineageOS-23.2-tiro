# System frame generation on tiro

Settings → Display → Frame generation is disabled by default. Availability is
provided by the tiro resource overlay, independently of the disabled GPP/FRC++
stack. The per-user setting can enable only selected applications or default to
Auto. Per-application overrides are Default, Off, Video only and Auto.

The separate developer option **High frame rate in games** removes Android's
default 60 FPS override for games. It is on by default on tiro. Either explicit
choice is saved in `persist.sys.game_default_frame_rate.disabled`, independent
of the developer options master switch. The old
`debug.graphics.game_default_frame_rate.disabled` property is a temporary
override when set; changing the switch clears it. For a reboot check, test
both switch positions and compare the saved property and UI after each reboot.
Keep the switch in the same position when comparing FrameGen with and without
the test module: this setting can change the game's original FPS, but neither
forces the panel to 120 Hz nor generates frames.

System Server resolves the foreground user's package settings to UIDs and applies
the policy in SurfaceFlinger. Video-only mode uses the MediaCodec/BufferQueue
producer API marker forwarded by BLAST, not a package name or layer-name heuristic.
Auto examines eligible visible buffer producers, not package names or APIs. The
test implementation (`framegen-max-r1`) retains the existing application/content selection. It scores changing originals by their
non-occluded area on the physical display. Codec-labelled streams and common
SDR YUV video surfaces have higher weights than ordinary GPU windows of similar
size. Native panel-rate, covered, inactive and single-frame poster surfaces
do not reserve a slot. Select the main source before processing ready queue heads:
a UI transaction cannot win merely by being first. Separate controls and the
rest of the display continue to be composed normally. At most one layer per
refresh is interpolated. A game or player that draws everything into one texture
is one source: the compositor cannot isolate its baked-in HUD or video.

SurfaceFlinger composites an intermediate only after seeing a stable source
cadence and two ready buffers for the same layer and producer. It works with
ordinary BufferQueue producers (including OpenGL ES, Vulkan and MediaCodec), not
by hooking `eglSwapBuffers` or `vkQueuePresentKHR` in the app. Given a verified
future buffer, fill the usable display slots up to the configured output ceiling;
there is no ×2 ceiling. Each phase comes directly from the same two originals,
never from another generated frame. At 120 Hz and cap 120 a timely 30 FPS pair
can generate 1/4, 1/2 and 3/4. A 24 FPS pair can generate four phases, a 60 FPS
pair one. Stable 90 FPS sources have one free slot per `2,1,1` cycle. A redraw
of an identical phase is not another insertion. An engine FPS counter measures
originals, not these physical presentations.

For a just-ready original at half refresh the compositor may hold it for one
vblank (8.3 ms at 120 Hz). At stable 30 FPS on 120 Hz **only buffered video**
(tagged or inferred YUV in Auto) may be held for two vblanks (about 16.7 ms),
so a late pair can use 1/2 then 3/4 at cap 120 (only 1/2 at cap 60). The video
is not buffered still further just to make a fourth presentation. The same original
cannot start a second delay. Do not force fractional-rate holds on interactive
surfaces. Codec desired times may lead their nominal slot by a small bounded
amount only when the inter-frame PTS project onto the correct slot. Seeks,
unsignaled producer fences and unsafe transactions still cannot qualify. The
original timestamps and audio clock are not rewritten. If buffers are not
available or cadence cannot be established, use normal presentation. On an
unrelated UI composition within a retained slot, only the exact previously
submitted pair can redraw with SF's own prior GPU-read dependency passed to
Skia. Never treat an unsignaled producer write as ready. The hold deadline
does not slide. Multiple physical redraws can cost GPU time (e.g. at 24/120),
but do not create additional temporal phases or count as more unique inserts.

Protected, secure, HDR, sideband/tunneled and front-buffer content is bypassed,
as is generation on other or mirrored displays. If the graphics backend cannot
import the second image for sampling, it falls back to the currently displayed
buffer. For video, interpolation is a fallback-friendly adaptive temporal blend,
not an optical-flow accelerator.

## Active application and physical refresh

Use the committed primary-display WM focus token and matching input window; if
the compositor has not yet seen a request, a WM focus priority can establish the
initial window. Stop on the trusted Recents input consumer or a high-performance
WM transition on the display root. Revalidate after transactions in the same
commit, abandon held/interpolated state on a window or geometry change, and
damage the last synthetic footprint so normal composition repaints it. Never
purge ordinary application transactions or release fences. The boundary is a
signal delivered to SurfaceFlinger, not the physical moment a gesture starts.

On a physical mode switch, discard old cadence/phase state and wait for three
distinct commits on a matching hardware/predicted period. Small normal VSync
refits do not restart the clock. Recheck queued crop/transform compatibility
after other transactions apply. Before any synthetic draw, invalidate the normal
client-composition cache entry for its target buffer, including on fallback and
draw failure. Old content in a target whose ID is later reused must not be
mistaken for cached UI. A stale-buffer fragment is not the same thing
as the two faint contours that temporal blending can produce on fast motion;
use an external camera in a reproducible scene to distinguish them.

While a selected application is in the foreground, request the supported
physical rate up to 120 Hz within display policy, not by issuing debug binder
transaction 1035 (its argument is a display **mode ID**). Auto does not need
touch or already-successful inserts to keep the request; Video-only needs
eligible codec content. On focus loss/overview/off the framegen request is
withdrawn. An independent request from the OS or another app can still keep
the panel at 120 Hz; this is not an app FPS unlock or a persistent system setting.
On panels that advertise a per-display HWC idle timer, inhibit that timer only
while the eligible primary pacesetter is actually in the allowed high physical
mode. On release recompute the ordinary timer policy; do not change a global
idle sysprop. Panels with autonomous self-refresh may still downclock internally.

## Device acceptance checks

Run on an authorized test firmware; no configuration needs to be changed with
ADB. Select the desired refresh mode and settings from the phone UI.

1. YouTube → Video only: compare a fixed SDR clip with generation off/on. Start
   with 30 FPS at 60 Hz, then 60 FPS at 120 Hz. Verify audio, subtitles, controls,
   PiP, pause/resume, seek, orientation changes and leaving the player.
2. At 120 Hz, compare a 30 FPS TikTok clip (Auto; YUV can be untagged) and a
   60 FPS codec-tagged clip. Count unique presents **on the video layer**, not
   the UI. Check the order of progressive phases by external high-speed capture;
   check 24 FPS, the 90 FPS game `2,1,1` rhythm, native 120 and both caps. Test
   scroll, a paused clip, changing clips, rapid seeks and the first original
   after a stall. Check A/V sync and touch-to-screen latency independently.
3. Compare a stable-rate OpenGL or Vulkan game and an ordinary scrolling app
   in Auto. Verify that static content and apps already at panel refresh do not
   trigger the shader. Test Off and both inherited defaults, switching users,
   battery saver and mirrored/recorded output.
4. Verify that secure, tunneled and HDR video continue to display normally.
   Compare GPU time, thermals, input latency, and original and synthetic
   presentation cadence once warmed up, not only the refresh-rate indicator.
5. On a selected app with no touch for at least 10 s, compare `refreshVote` with
   the physical mode in `dumpsys display`. Test continuous touch at an already
   stable 120 Hz and a separate 60→120 transition, both with generation off/on.
   Check the `panelClockStable` flag before attributing an artifact to a switch.
   Slowly swipe into Recents and cancel,
   then repeat and finish. Verify old-app `Deferred`, `GpuSubmitted` and `PhaseRedraw`
   do not grow once the transition/consumer is seen; at most earlier in-flight
   present fences can report afterward. Test an unselected app and screen off/on.

`adb shell dumpsys SurfaceFlinger` exposes a Frame generation diagnostic line with
separate counts for actual blend submissions and signaled physical present fences.
The selection line counts bounded deferrals and missed opportunities (`noPair`,
`incompatible`, `noSlot`, `fenceNotReady`). A selection/deferral is not a present.
Use a Perfetto graphics trace to correlate `FrameGeneration composition`,
`RE frame interpolation: blend selected` and `FrameGeneration presented`.

For a specific player or game, obtain its UID from `adb shell cmd package list
packages -U <package>` and collect `adb shell dumpsys SurfaceFlinger --framegen
<uid>` before and after playback. This read-only dump separates display gating,
buffer/texture eligibility, queued and ready transaction heads, timestamp and
cadence rejections, render submissions, and presentation fences. Queue counters
count evaluations rather than unique buffers. Up to 32 recent layers of selected
apps are kept in memory; the diagnostic emits no periodic logcat messages and
stores no image content. `mediaTagged` refers to the last observed transaction,
not to all buffers in the layer. Check the `framegen-max-r1` marker to verify the
module mount. `Primary content layer`, `ContentPreferred`, `ContentStandby`,
`YuvGpuSubmitted`, `PhaseAlreadyUsed` and `PhaseRedraw` distinguish actual source
selection from re-presenting the same phase. An overlay cannot certify panel
pacing, and a frame number change is not proof of a pixel content change.

## GPU reserve on tiro

When SurfaceFlinger selects a synthetic composition, it asks the QTI Power HAL
for a GPU reserve on a separate SurfaceFlinger ADPF session. Hints are sent off
the compositor thread and coalesced to roughly one renewal per 50 ms. A tight
GPU completion deadline restores the full reserve; sustained slack reduces it.
The GPU reserve itself does not change app FPS or the display mode; the scoped
physical-refresh preference above is separate. Producer writes are still honored
and original video timestamps are not rewritten.

KGSL has a separate expiring minimum-frequency PM QoS request. The full request
targets 120% of the pre-reserve GPU frequency, rounded up to a supported OPP;
the reduced request is 110%. Renewals reuse the baseline and do not compound.
The request does not modify the normal devfreq minimum or any maximum/thermal
limit, and expires after 160 ms even if either userspace process stops. Power
saving, a cancelled composition, or switching off frame generation can release
it sooner. Frame generation remains usable without this optional backend.

For acceptance testing, compare `FrameGeneration GPU reserve`, `gpu_frequency`,
GPU completion/present fences, and thermals in the same scene with the stock
frequency policy and with the reserve enabled. Check idle/pause, screen-off,
power saving, and that a separate manual GPU floor is not overwritten.
