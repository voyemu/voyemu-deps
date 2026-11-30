package com.voyemu.prepare;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.HexFormat;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.TreeMap;
import java.util.TreeSet;
import java.util.zip.ZipFile;

/**
 * Own guest Java and component resources of the profiles. The android-java recipe compiles every
 * unit with javac and D8 and links the resources of every APK component with aapt2 into entries
 * named by the SHA-256 of their inputs in android-java.zip; preparation reads them only from that
 * archive. Without an archive, only the recipe and the tests compile and link on their JDK.
 */
final class GuestJava {
    static final String COMPILE_ONLY = "compile-only";
    private static Path asset;

    /**
     * Java sources under root, declarations under root/compileOnly that compile only, optional
     * sources that aapt2 generates from the component resources with the key of those resources,
     * and the minimum API of the guest.
     */
    record Unit(Path root, String compileOnly, Path generated, String resources, int api) {
        Unit(Path root, int api) {
            this(root, COMPILE_ONLY, null, null, api);
        }
    }

    private GuestJava() {}

    /**
     * Selects the CI-built android-java.zip; null compiles and links on this JDK, which only the
     * recipe and the tests do.
     */
    static void use(Path archive) {
        asset = archive;
    }

    /** Whether units and resources come from the CI-built android-java.zip. */
    static boolean usesAsset() {
        return asset != null;
    }

    // Every file under the unit root by relative path and SHA-256, the compile-only directory, the
    // key of the resources whose generated sources the unit compiles with, the minimum API and the
    // platform JAR the sources compile against.
    static String key(Unit unit, Path platform) throws Exception {
        StringBuilder text = new StringBuilder("voyemu-guest-java 2\n");

        text.append("api ").append(unit.api()).append('\n');
        text.append("platform ").append(FilesSupport.hash(platform)).append('\n');
        text.append("compile-only ").append(unit.compileOnly()).append('\n');

        if (unit.resources() != null) {
            text.append("resources ").append(unit.resources()).append('\n');
        }

        append(text, "source", unit.root());

        return sha256(text);
    }

    // The manifest, res/ and assets/ of a component source by relative path and SHA-256, the
    // minimum and target API and the platform JAR that aapt2 links them against.
    static String resourceKey(Path source, int minimum, int target, Path platform)
            throws Exception {
        StringBuilder text = new StringBuilder("voyemu-component-resources 1\n");

        text.append("min-sdk ").append(minimum).append('\n');
        text.append("target-sdk ").append(target).append('\n');
        text.append("platform ").append(FilesSupport.hash(platform)).append('\n');
        text.append("manifest ")
                .append(FilesSupport.hash(source.resolve("AndroidManifest.xml")))
                .append('\n');

        for (String directory : List.of("res", "assets")) {
            if (Files.isDirectory(source.resolve(directory))) {
                append(text, directory, source.resolve(directory));
            }
        }

        return sha256(text);
    }

    private static String sha256(StringBuilder text) throws Exception {
        return HexFormat.of()
                .formatHex(
                        MessageDigest.getInstance("SHA-256")
                                .digest(text.toString().getBytes(StandardCharsets.UTF_8)));
    }

    private static void append(StringBuilder text, String kind, Path root) throws Exception {
        for (var file : FilesSupport.tree(root).entrySet()) {
            text.append(kind)
                    .append(' ')
                    .append(file.getKey())
                    .append(' ')
                    .append(FilesSupport.hash(file.getValue()))
                    .append('\n');
        }
    }

    /** The relative paths of the files under root outside its compile-only declarations. */
    static Set<String> sources(Path root) throws Exception {
        Set<String> names = new TreeSet<>(FilesSupport.tree(root).keySet());

        names.removeIf(name -> name.startsWith(COMPILE_ONLY + "/"));

        return names;
    }

    /** Compiles the unit with the JDK into work/dex and returns that directory. */
    static Path compile(Unit unit, Path platform, Path work) throws Exception {
        Path declarations = unit.root().resolve(unit.compileOnly());

        return DexOperations.javaDex(
                unit.root(),
                unit.generated(),
                List.of(),
                platform,
                work,
                unit.api(),
                Files.isDirectory(declarations) ? declarations : null);
    }

    // The entries KEY/* of the asset by their name below KEY.
    private static Map<String, byte[]> entries(String key) throws Exception {
        Map<String, byte[]> files = new TreeMap<>();

        try (var zip = new ZipFile(asset.toFile())) {
            for (var entry : java.util.Collections.list(zip.entries())) {
                String name = entry.getName();

                if (name.startsWith(key + "/")) {
                    files.put(
                            name.substring(key.length() + 1),
                            zip.getInputStream(entry).readAllBytes());
                }
            }
        }

        return files;
    }

    /**
     * Writes the resource APK that aapt2 linked in CI for the resource key to work/resources.apk
     * and returns it.
     */
    static Path resources(String key, String component, Path work) throws Exception {
        Failure.require(
                asset != null,
                "ANDROID_JAVA_MISSING",
                "The android-java asset is required for the resources of " + component,
                3);
        Map<String, byte[]> files = entries(key);
        Failure.require(
                !files.isEmpty(),
                "ANDROID_JAVA_MISSING",
                "The android-java asset has no resources of "
                        + component
                        + " (resources "
                        + key
                        + "); install the asset built from these sources",
                3);
        Failure.require(
                files.keySet().equals(Set.of("resources.apk")),
                "ANDROID_JAVA_INVALID",
                "Unexpected android-java resource entries of " + key,
                5);
        Storage.directory(work);
        Path apk = work.resolve("resources.apk");
        Files.write(apk, files.get("resources.apk"));

        return apk;
    }

    /** Returns the directory with the classes*.dex of the unit. */
    static Path dex(Unit unit, Path platform, Path work) throws Exception {
        if (asset == null) {
            return compile(unit, platform, work);
        }

        String key = key(unit, platform);
        Map<String, byte[]> dex = entries(key);

        for (String file : dex.keySet()) {
            Failure.require(
                    file.matches("classes[0-9]*\\.dex"),
                    "ANDROID_JAVA_INVALID",
                    "Unexpected android-java entry " + key + "/" + file,
                    5);
        }

        Failure.require(
                !dex.isEmpty(),
                "ANDROID_JAVA_MISSING",
                "The android-java asset has no DEX of "
                        + unit.root().getFileName()
                        + " (unit "
                        + key
                        + "); install the asset built from these sources",
                3);
        Failure.require(
                dex.containsKey("classes.dex"),
                "ANDROID_JAVA_INVALID",
                "The android-java unit " + key + " has no primary DEX",
                5);
        Path output = work.resolve("dex");
        Storage.directory(output);

        for (var entry : dex.entrySet()) {
            Files.write(output.resolve(entry.getKey()), entry.getValue());
        }

        return output;
    }
}
