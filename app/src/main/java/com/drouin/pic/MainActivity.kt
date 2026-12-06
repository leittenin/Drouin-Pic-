package com.drouin.pic

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.setContent
import androidx.activity.viewModels
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.drouin.pic.ui.CanvasScreen
import com.drouin.pic.ui.GalleryScreen

class MainActivity : ComponentActivity() {
    private val vm: CanvasViewModel by viewModels()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        WindowCompat.setDecorFitsSystemWindows(window, false)
        val insets = WindowInsetsControllerCompat(window, window.decorView)
        insets.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
        setContent {
            val engine by vm.engine.collectAsState()
            var immersive by rememberSaveable { mutableStateOf(false) }
            if (engine == null) {
                GalleryScreen(vm)
            } else {
                // Back from the canvas: save and return to the gallery.
                BackHandler {
                    if (immersive) { immersive = false; insets.show(WindowInsetsCompat.Type.systemBars()) }
                    else vm.closeProject()
                }
                CanvasScreen(vm, immersive) { on ->
                    immersive = on
                    if (on) insets.hide(WindowInsetsCompat.Type.systemBars())
                    else insets.show(WindowInsetsCompat.Type.systemBars())
                }
            }
        }
    }

    override fun onStop() {
        super.onStop()
        vm.saveNow()
    }
}
