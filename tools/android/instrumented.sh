#!/usr/bin/env bash
# The Android app's instrumented tests on the CI emulator (DESIGN.md, "The
# Android app"): the native engine through the bridge (bench 246993 with the default nnue, 289924 with classic, and the
# protocol checks) and the app itself (AppTest). Prints the tests' own lines
# from Logcat, and the key lines to the run's summary.
set -u
cd android
adb logcat -c
# The app test needs its window to have focus: screen on, unlocked, no
# system dialog in front (run 48008571423: no focus).
adb shell input keyevent KEYCODE_WAKEUP
adb shell wm dismiss-keyguard
adb shell svc power stayon true
adb shell am broadcast -a android.intent.action.CLOSE_SYSTEM_DIALOGS > /dev/null
adb shell dumpsys window | grep -E "mCurrentFocus|mFocusedApp" || true
# The engine's tests first (about 5 minutes), then the app's: a freshly
# booted emulator is busy (Play services, package scans, input devices
# reconfigured), which stalled the page and recreated the activity in run
# 48069270326.
P=-Pandroid.testInstrumentationRunnerArguments.class
./gradlew --no-daemon connectedDebugAndroidTest $P=com.ashikamaji.ply.engine.NativeEngineProtocolTest
status=$?
./gradlew --no-daemon connectedDebugAndroidTest $P=com.ashikamaji.ply.app.AppTest || status=1
cd ..
bash tools/android/stack_frames.sh | tee stack-frames.txt
cd android
adb logcat -d -s PlyEngineTest:I PlyAppTest:I | sed -E 's/^.*Ply(Engine|App)Test: //' | tee ../engine-test.txt
echo "--- the app's page (debug build: navigations, loads, console warnings)"
adb logcat -d -s PlyPage:I Ply:* | tail -80
{
    echo "### Native engine and the app on the emulator"
    echo '```'
    grep -E "PLYBENCH|PLYAPPBENCH|PLYSTACK|PROTOCOL OK|APP OK|SLOW|FAIL|^ok " ../engine-test.txt
    echo '```'
    echo "### Frame sizes (bytes, -fstack-usage)"
    echo '```'
    cat ../stack-frames.txt
    echo '```'
} >> "${GITHUB_STEP_SUMMARY:-/dev/null}"
exit $status
