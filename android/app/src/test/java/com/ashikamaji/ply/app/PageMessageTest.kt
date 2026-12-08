package com.ashikamaji.ply.app

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test

/** The page's messages (web/lib/native.ts; DESIGN.md has the table). */
class PageMessageTest {
    @Test fun uci() {
        assertEquals(PageMessage.Uci("go depth 5 movetime 1500"), PageMessage.parse("uci go depth 5 movetime 1500"))
        assertEquals(PageMessage.Uci("position startpos moves e2e4"), PageMessage.parse("uci position startpos moves e2e4"))
    }

    @Test fun uciIsOneLineOnly() {
        assertTrue(PageMessage.parse("uci stop\nquit") is PageMessage.Unknown)
        assertTrue(PageMessage.parse("uci isready\r") is PageMessage.Unknown)
        assertTrue(PageMessage.parse("uci") is PageMessage.Unknown)
        assertTrue(PageMessage.parse("uci   ") is PageMessage.Unknown)
    }

    @Test fun hello() = assertEquals(PageMessage.Hello, PageMessage.parse("hello"))

    @Test fun theme() {
        assertEquals(PageMessage.Theme(true), PageMessage.parse("theme dark"))
        assertEquals(PageMessage.Theme(false), PageMessage.parse("theme light"))
        assertTrue(PageMessage.parse("theme sepia") is PageMessage.Unknown)
    }

    @Test fun save() {
        val m = PageMessage.parse("""save 3 {"name":"ply-2026-12-08.pgn","type":"application/x-chess-pgn","text":"[Event \"x\"]\n\n1. e4 *"}""")
        assertEquals(PageMessage.Save("3", "ply-2026-12-08.pgn", "application/x-chess-pgn", "[Event \"x\"]\n\n1. e4 *"), m)
    }

    @Test fun saveWithoutTypeIsText() {
        val m = PageMessage.parse("""save 1 {"name":"a.pgn","text":"1. d4 *"}""") as PageMessage.Save
        assertEquals("text/plain", m.type)
    }

    @Test fun badSaves() {
        assertTrue(PageMessage.parse("save") is PageMessage.Unknown)
        assertTrue(PageMessage.parse("save 1") is PageMessage.Unknown)
        assertTrue(PageMessage.parse("save 1 {not json") is PageMessage.Unknown)
        assertTrue(PageMessage.parse("""save 1 {"name":"a.pgn"}""") is PageMessage.Unknown)  // no text
        assertTrue(PageMessage.parse("""save 1;x {"name":"a","text":""}""") is PageMessage.Unknown)  // id not a word
    }

    @Test fun fileNamesStayNames() {
        assertEquals("evil.pgn", PageMessage.safeName("../../evil.pgn"))
        assertEquals("b.pgn", PageMessage.safeName("a\\b.pgn"))
        assertEquals("ab.pgn", PageMessage.safeName("a\u0000b.pgn"))
        assertEquals("ply.pgn", PageMessage.safeName(""))
        assertEquals("ply.pgn", PageMessage.safeName("folder/"))
        assertEquals(120, PageMessage.safeName("x".repeat(300)).length)
    }

    @Test fun unknownKinds() {
        assertEquals(PageMessage.Unknown("open https://example.com"), PageMessage.parse("open https://example.com"))
        assertTrue(PageMessage.parse("") is PageMessage.Unknown)
    }
}
