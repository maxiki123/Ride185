pluginManagement {
    resolutionStrategy {
        eachPlugin {
            when (requested.id.id) {
                "com.android.application" -> useModule("com.android.tools.build:gradle:8.2.2")
                "org.jetbrains.kotlin.android" -> useModule("org.jetbrains.kotlin:kotlin-gradle-plugin:1.9.22")
            }
        }
    }
    repositories {
        google { content { includeGroupByRegex("com[.]android.*|androidx[.].*|com[.]google[.]testing.*") } }
        mavenCentral()
    }
}
dependencyResolutionManagement {
    repositoriesMode.set(RepositoriesMode.FAIL_ON_PROJECT_REPOS)
    repositories {
        google { content { includeGroupByRegex("com[.]android.*|androidx[.].*|com[.]google[.]testing.*") } }
        mavenCentral()
    }
}
rootProject.name = "Ride185"
include(":app")
