// Ply for Android (DESIGN.md, "The Android app"): the web UI in a WebView,
// the engine native (libply.so, built from ../engine with the NDK).
pluginManagement {
    repositories {
        google()
        mavenCentral()
        gradlePluginPortal()
    }
}
dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google()
        mavenCentral()
    }
}
rootProject.name = "Ply"
include(":app")
