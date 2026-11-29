/* SPDX-License-Identifier: Apache-2.0 */
package com.android.edge.bar.freeform

import android.animation.Animator
import android.animation.AnimatorListenerAdapter
import android.animation.ValueAnimator
import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Color
import android.graphics.Paint
import android.graphics.Rect
import android.graphics.RectF
import android.view.View
import android.view.animation.PathInterpolator
import com.android.edge.bar.freeform.domain.FreeformConstants.BUBBLE_ICON_SIZE_DP
import kotlinx.coroutines.suspendCancellableCoroutine
import kotlinx.coroutines.withTimeoutOrNull
import kotlin.coroutines.resume

/** A display-sized canvas, so scaling is not clipped to the old overlay window. */
internal class FullscreenHandoffView(
    context: Context,
    private val source: Rect,
    private val preview: Bitmap?,
    private val icon: Bitmap?,
    private val bubble: Boolean,
) : View(context) {
    private val location = IntArray(2)
    private val frame = RectF()
    private val image = RectF()
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
    private val background = context.getColor(android.R.color.system_neutral1_900)
    private val density = resources.displayMetrics.density
    private var expansion = 0f

    override fun onDraw(canvas: Canvas) {
        getLocationOnScreen(location)
        fun lerp(start: Float, end: Float) = start + (end - start) * expansion
        frame.set(
            lerp((source.left - location[0]).toFloat(), 0f),
            lerp((source.top - location[1]).toFloat(), 0f),
            lerp((source.right - location[0]).toFloat(), width.toFloat()),
            lerp((source.bottom - location[1]).toFloat(), height.toFloat()),
        )
        val radius = if (bubble) minOf(source.width(), source.height()) / 2f else 0f
        // Without a capturable frame, reveal the placeholder gradually over the
        // still-live overlay instead of replacing the app with a solid card at t=0.
        val opaque = preview != null
        val opacity = if (opaque) 255 else (255f * (expansion * 4f).coerceAtMost(1f)).toInt()
        paint.color = background
        paint.alpha = opacity
        canvas.drawRoundRect(frame, lerp(radius, 0f), lerp(radius, 0f), paint)

        paint.color = Color.WHITE
        paint.alpha = opacity
        if (preview != null) {
            // Fit rather than stretch when the full-screen aspect ratio is different.
            val scale = minOf(frame.width() / preview.width, frame.height() / preview.height)
            val halfWidth = preview.width * scale / 2f
            val halfHeight = preview.height * scale / 2f
            image.set(frame.centerX() - halfWidth, frame.centerY() - halfHeight,
                frame.centerX() + halfWidth, frame.centerY() + halfHeight)
            canvas.drawBitmap(preview, null, image, paint)
        } else if (icon != null) {
            val iconSize = lerp(BUBBLE_ICON_SIZE_DP * density, 68f * density)
                .coerceAtMost(minOf(frame.width(), frame.height()))
            val half = iconSize / 2f
            image.set(frame.centerX() - half, frame.centerY() - half,
                frame.centerX() + half, frame.centerY() + half)
            canvas.drawBitmap(icon, null, image, paint)
        }
    }

    suspend fun awaitFrame(): Boolean = withTimeoutOrNull(180) {
        suspendCancellableCoroutine { ready ->
            val observer = viewTreeObserver
            val callback = Runnable { if (ready.isActive) ready.resume(true) }
            observer.registerFrameCommitCallback(callback)
            ready.invokeOnCancellation {
                val current = viewTreeObserver
                if (current.isAlive) current.unregisterFrameCommitCallback(callback)
            }
            invalidate()
        }
    } ?: false

    suspend fun expand() = animate(330) {
        expansion = it
        invalidate()
    }

    suspend fun reveal() = animate(145) { alpha = 1f - it }

    private suspend fun animate(durationMs: Long, update: (Float) -> Unit) =
        suspendCancellableCoroutine<Unit> { done ->
            val animator = ValueAnimator.ofFloat(0f, 1f).apply {
                duration = durationMs
                interpolator = PathInterpolator(0.20f, 0.0f, 0.15f, 1f)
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
