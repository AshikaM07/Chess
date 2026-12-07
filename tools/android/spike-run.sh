#!/usr/bin/env bash
# The WebView threads spike on an emulator (CI; DESIGN.md, "The Android app"):
# installs the spike APK, opens it, and prints both variants' results from
# Logcat (tag PlySpike). Reports; never fails the build on the answer itself.
set -u
APK=android-spike/app/build/outputs/apk/debug/app-debug.apk
adb install -r "$APK"
adb logcat -c
adb shell am start -W -n com.ashikamaji.ply.spike/.MainActivity
for i in $(seq 1 200); do
    if adb logcat -d -s PlySpike:I | grep -q "PLYSPIKE DONE"; then break; fi
    sleep 3
done
echo "== WebView package"
adb shell dumpsys package com.google.android.webview | grep -m1 versionName || true
adb shell dumpsys package com.android.webview | grep -m1 versionName || true
echo "== Results"
adb logcat -d -s PlySpike:I | grep -E "PLYSPIKE|error|Error" | sed 's/^.*PlySpike: //' | tee spike-result.txt
{
    echo "### WebView threads spike (emulator)"
    echo '```'
    cat spike-result.txt
    echo '```'
} >> "${GITHUB_STEP_SUMMARY:-/dev/null}"
exit 0
