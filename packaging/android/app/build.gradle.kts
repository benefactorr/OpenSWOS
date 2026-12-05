// The Android app (docs/MOBILE.md): SDL2's Java activity around the game, compiled by
// packaging/mobile/CMakeLists.txt -- the same sources and flags as the Makefile's SDL build.
import java.security.KeyStore
import java.security.MessageDigest
import java.util.zip.ZipFile
import com.android.build.api.artifact.SingleArtifact

plugins {
    id("com.android.application")
}

val repoRoot = rootDir.resolve("../..")

// The identity: include/project_identity.h (a fork changes it there, and nowhere else).
val identity = repoRoot.resolve("include/project_identity.h").readText()
fun identityOf(name: String): String =
    Regex("""#define\s+$name\s+"([^"]+)"""").find(identity)?.groupValues?.get(1)
        ?: error("no $name in include/project_identity.h")
val appId = identityOf("PROJECT_ANDROID_APP_ID")
val appName = "OpenSWOS Career+ Unified"
val urlScheme = identityOf("PROJECT_URL_SCHEME")
val siteHost = identityOf("PROJECT_SITE")

// The version: the commit count (versionCode must grow), and the commit.
fun git(vararg args: String): String {
    val p = ProcessBuilder(listOf("git") + args).directory(repoRoot).redirectErrorStream(true).start()
    val out = p.inputStream.bufferedReader().readText().trim()
    p.waitFor()
    return out
}
val commitCount = git("rev-list", "--count", "HEAD").toIntOrNull() ?: 1
val commit = git("rev-parse", "--short=8", "HEAD")

// Both variants update the existing Career+ install and must share its original key.
val signingFingerprint = "6da0ff1fb0fbfa511b07b4d09036f062c4e708411628976ca612c04f2fa6f571"
val signingHome = file(System.getenv("OPENSWOS_KEYS")
    ?: "${System.getenv("USERPROFILE") ?: System.getProperty("user.home")}/.openswos-keys")
val signingFile = System.getenv("OPENSWOS_KEYSTORE")?.let { file(it) }
    ?: signingHome.resolve("careerplus.keystore")
val signingAlias = System.getenv("OPENSWOS_KEY_ALIAS") ?: "androiddebugkey"
val signingStorePassword = System.getenv("OPENSWOS_KEYSTORE_PASSWORD") ?: "android"
val signingKeyPassword = System.getenv("OPENSWOS_KEY_PASSWORD") ?: signingStorePassword
if (!signingFile.isFile) {
    throw GradleException("Missing the original Career+ signing keystore at $signingFile. Restore it from backup or set OPENSWOS_KEYSTORE.")
}
val signingStore = KeyStore.getInstance(signingFile, signingStorePassword.toCharArray())
val signingCertificate = signingStore.getCertificate(signingAlias)
if (!signingStore.isKeyEntry(signingAlias) || signingCertificate == null ||
    MessageDigest.getInstance("SHA-256").digest(signingCertificate.encoded)
        .joinToString("") { "%02x".format(it) } != signingFingerprint) {
    throw GradleException("The signing key at $signingFile does not match the installed $appId certificate.")
}

android {
    namespace = "net.openswos.game"
    compileSdk = 36
    ndkVersion = "30.0.16248370"

    defaultConfig {
        applicationId = appId
        minSdk = 26
        targetSdk = 36
        versionCode = commitCount
        versionName = "1.0.$commitCount ($commit)"
        resValue("string", "app_name", appName)
        manifestPlaceholders["urlScheme"] = urlScheme
        manifestPlaceholders["siteHost"] = siteHost
        ndk {
            abiFilters += listOf("arm64-v8a", "x86_64")
        }
        externalNativeBuild {
            cmake {
                arguments += listOf("-DANDROID_STL=c++_static",
                    "-DSWOS_TEST_RULES=" + (System.getenv("OPENSWOS_TEST_RULES") ?: "ON"))
                providers.gradleProperty("swosSdl2Source").orNull?.let {
                    arguments += "-DFETCHCONTENT_SOURCE_DIR_SDL2=" + repoRoot.resolve(it).absolutePath
                }
                targets += "main"
            }
        }
    }

    signingConfigs {
        create("careerPlus") {
            storeFile = signingFile
            storeType = signingStore.type
            storePassword = signingStorePassword
            keyAlias = signingAlias
            keyPassword = signingKeyPassword
        }
    }

    buildTypes {
        debug {
            signingConfig = signingConfigs.getByName("careerPlus")
            versionNameSuffix = "-tactics-diag-2"
            externalNativeBuild { cmake { arguments += "-DSWOS_PORTRAIT_DEV=ON" } }
        }
        release {
            isMinifyEnabled = false
            signingConfig = signingConfigs.getByName("careerPlus")
        }
    }

    buildFeatures {
        resValues = true
    }

    externalNativeBuild {
        cmake {
            path = repoRoot.resolve("packaging/mobile/CMakeLists.txt")
            version = "4.1.2"
        }
    }

    packaging {
        jniLibs {
            useLegacyPackaging = true       // (loaded by name from the APK's library folder, as SDL does)
        }
    }

    compileOptions {
        sourceCompatibility = JavaVersion.VERSION_17
        targetCompatibility = JavaVersion.VERSION_17
    }
}

// Stage this checkout's runtime data into the APK's assets, with a manifest beside it: a stamp, then
// "size path" for each file. An APK's assets are not files, so the game copies them out on its
// first start and again when the stamp changes (src/mobile.c).
abstract class StageGameData : DefaultTask() {
    @get:Internal
    abstract val repo: DirectoryProperty
    @get:InputFile
    abstract val portraitLayout: RegularFileProperty
    @get:OutputDirectory
    abstract val staged: DirectoryProperty

    init { outputs.upToDateWhen { false } }     // (what is tracked can change without a file here)

    @TaskAction
    fun stage() {
        val root = repo.get().asFile
        val out = staged.get().asFile
        out.deleteRecursively()
        out.mkdirs()
        val dirs = listOf("assets", "data", "grafs", "grafs_aga", "grafs_dos", "grafs_2020",
                          "grafs_arcade", "grafs_jag", "sound", "sound_dos", "data_json", "mods")
        val p = ProcessBuilder(listOf("git", "ls-files", "-z", "--") + dirs.map { "bin/$it" } +
            listOf(":(exclude,glob)bin/**/*.bak", ":(exclude)bin/data_json/worlds/*/mod/**",
                   ":(exclude)bin/data_json/worlds/2627/*_Backup_*/**"))
            .directory(root).redirectErrorStream(true).start()
        val tracked = p.inputStream.bufferedReader(Charsets.UTF_8).readText()
        if (p.waitFor() != 0) throw GradleException("git ls-files failed:\n$tracked")
        for (path in tracked.split('\u0000').filter { it.isNotEmpty() }) {
            // Historical editor exports are not an Android layout source.
            if (path.equals("bin/assets/portrait-layout.json", ignoreCase = true)) continue
            if (path.startsWith("bin/data_json/menus/")) continue
            root.resolve(path).copyTo(out.resolve(path.removePrefix("bin/")), overwrite = true)
        }
        val menus = root.resolve("bin/data_json/menus")
        for (menu in menus.walkTopDown().filter { it.isFile && it.extension == "json" })
            menu.copyTo(out.resolve("data_json/menus").resolve(menu.relativeTo(menus).path))
        portraitLayout.get().asFile.copyTo(out.resolve("portrait-layout-packaged.json"), overwrite = true)
        for (path in listOf("assets/ASSETS.ini", "assets/data/TEAM.000", "assets/data/POOLPLYR.DAT",
                            "data_json/worlds/2627/WORLD.ini", "data_json/worlds/2627/data/TEAM.000",
                            "data_json/worlds/2627/competitions/leagues.json",
                            "data_json/worlds/2627/modern_rosters.r02")) {
            if (!out.resolve(path).isFile) throw GradleException("Missing Android game data: bin/$path")
        }
        val lines = mutableListOf<String>()
        val digest = MessageDigest.getInstance("SHA-256")
        out.walkTopDown().filter { it.isFile }.sortedBy { it.relativeTo(out).invariantSeparatorsPath }.forEach { f ->
            val path = f.relativeTo(out).invariantSeparatorsPath
            lines += "${f.length()} $path"
            digest.update(path.toByteArray())
            digest.update(f.readBytes())
        }
        val stamp = digest.digest().joinToString("") { "%02x".format(it) }
        out.resolve("game.manifest").writeText(stamp + "\n" + lines.joinToString("\n") + "\n")
        logger.lifecycle("staged ${lines.size} files of the game's own data")
    }
}

val portraitLayoutInput = layout.file(providers.gradleProperty("portraitLayout")
    .orElse("portrait-layout.json").map { repoRoot.resolve(it) })

val stageGameData = tasks.register<StageGameData>("stageGameData") {
    repo.set(repoRoot)
    portraitLayout.set(portraitLayoutInput)
}

abstract class VerifyMenuApk : DefaultTask() {
    @get:InputDirectory abstract val apkDirectory: DirectoryProperty
    @get:Internal abstract val checkout: DirectoryProperty
    @get:InputFile abstract val portraitLayout: RegularFileProperty
    @get:InputDirectory abstract val staged: DirectoryProperty

    @TaskAction
    fun verify() {
        val source = checkout.get().asFile
        val game = staged.get().asFile
        val layout = "assets/portrait-layout-packaged.json"
        val expected = mapOf(layout to portraitLayout.get().asFile) +
            game.resolve("data_json/menus").walkTopDown().filter { it.isFile && it.extension == "json" }
                .associateBy({ "assets/" + it.relativeTo(game).invariantSeparatorsPath }, {
                    source.resolve("bin/" + it.relativeTo(game).invariantSeparatorsPath)
                })
        val checkoutMenus = source.resolve("bin/data_json/menus").walkTopDown()
            .filter { it.isFile && it.extension == "json" }
            .map { "assets/" + it.relativeTo(source.resolve("bin")).invariantSeparatorsPath }.toSet()
        if (checkoutMenus.isEmpty() || checkoutMenus != expected.keys - layout)
            throw GradleException("Android menu staging differs from the checkout: ${checkoutMenus - expected.keys}")
        val apks = apkDirectory.get().asFile.listFiles { file -> file.extension == "apk" }.orEmpty()
        if (apks.isEmpty()) throw GradleException("No APK available for menu verification")
        for (apk in apks) ZipFile(apk).use { zip ->
            val names = zip.entries().asSequence().map { it.name }.filter {
                it.substringAfterLast('/').lowercase() in setOf("portrait-layout.json", "portrait-layout-packaged.json") ||
                    (it.startsWith("assets/data_json/menus/") && it.endsWith(".json")) ||
                    (it.startsWith("assets/assets/data_json/menus/") && it.endsWith(".json"))
            }.toList()
            if (names.size != expected.size || names.toSet() != expected.keys)
                throw GradleException("${apk.name} has missing, duplicate or unexpected menu assets")
            for ((name, file) in expected)
                if (!zip.getInputStream(zip.getEntry(name)).use { it.readBytes() }.contentEquals(file.readBytes()))
                    throw GradleException("${apk.name} contains an outdated $name")
            logger.lifecycle("Verified ${expected.size} menu assets against the checkout in ${apk.name}")
        }
    }
}

androidComponents {
    onVariants { variant ->
        variant.sources.assets?.addGeneratedSourceDirectory(stageGameData, StageGameData::staged)
        val variantName = variant.name.replaceFirstChar { it.uppercaseChar() }
        val verify = tasks.register<VerifyMenuApk>("verify${variantName}MenuApk") {
            checkout.set(repoRoot)
            portraitLayout.set(portraitLayoutInput)
            staged.set(stageGameData.flatMap { it.staged })
            apkDirectory.set(variant.artifacts.get(SingleArtifact.APK))
        }
        tasks.matching { it.name == "assemble$variantName" }.configureEach { dependsOn(verify) }
    }
}
