plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

android {
    namespace = "com.ashikamaji.ply"
    compileSdk = 35
    // NDK r27 (LTS).
    ndkVersion = "27.2.12479018"

    defaultConfig {
        applicationId = "com.ashikamaji.ply"
        minSdk = 26
        targetSdk = 35
        // CI passes the commit count on main and "0.3.0 (abc1234)" (DESIGN.md).
        versionCode = (project.findProperty("plyVersionCode") as String?)?.toInt() ?: 1
        versionName = (project.findProperty("plyVersionName") as String?) ?: "0.3.0 (dev)"
        testInstrumentationRunner = "androidx.test.runner.AndroidJUnitRunner"
        ndk {
            // Phones, and the emulator.
            abiFilters += listOf("arm64-v8a", "x86_64")
        }
        externalNativeBuild {
            cmake {
                // The engine optimised in every variant (a debug APK's engine
                // at -O0 would search far slower); libc++ linked in, so
                // libply.so is the only library.
                arguments += listOf("-DCMAKE_BUILD_TYPE=Release", "-DENABLE_SANITIZERS=OFF", "-DANDROID_STL=c++_static")
                targets += "ply"
            }
        }
    }

    buildTypes {
        getByName("debug") {
            // The stack probe (engine/CMakeLists.txt): tests only, never in
            // the release APK.
            externalNativeBuild {
                cmake {
                    arguments += "-DPLY_STACK_PROBE=ON"
                }
            }
        }
    }

    externalNativeBuild {
        cmake {
            // The repository's CMake project: its Android branch builds
            // engine_core and libply.so only (engine/CMakeLists.txt).
            path = file("../../CMakeLists.txt")
            version = "3.22.1"
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
}

dependencies {
    testImplementation("junit:junit:4.13.2")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
    androidTestImplementation("androidx.test:runner:1.6.2")
}
