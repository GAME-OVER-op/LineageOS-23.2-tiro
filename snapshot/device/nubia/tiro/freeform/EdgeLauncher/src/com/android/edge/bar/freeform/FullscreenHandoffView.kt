/* SPDX-License-Identifier: Apache-2.0 */
package com.android.edge.bar.freeform

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.animation.ValueAnimator
import android.content.Context
import android.content.res.Configuration
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.view.View
import android.view.animation.PathInterpolator
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.coroutines.resume
import kotlin.math.roundToInt

/** Expands only a card and icon. Never reads or scales pixels from the guest display. */
internal class FullscreenHandoffView(
    context: Context,
    private val source: Rect,
    private val icon: Bitmap?,
) : View(context) {
    private val location = IntArray(2)
    private val frame = RectF()
    private val iconBounds = RectF()
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val background = context.getColor(
        if ((resources.configuration.uiMode and Configuration.UI_MODE_NIGHT_MASK) ==
            Configuration.UI_MODE_NIGHT_YES) android.R.color.system_neutral1_900
        else android.R.color.system_neutral1_50
    )
    private val density = resources.displayMetrics.density
    private var expansion = 0f
    private var cover = 0f

    override fun onDraw(canvas: Canvas) {
        getLocationOnScreen(location)
        fun lerp(start: Float, end: Float) = start + (end - start) * expansion
        frame.set(
            lerp((source.left - location[0]).toFloat(), 0f),
            lerp((source.top - location[1]).toFloat(), 0f),
            lerp((source.right - location[0]).toFloat(), width.toFloat()),
            lerp((source.bottom - location[1]).toFloat(), height.toFloat()),
        )
        val opacity = (cover * 255f).roundToInt()
        val radius = lerp(16f * density, 0f)
        paint.color = background
        paint.alpha = opacity
        canvas.drawRoundRect(frame, radius, radius, paint)

        icon?.let {
            val half = minOf(lerp(48f, 64f) * density, frame.width(), frame.height()) / 2f
            if (half <= 0f) return
            iconBounds.set(frame.centerX() - half, frame.centerY() - half,
                frame.centerX() + half, frame.centerY() + half)
            paint.color = Color.WHITE
            paint.alpha = opacity
            canvas.drawBitmap(it, null, iconBounds, paint)
        }
    }

    /** Wait for HWUI to submit the opaque handoff window before hiding the old overlay. */
    suspend fun awaitCoverFrame(): Boolean = withTimeoutOrNull(180L) {
        if (!isAttachedToWindow || !isHardwareAccelerated) return@withTimeoutOrNull false
        suspendCancellableCoroutine { ready ->
            val observer = viewTreeObserver
            val callback = Runnable { if (ready.isActive) ready.resume(true) }
            observer.registerFrameCommitCallback(callback)
            ready.invokeOnCancellation {
                if (observer.isAlive) observer.unregisterFrameCommitCallback(callback)
            }
            invalidate()
        }
    } ?: false

    suspend fun expand() = animate(300L) {
        // Cover the live app first, then start moving the edges. Keep the old app at its
        // original size underneath until the expanded card has a submitted frame.
        cover = (it * 4f).coerceAtMost(1f)
        expansion = ((it - 0.25f) / 0.75f).coerceIn(0f, 1f)
        invalidate()
    }

    suspend fun reveal() = animate(160L) { alpha = 1f - it }

    private suspend fun animate(durationMs: Long, update: (Float) -> Unit) =
        suspendCancellableCoroutine<Unit> { done ->
            val animator = ValueAnimator.ofFloat(0f, 1f).apply {
                duration = durationMs
                interpolator = PathInterpolator(0.2f, 0f, 0.15f, 1f)
                addUpdateListener { update(it.animatedValue as Float) }
                addListener(object : AnimatorListenerAdapter() {
                    override fun onAnimationEnd(animation: Animator) {
                        if (done.isActive) done.resume(Unit)
                    }
                })
            }
            done.invokeOnCancellation { animator.cancel() }
            animator.start()
        }
}
