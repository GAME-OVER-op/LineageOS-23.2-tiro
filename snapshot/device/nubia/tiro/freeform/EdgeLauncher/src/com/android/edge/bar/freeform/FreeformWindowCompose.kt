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

import android.content.Context
import android.app.Activity
import android.view.Display
import android.util.Log
import android.view.SurfaceHolder
import com.android.edge.bar.freeform.presentation.FreeformStateManager
import androidx.compose.foundation.isSystemInDarkTheme
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.dynamicDarkColorScheme
import androidx.compose.material3.dynamicLightColorScheme
import androidx.compose.runtime.*
import androidx.compose.ui.platform.ComposeView
import kotlin.math.roundToInt
import androidx.lifecycle.*
import com.android.edge.bar.freeform.presentation.FreeformWindowContent
import com.android.edge.bar.freeform.presentation.FreeformWindowViewModel
import com.android.edge.bar.lifecycle.repeatWhenAttached

class FreeformWindowCompose(
    private val context: Context,
    private val packageName: String,
    private val activityName: String,
    private val userId: Int,
    private val taskId: Int = -1,
    val desktopMode: Boolean = false,
    private val targetDisplayId: Int = Display.DEFAULT_DISPLAY,
) : SurfaceHolder.Callback {

    companion object {
        private const val TAG = "FreeformWindowCompose"
    }

    private var destroyed = false
    private var fullscreenRequested = false
    private val fullscreenResults = mutableListOf<(Boolean) -> Unit>()

    private val windowController = WindowController(context, packageName, targetDisplayId)

    private val viewModel = FreeformWindowViewModel(
        context = context,
        packageName = packageName,
        activityName = activityName,
        userId = userId,
        taskId = taskId,
        desktopMode = desktopMode,
        onWindowDead = { destroy("App killed externally") },
    )

    val stateManager: FreeformStateManager get() = viewModel.stateManager

    init {
        viewModel.register(this)
        createFreeformView()
    }

    private fun createFreeformView() {
        val state = viewModel.windowState.value
        windowController.initWindowParams(state.width, state.height, state.x.roundToInt(), state.y.roundToInt())

        val composeView = ComposeView(context).apply {
            repeatWhenAttached {
                repeatOnLifecycle(Lifecycle.State.STARTED) {
                    setContent {
                        FreeformApp()
                    }
                }
            }
        }

        viewModel.overlayView = composeView

        windowController.createWindow(composeView) { success ->
            if (!success) {
                Log.e(TAG, "Failed to create freeform window")
                destroy("Failed to attach overlay")
            }
        }
    }

    @Composable
    private fun FreeformApp() {
        val isDark = isSystemInDarkTheme()
        val colorScheme = if (isDark) dynamicDarkColorScheme(context) else dynamicLightColorScheme(context)
        
        LaunchedEffect(Unit) {
            viewModel.stateManager.loadAppIcon()
        }

        MaterialTheme(colorScheme = colorScheme) {
            FreeformWindowContent(
                stateManager = viewModel.stateManager,
                stateFlow = viewModel.windowState,
                freeformWindowManager = viewModel.freeformWindowManager,
                density = viewModel.density,
                scope = viewModel.scope,
                onCloseAndKill = { closeWindow() },
                onBack = { viewModel.onBackPress() },
                onBringToFront = { bringToFront() },
                onMaximizeFullscreen = { requestFullscreen() },
                onUpdateWindowLayout = { x, y, w, h -> windowController.updateLayout(x.roundToInt(), y.roundToInt(), w, h) },
                onSetupSurfaceView = viewModel::setupSurfaceView,
                surfaceCallback = this@FreeformWindowCompose,
                inputInjector = viewModel.inputInjector
            )
        }
    }

    fun bringToFront() {
        windowController.bringToFront()
    }

    fun bringToBack() {
        windowController.bringToBack()
    }

    fun onOutsideTouch() {
        windowController.onOutsideTouch()
    }

    private fun closeWindow() {
        if (fullscreenRequested) return
        destroy("User closed freeform window")
    }

    override fun surfaceCreated(holder: SurfaceHolder) {
        if (destroyed) return
        viewModel.onSurfaceAvailable(holder.surface) { displayId ->
            Log.i(TAG, "Display ready: $displayId")
        }
    }

    override fun surfaceChanged(holder: SurfaceHolder, format: Int, width: Int, height: Int) {
        if (!destroyed) viewModel.onHolderChanged(width, height)
    }

    override fun surfaceDestroyed(holder: SurfaceHolder) {
        if (!destroyed) destroy("App surface detached")
    }

    fun requestFocus() {
        windowController.requestFocus()
    }

    fun destroy(reason: String) {
        if (destroyed) return
        destroyed = true
        Log.i(TAG, "destroy called: $reason")

        windowController.destroy(reason) {
            finishDestroy()
        }
    }

    fun requestFullscreen(onResult: (Boolean) -> Unit = {}): Boolean {
        if (destroyed) return false
        fullscreenResults.add(onResult)
        if (fullscreenRequested) return true
        fullscreenRequested = true
        val started = viewModel.launchFullscreen(windowController) { success ->
            fullscreenRequested = false
            if (success && !destroyed) {
                destroyed = true
                windowController.removeWindow()
                finishDestroy()
            }
            val results = fullscreenResults.toList()
            fullscreenResults.clear()
            results.forEach { it(success) }
        }
        if (!started) {
            fullscreenRequested = false
            fullscreenResults.clear()
        }
        return started
    }

    /** Let Launcher handle its own intent once the old overlay and display are gone. */
    fun onLauncherOpen(user: Int, onResult: (Int) -> Unit): Boolean {
        if (user != userId) return false
        if (fullscreenRequested && !destroyed) return requestFullscreen { moved ->
            onResult(if (moved) Activity.RESULT_OK else Activity.RESULT_FIRST_USER)
        }
        if (released) return false
        afterRelease.add { ok -> onResult(if (ok) Activity.RESULT_CANCELED else Activity.RESULT_FIRST_USER) }
        if (!destroyed) {
            destroyed = true
            windowController.removeWindow()
            finishDestroy()
        }
        return true
    }

    fun onHostedTaskRemoved(task: Int) {
        if (!destroyed && !fullscreenRequested) viewModel.onHostedTaskRemoved(task)
    }

    fun isHostedTask(task: Int, user: Int): Boolean =
        userId == user && viewModel.hostedTaskId == task

    fun onHostedTaskMovedToFullscreen() {
        if (destroyed || fullscreenRequested) return
        destroyed = true
        windowController.removeWindow()
        finishDestroy()
    }

    private var released = false
    private val afterRelease = mutableListOf<(Boolean) -> Unit>()

    private fun finishDestroy() {
        viewModel.destroy { ok ->
            released = true
            viewModel.freeformWindowManager.unregisterWindow(packageName, this)
            afterRelease.forEach { it(ok) }
            afterRelease.clear()
        }
    }
}
