package app.midnight.player

import android.Manifest
import android.os.Build
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.SystemBarStyle
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.activity.result.contract.ActivityResultContracts
import app.midnight.player.data.Library
import app.midnight.player.playback.PlayerConnection
import app.midnight.player.ui.App
import app.midnight.player.ui.MidnightTheme

class MainActivity : ComponentActivity() {
    private lateinit var player: PlayerConnection

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge(SystemBarStyle.dark(0), SystemBarStyle.dark(0))
        val library = Library.get(this)
        player = PlayerConnection(this)
        player.connect()
        // Rescan on every app start so new songs show up without a tap
        if (savedInstanceState == null) {
            library.newMixes()   // the process may have outlived the last screen, so the seed would be the old one
            library.scanNow()
        }
        if (Build.VERSION.SDK_INT >= 33) {
            registerForActivityResult(ActivityResultContracts.RequestPermission()) {}.launch(Manifest.permission.POST_NOTIFICATIONS)
        }
        setContent { MidnightTheme { App(library, player) } }
    }

    override fun onResume() {
        super.onResume()
        Library.get(this).checkFolderAccess()
    }

    override fun onStart() {
        super.onStart()
        player.setVisible(true)
    }

    override fun onStop() {
        player.setVisible(false)
        super.onStop()
    }

    override fun onDestroy() {
        player.release()
        super.onDestroy()
    }
}
