# Floating window transitions on tiro

Dragging a resize handle changes the outer rectangle. The app's SurfaceView stays
attached and visible to the compositor, as before the Max/Freeform release;
the Compose icon veil fades over it without toggling the view's visibility or
changing its transparent region. The final size and density are sent on release
or cancellation; moving just the title bar does not resize the app. Desktop size
commands and rotation use the same veil.

After the display resize returns, use the original 600 ms settle period before
fading out the veil. The period does not block the next gesture: a newer resize
cancels the preceding reveal, and the timer never runs during a drag. This is a
settle period, not a signal that every guest Activity has completed relayout.

The fullscreen button expands an icon card from the window bounds, with the live
overlay remaining at its original size underneath. Once the expanded card is
submitted, hide the overlay and move the existing task to the main display. The
card fades out on transition completion or after a bounded wait if no callback
arrives. Failed moves restore the original overlay. With animations disabled or
when the card is unavailable the button uses a normal live-task move. No app
frame is captured or enlarged by the overlay animation.

An ordinary Launcher3 icon tap instead fades out the overlay (also when
minimized) with the standard close animation, then waits for the display release
which parks the task. Launcher3 uses the original launcher intent and requests
its normal system transition. Tapping the bubble itself still restores a
floating window. Auth-protected apps, shortcuts and other profiles retain their
standard launcher entry paths.

The handoff reply is a framework `ResultReceiver` backed by a Binder callback.
Launcher3 keeps its private pending-click subclass local; sending the subclass
in the broadcast kills the receiving process during unparceling. Edge rejects
an invalid reply without detaching the overlay. The virtual display is used
until the close animation finishes, and an explicit failure does not launch
the app behind Edge's back.

## Check on the device

1. Open a scrolling app and a paused video in turn. Resize slowly and quickly
   with either handle, reverse direction, cancel with a system gesture, then
   immediately start another resize. The icon should keep its proportions; no
   previous rectangle should flash through. Dragging the title bar should show
   the live content. Verify touch coordinates after resizing.
2. Rotate the host with the window visible and minimized; restore from the
   bubble, try desktop halves and full area, then return to the original size.
   Check that the app stays responsive and its density and aspect ratio recover.
3. From a visible window use maximize. Separately tap its ordinary app icon
   from Home/all apps with the window visible and minimized. Try a double tap
   and two different apps with windows: only the requested overlay should close.
   The fullscreen button should expand only the icon card and fade to the live
   activity. For the Launcher3 tap, verify both the overlay fade-out and the
   normal opening animation; compare with a tap when there is no overlay. No
   bubble or enlarged copy of the previous frame should play over the new activity.
   Compare task/display IDs, playback position and navigation state. A guest app
   can recreate its Activity on configuration change.
4. Repeat with system animations disabled, try Home/Recents/back during a
   transition, remove the app's task, and try a different launcher alias or a
   shortcut. Check for orphan windows/displays or late launches. ADB dumps can
   verify task identity; use the panel itself to assess visual timing.
