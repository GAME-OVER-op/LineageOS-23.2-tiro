/*
 * Copyright (C) 2025 AxionOS Project
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 * Unless required by applicable law or agreed to in writing, software
 * distributed under the License is distributed on an "AS IS" BASIS,
 * WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 * See the License for the specific language governing permissions and
 * limitations under the License.
 */
package com.android.edge.bar.freeform

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.animation.AnimatorSet
import android.animation.ObjectAnimator
import android.animation.ValueAnimator
import android.app.ActivityOptions
import android.content.Context
import android.graphics.Bitmap
import android.graphics.PixelFormat
import android.graphics.Rect
import android.hardware.display.DisplayManager
import android.os.Bundle
import android.os.Handler
import android.os.IRemoteCallback
import android.os.Looper
import android.util.Log
import android.view.Display
import android.view.Gravity
import android.view.SurfaceControl
import android.view.View
import android.view.WindowManager
import android.view.animation.PathInterpolator
import androidx.compose.ui.platform.ComposeView
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.withTimeoutOrNull

class WindowController(
    private val context: Context,
    private val packageName: String,
    private val targetDisplayId: Int = Display.DEFAULT_DISPLAY,
) {
    companion object {
        private const val TAG = "WindowController"
        private const val SHOW_DURATION_MS = 420L
        private const val HIDE_DURATION_MS = 300L
        private const val WINDOW_SCALE_FROM = 0.92f
        private const val WINDOW_SCALE_TO = 0.86f

        private val SHOW_INTERPOLATOR = PathInterpolator(0.20f, 0.94f, 0.05f, 1f)
        private val HIDE_INTERPOLATOR = PathInterpolator(0.40f, 0f, 0f, 1f)
    }

    private val handler = Handler(Looper.getMainLooper())
    private val windowManager: WindowManager = resolveWindowManager()
    
    val windowParams = WindowManager.LayoutParams().apply {
        type = WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
        format = PixelFormat.TRANSLUCENT
        gravity = Gravity.TOP or Gravity.START
        flags = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_LAYOUT_NO_LIMITS or
                WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED or
                WindowManager.LayoutParams.FLAG_WATCH_OUTSIDE_TOUCH
        privateFlags = WindowManager.LayoutParams.SYSTEM_FLAG_SHOW_FOR_ALL_USERS or
                WindowManager.LayoutParams.PRIVATE_FLAG_TRUSTED_OVERLAY
        layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
        title = "FreeformWindow_${this@WindowController.packageName}"
        preferredRefreshRate = resolvePreferredRefreshRate()
    }
    var composeView: ComposeView? = null
        private set
    private var pendingX = 0
    private var pendingY = 0
    private var pendingWidth = 0
    private var pendingHeight = 0
    private var hasPendingLayout = false
    private var layoutUpdateScheduled = false
    private var enterAnimation: AnimatorSet? = null
    private var exiting = false

    private fun resolvePreferredRefreshRate(): Float {
        return try {
            val dm = context.getSystemService(DisplayManager::class.java)
            val displayId = if (
                targetDisplayId != Display.INVALID_DISPLAY
            ) {
                targetDisplayId
            } else {
                Display.DEFAULT_DISPLAY
            }

            val display = dm?.getDisplay(displayId)
                ?: dm?.getDisplay(Display.DEFAULT_DISPLAY)

            display?.supportedModes
                ?.maxByOrNull { it.refreshRate }
                ?.refreshRate
                ?: display?.refreshRate
                ?: 60f
        } catch (e: Exception) {
            Log.w(TAG, "Failed to resolve preferred refresh rate", e)
            60f
        }
    }

    private inline fun runOnMain(crossinline block: () -> Unit) {
        if (Looper.myLooper() == Looper.getMainLooper()) {
            block()
        } else {
            handler.post { block() }
        }
    }

    fun initWindowParams(width: Int, height: Int, x: Int, y: Int) = runOnMain {
        windowParams.apply {
            this.width = width
            this.height = height
            this.x = x
            this.y = y
        }
    }

    fun createWindow(view: ComposeView, onResult: ((Boolean) -> Unit)? = null) = runOnMain {
        composeView = view
        try {
            windowManager.addView(view, windowParams)
            scaleInInternal()
            onResult?.invoke(true)
        } catch (e: Exception) {
            Log.e(TAG, "addView failed", e)
            onResult?.invoke(false)
        }
    }

    fun bringToFront() = runOnMain {
        // Stage 1 intentionally uses only the stock WindowManager API. Re-applying the same
        // layout is safe and keeps this method callable without the old framework z-order
        // extension. Explicit cross-overlay z-order will be revisited after landscape/Recents
        // behavior is proven stable.
        try {
            composeView?.let { view ->
                if (view.isAttachedToWindow) {
                    windowManager.updateViewLayout(view, windowParams)
                }
            }
        } catch (e: Exception) {
            Log.e(TAG, "bringToFront refresh failed", e)
        }
    }

    fun bringToBack() = runOnMain {
        // No stock WindowManager API can safely push one TYPE_APPLICATION_OVERLAY behind its
        // siblings. Do not patch IWindowSession/Session for Stage 1; Overview must remain fully
        // stock.
        Log.d(TAG, "bringToBack ignored in clean Stage 1")
    }

    fun updateLayout(x: Int, y: Int, width: Int, height: Int) = runOnMain {
        if (exiting) return@runOnMain
        pendingX = x
        pendingY = y
        pendingWidth = width
        pendingHeight = height
        hasPendingLayout = true

        if (!layoutUpdateScheduled) {
            layoutUpdateScheduled = true
            val view = composeView
            if (view?.isAttachedToWindow == true) {
                view.postOnAnimation { applyPendingLayout() }
            } else {
                applyPendingLayout()
            }
        }
    }

    private fun applyPendingLayout() {
        layoutUpdateScheduled = false
        if (exiting) return
        if (!hasPendingLayout) return
        hasPendingLayout = false
        windowParams.x = pendingX
        windowParams.y = pendingY
        windowParams.width = pendingWidth
        windowParams.height = pendingHeight
        try {
            composeView?.let { view ->
                if (view.isAttachedToWindow) {
                    windowManager.updateViewLayout(view, windowParams)
                }
            }
        } catch (e: Exception) {
            Log.e(TAG, "updateViewLayout failed", e)
        }
    }

    private fun scaleInInternal() {
        composeView?.let { view ->
            enterAnimation?.cancel()
            view.scaleX = WINDOW_SCALE_FROM
            view.scaleY = WINDOW_SCALE_FROM
            view.alpha = 0f

            val scaleX = ObjectAnimator.ofFloat(view, View.SCALE_X, WINDOW_SCALE_FROM, 1f)
            val scaleY = ObjectAnimator.ofFloat(view, View.SCALE_Y, WINDOW_SCALE_FROM, 1f)
            val alpha = ObjectAnimator.ofFloat(view, View.ALPHA, 0f, 1f)

            enterAnimation = AnimatorSet().apply {
                playTogether(scaleX, scaleY, alpha)
                duration = SHOW_DURATION_MS
                interpolator = SHOW_INTERPOLATOR
                start()
            }
        }
    }

    fun scaleOut(onComplete: () -> Unit) = runOnMain {
        composeView?.let { view ->
            enterAnimation?.cancel()
            enterAnimation = null
            val scaleX = ObjectAnimator.ofFloat(view, View.SCALE_X, view.scaleX, WINDOW_SCALE_TO)
            val scaleY = ObjectAnimator.ofFloat(view, View.SCALE_Y, view.scaleY, WINDOW_SCALE_TO)
            val alpha = windowFadeOut(view)

            AnimatorSet().apply {
                playTogether(scaleX, scaleY, alpha)
                duration = HIDE_DURATION_MS
                interpolator = HIDE_INTERPOLATOR
                addListener(object : AnimatorListenerAdapter() {
                    override fun onAnimationEnd(animation: Animator) {
                        onComplete()
                    }
                })
                start()
            }
        } ?: onComplete()
    }

    private fun windowFadeOut(view: View): Animator {
        // SurfaceView draws through a hole in the Compose buffer. Fade the actual
        // window surface (including the SurfaceView underneath it), not the hole.
        val root = view.viewRootImpl?.surfaceControl
        if (root == null || !root.isValid) {
            return ObjectAnimator.ofFloat(view, View.ALPHA, view.alpha, 0f)
        }
        val start = view.alpha
        fun apply(alpha: Float) {
            if (root.isValid) {
                SurfaceControl.Transaction().use { it.setAlpha(root, alpha).apply() }
            }
        }
        apply(start)
        view.alpha = 1f
        return ValueAnimator.ofFloat(start, 0f).apply {
            addUpdateListener { apply(it.animatedValue as Float) }
        }
    }

    fun requestFocus() = runOnMain {
        composeView?.requestFocus()
    }

    fun onOutsideTouch() = runOnMain {
    }

    fun destroy(reason: String, onDestroyed: () -> Unit) = runOnMain {
        Log.i(TAG, "destroy: $reason")
        exiting = true
        composeView?.let { view ->
            if (view.isAttachedToWindow) {
                scaleOut {
                    removeWindowInternal()
                    onDestroyed()
                }
            } else {
                onDestroyed()
            }
        } ?: onDestroyed()
    }

    /** Run the visual transition before moving the live task to the main display. */
    suspend fun handoffFullscreen(
        content: View?,
        preview: Bitmap?,
        icon: Bitmap?,
        isBubble: Boolean,
        moveTask: suspend (ActivityOptions) -> Boolean,
    ): Boolean {
        val original = composeView
        if (original == null || !original.isAttachedToWindow ||
            original.display?.displayId != Display.DEFAULT_DISPLAY || !ValueAnimator.areAnimatorsEnabled()) {
            return moveTask(ActivityOptions.makeBasic())
        }

        val source = content?.takeIf { it.isShown && it.width > 0 && it.height > 0 } ?: original
        val bounds = Rect().also { source.getBoundsOnScreen(it) }
        if (bounds.isEmpty) return moveTask(ActivityOptions.makeBasic())
        val view = FullscreenHandoffView(original.context, bounds, preview, icon, isBubble)
        val params = WindowManager.LayoutParams().apply {
            type = WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY
            width = WindowManager.LayoutParams.MATCH_PARENT
            height = WindowManager.LayoutParams.MATCH_PARENT
            format = PixelFormat.TRANSLUCENT
            flags = WindowManager.LayoutParams.FLAG_NOT_FOCUSABLE or
                WindowManager.LayoutParams.FLAG_NOT_TOUCHABLE or
                WindowManager.LayoutParams.FLAG_HARDWARE_ACCELERATED or
                WindowManager.LayoutParams.FLAG_LAYOUT_IN_SCREEN or
                WindowManager.LayoutParams.FLAG_SECURE
            privateFlags = WindowManager.LayoutParams.PRIVATE_FLAG_TRUSTED_OVERLAY
            layoutInDisplayCutoutMode = WindowManager.LayoutParams.LAYOUT_IN_DISPLAY_CUTOUT_MODE_ALWAYS
            setFitInsetsTypes(0)
            title = "FreeformFullscreenHandoff"
            preferredRefreshRate = windowParams.preferredRefreshRate
        }
        try {
            windowManager.addView(view, params)
        } catch (e: RuntimeException) {
            Log.w(TAG, "Could not attach fullscreen handoff", e)
            return moveTask(ActivityOptions.makeBasic())
        }

        val root = original.viewRootImpl?.surfaceControl
        fun setOriginalAlpha(alpha: Float) {
            if (root?.isValid == true) {
                SurfaceControl.Transaction().use { it.setAlpha(root, alpha).apply() }
            }
        }
        var moved = false
        var hidden = false
        try {
            if (!view.awaitFrame()) {
                moved = moveTask(ActivityOptions.makeBasic())
                return moved
            }
            view.expand()
            // Submit the last expanded frame before the app can become visible underneath it.
            view.awaitFrame()
            setOriginalAlpha(0f)
            hidden = true

            val finished = CompletableDeferred<Unit>()
            val options = ActivityOptions.makeCustomAnimation(context, 0, 0)
                .setOverrideTaskTransition(true)
            options.setOnAnimationFinishedListener(object : IRemoteCallback.Stub() {
                override fun sendResult(data: Bundle?) {
                    finished.complete(Unit)
                }
            })
            moved = moveTask(options)
            if (moved) {
                // Shell may not emit a completion for a direct reparent. Keep the
                // preview briefly in that case; never hold it indefinitely.
                withTimeoutOrNull(420) { finished.await() }
            } else {
                setOriginalAlpha(1f)
                hidden = false
            }
            view.reveal()
            return moved
        } finally {
            if (hidden && !moved) setOriginalAlpha(1f)
            try {
                windowManager.removeViewImmediate(view)
            } catch (e: IllegalArgumentException) {
                Log.w(TAG, "Fullscreen handoff was already detached", e)
            }
        }
    }

    private fun removeWindowInternal() {
        enterAnimation?.cancel()
        enterAnimation = null
        try {
            composeView?.let { view ->
                if (view.isAttachedToWindow) {
                    windowManager.removeViewImmediate(view)
                }
            }
        } catch (e: Exception) {
            Log.e(TAG, "removeView failed", e)
        }
        composeView = null
    }

    fun removeWindow() = runOnMain {
        removeWindowInternal()
    }

    private fun resolveWindowManager(): WindowManager {
        if (targetDisplayId != Display.DEFAULT_DISPLAY
            && targetDisplayId != Display.INVALID_DISPLAY) {
            val dm = context.getSystemService(DisplayManager::class.java)
            val display = dm?.getDisplay(targetDisplayId)
            if (display != null) {
                val displayContext = context.createWindowContext(
                    display,
                    WindowManager.LayoutParams.TYPE_APPLICATION_OVERLAY,
                    null)
                return displayContext.getSystemService(WindowManager::class.java)
            }
        }
        return context.getSystemService(WindowManager::class.java)
    }
}
