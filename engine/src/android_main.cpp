// The Android front end (DESIGN.md, "The Android app"): the same UCI handler
// as the native binary and the WebAssembly build, driven through JNI by the
// app's engine bridge (android/, NativeEngine.kt) one command line at a time.
//
// Output: the engine writes to std::cout from two threads (the command
// thread's replies, the search thread's info and bestmove lines). std::cout
// gets a stream buffer that collects each thread's characters on their own
// until a newline, then queues the whole line, so lines from the two threads
// can't interleave even when one is written in pieces. Kotlin takes lines
// with nativeNextLine(), which blocks until one is ready: the engine's
// threads never call into Java.
#include <jni.h>

#include <condition_variable>
#include <deque>
#include <iostream>
#include <mutex>
#include <streambuf>
#include <string>

#include "uci.h"

namespace {

std::mutex g_mutex;
std::condition_variable g_ready;
std::deque<std::string> g_lines;
bool g_closed = false;

void emit(std::string line) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_lines.push_back(std::move(line));
    }
    g_ready.notify_one();
}

// Each thread's line so far, one per stream.
thread_local std::string t_out;
thread_local std::string t_err;
std::string &outLine() { return t_out; }
std::string &errLine() { return t_err; }

class LineBuffer : public std::streambuf {
public:
    // stderr lines get the prefix the web app's worker gives them.
    LineBuffer(const char *prefix, std::string &(*pending)()) : prefix_(prefix), pending_(pending) {}

protected:
    int_type overflow(int_type c) override {
        if (traits_type::eq_int_type(c, traits_type::eof())) return traits_type::not_eof(c);
        put(traits_type::to_char_type(c));
        return c;
    }
    std::streamsize xsputn(const char *s, std::streamsize n) override {
        for (std::streamsize i = 0; i < n; ++i) put(s[i]);
        return n;
    }
    int sync() override { return 0; }

private:
    void put(char c) {
        std::string &line = pending_();
        if (c == '\n') {
            emit(prefix_ + line);
            line.clear();
        } else if (c != '\r') {
            line.push_back(c);
        }
    }
    std::string prefix_;
    std::string &(*pending_)();
};

LineBuffer g_out("", outLine);
LineBuffer g_err("info string stderr ", errLine);
bool g_started = false;

std::string toString(JNIEnv *env, jstring s) {
    const char *chars = env->GetStringUTFChars(s, nullptr);
    std::string out = chars ? chars : "";
    if (chars) env->ReleaseStringUTFChars(s, chars);
    return out;
}

}  // namespace

extern "C" {

// Once, before any command: output to the line queue, then the engine's state.
JNIEXPORT void JNICALL Java_com_ashikamaji_ply_engine_NativeEngine_nativeInit(JNIEnv *, jclass) {
    if (g_started) return;
    g_started = true;
    std::cout.rdbuf(&g_out);
    std::cerr.rdbuf(&g_err);
    UCI::init();
}

// One UCI command line. Returns false after "quit", true otherwise. "go"
// returns at once: the search runs on its own thread, as natively.
JNIEXPORT jboolean JNICALL Java_com_ashikamaji_ply_engine_NativeEngine_nativeCommand(JNIEnv *env, jclass, jstring line) {
    return UCI::handle(toString(env, line)) ? JNI_TRUE : JNI_FALSE;
}

// The next output line, waiting for one; null once closed and empty.
JNIEXPORT jstring JNICALL Java_com_ashikamaji_ply_engine_NativeEngine_nativeNextLine(JNIEnv *env, jclass) {
    std::string line;
    {
        std::unique_lock<std::mutex> lock(g_mutex);
        g_ready.wait(lock, [] { return !g_lines.empty() || g_closed; });
        if (g_lines.empty()) return nullptr;
        line = std::move(g_lines.front());
        g_lines.pop_front();
    }
    // Engine output is ASCII, so modified UTF-8 is the same bytes.
    return env->NewStringUTF(line.c_str());
}

// Wakes the reader for good (the app is closing).
JNIEXPORT void JNICALL Java_com_ashikamaji_ply_engine_NativeEngine_nativeClose(JNIEnv *, jclass) {
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        g_closed = true;
    }
    g_ready.notify_all();
}

}  // extern "C"
