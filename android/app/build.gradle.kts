plugins {
    id("com.android.application")
}

val signing = listOf("KEYSTORE_PATH", "KEYSTORE_PASSWORD", "KEY_ALIAS", "KEY_PASSWORD")
    .map { System.getenv(it)?.takeIf(String::isNotBlank) }

val appVersion = providers.gradleProperty("appVersion").getOrElse("0.2.0") // -PappVersion: an older one, to try out the update

android {
    namespace = "app.icheiptv"
    compileSdk = 37
    defaultConfig {
        applicationId = "app.icheiptv"
        minSdk = 23
        targetSdk = 36
        versionName = appVersion
        versionCode = appVersion.split('.').fold(0) { code, part -> code * 100 + part.toInt() } // 0.2.0 -> 200
    }
    buildFeatures { buildConfig = true }
    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
    // The catalogue of playlists is shared with the desktop program.
    sourceSets["main"].assets.directories.add("../../catalog")
    if (signing.all { it != null }) {
        signingConfigs.create("release") {
            storeFile = file(signing[0]!!)
            storePassword = signing[1]
            keyAlias = signing[2]
            keyPassword = signing[3]
        }
    }
    buildTypes {
        getByName("release") {
            signingConfig = signingConfigs.findByName("release")
            isMinifyEnabled = true
            isShrinkResources = true
            proguardFiles(getDefaultProguardFile("proguard-android-optimize.txt"))
        }
        // As fast as a release, but signed with the debug key: for trying out on a real box.
        create("trial") {
            initWith(getByName("release"))
            signingConfig = signingConfigs.getByName("debug")
            applicationIdSuffix = ".trial"
            versionNameSuffix = "-trial"
            matchingFallbacks += "release"
        }
    }
}

dependencies {
    val media3 = "1.11.1"
    implementation("androidx.core:core-ktx:1.19.1")
    implementation("androidx.media3:media3-exoplayer:$media3")
    implementation("androidx.media3:media3-exoplayer-hls:$media3")
    implementation("androidx.media3:media3-exoplayer-dash:$media3")
    implementation("androidx.media3:media3-exoplayer-rtsp:$media3")
    implementation("androidx.media3:media3-datasource-okhttp:$media3")
    implementation("androidx.media3:media3-ui:$media3")
    implementation("com.squareup.okhttp3:okhttp:5.5.1")
    testImplementation("junit:junit:4.13.2")
    testImplementation("org.json:json:20250517")
}
