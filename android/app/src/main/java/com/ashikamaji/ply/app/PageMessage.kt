package com.ashikamaji.ply.app

import org.json.JSONObject

/**
 * A message from the page (web/lib/native.ts; DESIGN.md has the table): a
 * string whose first word says what it is. Pure, so the JVM tests read every
 * kind.
 */
sealed class PageMessage {
    /** One UCI line for the engine. */
    data class Uci(val line: String) : PageMessage()

    /** Save as: `save <id> {"name","type","text"}`. */
    data class Save(val id: String, val name: String, val type: String, val text: String) : PageMessage()

    /** The page is listening (once per page load). */
    data object Hello : PageMessage()

    /** The theme the page shows, for the system bars. */
    data class Theme(val dark: Boolean) : PageMessage()

    /** Anything else (a newer page, or nonsense): ignored. */
    data class Unknown(val text: String) : PageMessage()

    companion object {
        fun parse(message: String): PageMessage {
            val space = message.indexOf(' ')
            val kind = if (space < 0) message else message.substring(0, space)
            val rest = if (space < 0) "" else message.substring(space + 1)
            return when (kind) {
                // One line only: a newline would let the page send two commands as one.
                "uci" -> if (rest.isNotBlank() && '\n' !in rest && '\r' !in rest) Uci(rest) else Unknown(message)
                "hello" -> Hello
                "theme" -> when (rest) {
                    "dark" -> Theme(true)
                    "light" -> Theme(false)
                    else -> Unknown(message)
                }
                "save" -> parseSave(rest) ?: Unknown(message)
                else -> Unknown(message)
            }
        }

        private fun parseSave(rest: String): Save? {
            val space = rest.indexOf(' ')
            if (space <= 0) return null
            val id = rest.substring(0, space)
            if (!id.all { it.isLetterOrDigit() }) return null
            return try {
                val o = JSONObject(rest.substring(space + 1))
                Save(id, safeName(o.optString("name")), o.optString("type").ifBlank { "text/plain" }, o.getString("text"))
            } catch (e: Exception) {
                null
            }
        }

        /** A file name for Save as: no folders, no control characters, never empty. */
        fun safeName(name: String): String {
            val cleaned = name.substringAfterLast('/').substringAfterLast('\\').filter { it >= ' ' }.trim()
            return cleaned.ifEmpty { "ply.pgn" }.take(120)
        }
    }
}
