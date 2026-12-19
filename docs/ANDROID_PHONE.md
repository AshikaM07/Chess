# Ply for Android: installing and checking it on your phone

Stop point 3 of the Android plan (DESIGN.md, "The Android app"). Every APK
is built and signed by CI; nothing is built on the laptop.

## 1. Get the APK

The newest green run on main has an artifact **ply-android-release**
holding `Ply-0.3.0-<count>.apk` (the signed app) and `.aab` (for the Play
Store later). Either:

- GitHub → the repository → Actions → "WASM and web" → the newest run on
  main with a green tick → Artifacts → **ply-android-release** (a zip:
  unzip it), or
- on the laptop: `gh run download --name ply-android-release --dir ply-apk`

## 2. Install it

**A. Without a cable** (simplest):

1. Copy the `.apk` to the phone (Google Drive, a USB cable as a drive, or
   email it to yourself).
2. On the phone, open it from Files (or Drive). Android asks to allow that
   app to install unknown apps: **Settings → Allow from this source**, then
   back, then **Install**.
3. Play Protect may say the app is unrecognised: **More details → Install
   anyway**. (It is signed with your own key, which Play Protect has never
   seen; this is expected for an app not from the Play Store.)

**B. With adb** (needed for step 4's native bench):

1. Phone: Settings → About phone → tap **Build number** 7 times (developer
   options on). Settings → System → Developer options → **USB debugging**
   on.
2. Connect the cable; on the phone allow the laptop ("Always allow from
   this computer").
3. Laptop: `adb devices` (shows the phone), then
   `adb install -r ply-apk/Ply-0.3.0-<count>.apk`

An update installs over the old version and keeps your saved games (same
key, higher versionCode). Uninstalling deletes them: export first.

## 3. Check it (about 10 minutes)

Write down anything that looks wrong, with a screenshot if you can.

1. **Offline from the first launch:** airplane mode on, then open Ply.
   Home appears; Start game; "Your move." Play a few moves; Ply answers.
   Airplane mode off again. Watch for one thing: a tap on your piece
   right after Ply moves that selects nothing (the emulator test saw this
   once; say whether it happens to you).
2. **Background:** make a move, and while Ply is thinking press Home. Wait
   a few seconds, come back: Ply thinks again and then moves. In a clock
   game the clocks didn't run while you were away.
3. **Rotation:** turn the phone during a game: the game stays as it was.
4. **Back:** from Play, Back goes to Home; Back on Home leaves the app.
5. **Restore:** with a game in progress, swipe Ply away from Recents,
   reopen it, open Play: the game is still there.
6. **Saved and export:** finish or resign a game; Saved lists it; Export
   PGN opens Android's Save as; save it to Downloads; the file opens.
7. **Import:** Analysis → choose that PGN file → Analyse game.
8. **Theme:** Settings → Light, then Dark: the status and navigation bars
   follow.
9. **Links:** About → any link leaving the app opens in your browser.
10. **Icon and splash:** the launcher icon and the opening screen look right.

## 4. Speed: native vs WASM (median of 5 each)

Both run bench five times and show the median nodes/s. The app has two
evals: on its /bench/ page choose **NNUE** (the default, exactly 246993
nodes every run) or **Classic** (exactly 289924) before the runs. The
website's engine is classic only for now (289924).

- **Native (the app):** phone connected with adb (2B), Ply installed:
  `adb shell am start -n com.ashikamaji.ply/.app.MainActivity -d https://appassets.androidplatform.net/bench/`
  then tap **Run bench 5 times**. Keep the phone on the charger, screen on,
  and leave it alone until it finishes (about 30 s).
- **WASM (the website):** Chrome on the phone:
  `https://ply-chess-engine.vercel.app/bench/` → **Run bench 5 times**.

Send me both results (screenshots are fine). The prediction (DESIGN.md):
native 1.5-2.5x faster.

## Android Studio (optional)

Not needed for any of the above. To read the app's code: Android Studio →
Open → the repository's `android/` folder. Building there needs the web
content first (`npm run build:android` in `web/`), which is a full build
of the web app on the laptop: by the project's rules builds happen in CI,
so use the CI APK to install.
