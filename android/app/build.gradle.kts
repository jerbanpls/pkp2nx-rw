plugins {
    id("com.android.application")
    id("org.jetbrains.kotlin.plugin.compose")
}

// What scripts/build-phone-tools.sh made.
val tools: String = providers.gradleProperty("phoneTools").getOrElse("../external/phone/out")
val toolsFolder: File = rootProject.file(tools)

// The version is the project's own (include/o2n/version.h). PKP1.5 becomes 105000099, and PKP1.5-pre1
// 105000001, so that each one installs over the one before.
val version: String = Regex("O2N_VERSION \"PKP([^\"]+)\"").find(rootProject.file("../include/o2n/version.h").readText())!!.groupValues[1]
val versionNumber: Int = Regex("""(\d+)\.(\d+)(?:\.(\d+))?(?:\.(\d+))?(?:-pre(\d+))?""").matchEntire(version)!!.groupValues.drop(1)
    .map { it.toIntOrNull() }.let { (major, minor, patch, fix, pre) ->
        ((major!! * 100 + minor!!) * 100 + (patch ?: 0)) * 10_000 + (fix ?: 0) * 100 + (pre ?: 99)
    }

android {
    namespace = "com.pkp2nx.app"
    compileSdk = 36

    defaultConfig {
        applicationId = "com.pkp2nx.app"
        minSdk = 30
        targetSdk = 36
        versionCode = versionNumber
        versionName = "PKP$version"
        ndk { abiFilters += "arm64-v8a" }
    }
    buildTypes {
        release {
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
        }
    }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    buildFeatures { compose = true }
    sourceSets["main"].jniLibs.directories += toolsFolder.resolve("jniLibs").path
    sourceSets["main"].assets.directories += toolsFolder.resolve("assets").path
    // The tools are programs. Android starts them only from the folder it unpacks libraries to.
    packaging { jniLibs { useLegacyPackaging = true } }
    lint {
        abortOnError = true
        warningsAsErrors = false
    }
}

dependencies {
    implementation(platform("androidx.compose:compose-bom:2025.10.01"))
    implementation("androidx.compose.material3:material3")
    implementation("androidx.activity:activity-compose:1.11.0")
    implementation("androidx.core:core-ktx:1.17.0")
    implementation("androidx.lifecycle:lifecycle-runtime-compose:2.9.4")
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20240303")
}
