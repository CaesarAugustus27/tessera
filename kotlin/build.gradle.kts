plugins {
    kotlin("jvm") version "2.4.20"
}

repositories {
    mavenCentral()
}

dependencies {
    api("io.github.octavius-framework:driver:2.18.0")
    implementation(kotlin("reflect"))

    testImplementation(kotlin("test"))
    testRuntimeOnly("org.slf4j:slf4j-nop:2.0.20")
}

kotlin {
    jvmToolchain(21)
}

tasks.test {
    useJUnitPlatform()
    // A server with the extension available; the defaults are the dev cluster's.
    for (name in listOf("tessera.url", "tessera.user", "tessera.password")) {
        System.getProperty(name)?.let { systemProperty(name, it) }
    }
    outputs.upToDateWhen { false }
}
