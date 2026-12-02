package com.mokabot.app

import android.content.Intent
import android.net.Uri
import android.os.Build
import android.os.Bundle
import android.provider.OpenableColumns
import android.widget.Toast
import androidx.activity.ComponentActivity

/** A brew file (.mokabot) opened with or shared to the app, waiting to be imported. */
object PendingImport {
    var name: String? = null
    var text: String? = null

    fun take(): Pair<String, String>? {
        val n = name ?: return null
        val t = text ?: return null
        name = null
        text = null
        return n to t
    }

    val waiting: Boolean get() = text != null
}

/**
 * Receives a .mokabot file (opened from a file manager or another app, or
 * shared to MokaBot), keeps it in [PendingImport] and hands over: to the
 * pages when connected (BrowserActivity shows it on the settings page, ready
 * to import), otherwise to the connection screen, after which it is shown.
 * No UI of its own (translucent theme).
 */
class ImportActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val uri = fileUri(intent)
        val text = uri?.let { readText(it) }
        if (uri == null || text == null || !text.trimStart().startsWith("{")) {
            Toast.makeText(this, R.string.import_not_brew, Toast.LENGTH_LONG).show()
            finish()
            return
        }
        PendingImport.name = displayName(uri) ?: "brew.mokabot"
        PendingImport.text = text
        val next = if (Connection.transport != null) {
            // Brings the open pages (and their connection) to the front.
            Intent(this, BrowserActivity::class.java)
                .addFlags(Intent.FLAG_ACTIVITY_NEW_TASK or Intent.FLAG_ACTIVITY_REORDER_TO_FRONT)
        } else {
            Toast.makeText(this, R.string.import_connect_first, Toast.LENGTH_LONG).show()
            Intent(this, MainActivity::class.java).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        }
        startActivity(next)
        finish()
    }

    private fun fileUri(intent: Intent): Uri? = when (intent.action) {
        Intent.ACTION_VIEW -> intent.data
        Intent.ACTION_SEND ->
            if (Build.VERSION.SDK_INT >= 33) intent.getParcelableExtra(Intent.EXTRA_STREAM, Uri::class.java)
            else @Suppress("DEPRECATION") intent.getParcelableExtra<Uri>(Intent.EXTRA_STREAM)
        else -> null
    }

    /** The file's text, or null when it cannot be read or is too large for a brew. */
    private fun readText(uri: Uri): String? = try {
        contentResolver.openInputStream(uri)?.use { input ->
            val bytes = input.readBytes()
            if (bytes.size > MAX_BYTES) null else String(bytes)
        }
    } catch (e: Exception) {
        null
    }

    private fun displayName(uri: Uri): String? = try {
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { cursor ->
            if (cursor.moveToFirst()) cursor.getString(0) else null
        } ?: uri.lastPathSegment
    } catch (e: Exception) {
        uri.lastPathSegment
    }

    companion object {
        // A 15-minute brew is about 40 KB.
        private const val MAX_BYTES = 1 shl 20
    }
}
