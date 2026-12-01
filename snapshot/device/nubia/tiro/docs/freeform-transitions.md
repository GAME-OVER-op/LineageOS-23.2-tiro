# Floating window transitions on tiro

Dragging a resize handle changes the outer rectangle. The app's SurfaceView stays
attached to the virtual display, but is hidden behind an opaque card with the
application icon. The final size and density are sent on release or cancellation;
moving just the title bar does not resize the app. Desktop size commands and
rotation use the same mask. A new gesture invalidates the previous reveal.

After the display resize returns, wait for the target holder size and a subsequent
output-buffer transaction commit. This is the virtual display's output, not a
promise that every guest Activity has completed relayout. A static or paused
producer may not submit another frame: stop waiting after 500 ms. The timeout
does not run while the handle is still being dragged.

The maximize button moves the live task directly and restores the overlay on
transfer failure. An ordinary Launcher3 icon tap instead closes the overlay
(also when minimized), waits for the display release which parks the task, then
uses the original launcher intent and normal system transition. Neither path
captures or enlarges a screenshot of the floating app. A tap on the bubble
itself still restores a floating window. Auth-protected apps, shortcuts and
other profiles retain their standard launcher entry paths.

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
   No bubble or enlarged copy of the previous frame should play over the new
   activity. Compare task/display IDs before and after, playback position and
   navigation state. A guest app can recreate its Activity on configuration change.
4. Repeat with system animations disabled, try Home/Recents/back during a
   transition, remove the app's task, and try a different launcher alias or a
   shortcut. Check for orphan windows/displays or late launches. ADB dumps can
   verify task identity; use the panel itself to assess visual timing.
