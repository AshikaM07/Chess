#!/usr/bin/env bash
# The Android app's instrumented tests on the CI emulator (DESIGN.md, "The
# Android app"): the native engine through the bridge (bench 289924 and the
# protocol checks). Prints the test's own lines from Logcat, and the bench
# line to the run's summary.
set -u
cd android
adb logcat -c
./gradlew --no-daemon connectedDebugAndroidTest
status=$?
cd ..
bash tools/android/stack_frames.sh | tee stack-frames.txt
cd android
adb logcat -d -s PlyEngineTest:I | sed 's/^.*PlyEngineTest: //' | tee ../engine-test.txt
{
    echo "### Native engine on the emulator"
    echo '```'
    grep -E "PLYBENCH|PLYSTACK|PROTOCOL OK|^ok " ../engine-test.txt
    echo '```'
    echo "### Frame sizes (bytes, -fstack-usage)"
    echo '```'
    cat ../stack-frames.txt
    echo '```'
} >> "${GITHUB_STEP_SUMMARY:-/dev/null}"
exit $status
