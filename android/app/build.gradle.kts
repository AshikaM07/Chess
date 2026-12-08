import org.gradle.api.file.DirectoryProperty
import org.gradle.api.file.FileSystemOperations
import javax.inject.Inject

plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.android")
}

/**
 * The app's web content (DESIGN.md, "The app itself"): web/out-android, made
 * by `npm run build:android` in web/, copied into the APK under assets/web/.
 */
abstract class PlyWebAssets : DefaultTask() {
    @get:Internal
    abstract val webDir: DirectoryProperty

    @get:InputFiles
    @get:PathSensitive(PathSensitivity.RELATIVE)
    val webFiles: FileTree
        get() = webDir.asFileTree

    @get:OutputDirectory
    abstract val outputDir: DirectoryProperty

    @get:Inject
    abstract val fs: FileSystemOperations

    @TaskAction
    fun copy() {
        val src = webDir.get().asFile
        if (!src.resolve("index.html").isFile || !src.resolve("play/index.html").isFile) {
            throw GradleException("The app's web content is missing: run `npm run build:android` in web/ first (it writes ${src.path}).")
        }
        fs.sync {
            from(src)
            into(outputDir.dir("web"))
        }
    }
}

val plyWebAssets = tasks.register<PlyWebAssets>("plyWebAssets") {
    webDir.set(rootProject.layout.projectDirectory.dir("../web/out-android"))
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
        // Each test class in its own process, with the app's data cleared: the
        // engine is one per process (libply.so's state), and the app test
        // starts as a first launch.
        testInstrumentationRunnerArguments["clearPackageData"] = "true"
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

    // The release key (DESIGN.md, "Build, signing, releases"): only in CI,
    // from GitHub secrets, written to a temporary file for the build. Without
    // it (a fork, a pull request, a local build) the release is unsigned.
    val keystore = System.getenv("PLY_KEYSTORE_FILE")?.takeIf { file(it).isFile }
    if (keystore != null) {
        signingConfigs {
            create("release") {
                storeFile = file(keystore)
                storeType = "pkcs12"
                storePassword = System.getenv("PLY_KEYSTORE_PASSWORD")
                // Not a secret: as a GitHub secret, every "ply" in the logs was masked.
                keyAlias = "ply"
                keyPassword = System.getenv("PLY_KEYSTORE_PASSWORD")
            }
        }
    }

    buildTypes {
        getByName("release") {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"), "proguard-rules.pro")
            signingConfig = signingConfigs.findByName("release")
        }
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

    testOptions {
        execution = "ANDROIDX_TEST_ORCHESTRATOR"
    }

    buildFeatures {
        buildConfig = true
    }

    // aapt's default asset ignore pattern, less "<dir>_*": it dropped every
    // folder starting with "_", so Next's _next/ (all the page's scripts and
    // CSS) was missing from the APK and no page could run (run 48064518083:
    // 37 of the export's files in the APK, the scripts 404).
    androidResources {
        ignoreAssetsPattern = "!.svn:!.git:!.ds_store:!*.scc:.*:!CVS:!thumbs.db:!picasa.ini:!*~"
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    kotlinOptions {
        jvmTarget = "17"
    }
}

androidComponents {
    onVariants { variant ->
        variant.sources.assets?.addGeneratedSourceDirectory(plyWebAssets, PlyWebAssets::outputDir)
    }
}

dependencies {
    implementation("androidx.activity:activity-ktx:1.9.3")
    implementation("androidx.core:core-ktx:1.13.1")
    implementation("androidx.core:core-splashscreen:1.0.1")
    implementation("androidx.webkit:webkit:1.12.1")
    testImplementation("junit:junit:4.13.2")
    // The real org.json for the JVM tests (android.jar's is a stub).
    testImplementation("org.json:json:20240303")
    androidTestImplementation("androidx.test.ext:junit:1.2.1")
    androidTestImplementation("androidx.test:runner:1.6.2")
    androidTestImplementation("androidx.test:rules:1.6.1")
    androidTestImplementation("androidx.test.espresso:espresso-core:3.6.1")
    androidTestImplementation("androidx.test.espresso:espresso-web:3.6.1")
    androidTestUtil("androidx.test:orchestrator:1.5.1")
}
