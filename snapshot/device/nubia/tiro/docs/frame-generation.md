# System frame generation on tiro

Settings → Display → Frame generation is disabled by default. Availability is
provided by the tiro resource overlay, independently of the disabled GPP/FRC++
stack. The per-user setting can enable only selected applications or default to
Auto. Per-application overrides are Default, Off, Video only and Auto.

System Server resolves the foreground user's package settings to UIDs and applies
the policy in SurfaceFlinger. Video-only mode uses the MediaCodec/BufferQueue
producer API marker forwarded by BLAST, not a package name or layer-name heuristic.
When several surfaces qualify, a video layer has priority. At most one layer is
interpolated per refresh. Other surfaces, including the player controls if they
are separate layers, stay on their regular composition path.

SurfaceFlinger composites an intermediate only after seeing a stable source
cadence and two ready buffers for the same layer and producer. It works with
ordinary BufferQueue producers (including OpenGL ES, Vulkan and MediaCodec), not
by hooking `eglSwapBuffers` or `vkQueuePresentKHR` in the app. On an available
lookahead slot it uses the pending future buffer. If an original only becomes
ready in its own slot at half the active refresh, SF may retain that transaction
for one vblank, show the midpoint first and then latch the original. This adds
up to one refresh of visual delay on the latter path (about 8.3 ms at 120 Hz);
original transaction timestamps and the audio clock are not rewritten. When
the buffer pair, slot or cadence is unsuitable, originals continue as usual.
The cap does not force a panel mode or change application FPS. Higher ratios
such as 30 to 120 at 120 Hz still depend on lookahead.

Protected, secure, HDR, sideband/tunneled and front-buffer content is bypassed,
as is generation on other or mirrored displays. If the graphics backend cannot
import the second image for sampling, it falls back to the currently displayed
buffer. For video, interpolation is a fallback-friendly adaptive temporal blend,
not an optical-flow accelerator.

## Device acceptance checks

Run on an authorized test firmware; no configuration needs to be changed with
ADB. Select the desired refresh mode and settings from the phone UI.

1. YouTube → Video only: compare a fixed SDR clip with generation off/on. Start
   with 30 FPS at 60 Hz, then 60 FPS at 120 Hz. Verify audio, subtitles, controls,
   PiP, pause/resume, seek, orientation changes and leaving the player.
2. At 120 Hz, verify even slot use for 24 FPS with the automatic cap and no
   uneven 24-to-48 scheduling when capped at 60. Test a 30 FPS clip with cap 60.
3. Compare a stable-rate OpenGL or Vulkan game and an ordinary scrolling app
   in Auto. Verify that static content and apps already at panel refresh do not
   trigger the shader. Test Off and both inherited defaults, switching users,
   battery saver and mirrored/recorded output.
4. Verify that secure, tunneled and HDR video continue to display normally.
   Compare GPU time, thermals, input latency, and original and synthetic
   presentation cadence once warmed up, not only the refresh-rate indicator.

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
not to all buffers in the layer.

## GPU reserve on tiro

When SurfaceFlinger selects a synthetic composition, it asks the QTI Power HAL
for a GPU reserve on a separate SurfaceFlinger ADPF session. Hints are sent off
the compositor thread and coalesced to roughly one renewal per 50 ms. A tight
GPU completion deadline restores the full reserve; sustained slack reduces it.
No app FPS vote, display mode, producer fence, or video timestamp is changed.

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
