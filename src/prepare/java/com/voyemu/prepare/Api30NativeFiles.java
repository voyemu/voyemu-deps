package com.voyemu.prepare;

import java.util.List;
import java.util.Map;
import java.util.Set;

/** Exact native outputs accepted from the registered API30 clean base; no file transforms. */
final class Api30NativeFiles {
    record Spec(String id, String target, String inputPin, String outputPin) {
        String step() {
            return id + ".json";
        }
    }

    static final List<Spec> SPECS =
            List.of(
                    new Spec(
                            "selinux-services-api30",
                            "/system/etc/selinux/plat_sepolicy.cil",
                            "f6d5316e443b6830d5331e6586cc0fc1df2ea8a59853ae3b0870945990145a17",
                            "ff445a22bb8718bed947ca97f05d091d0e62a87bb309165cc2c67945e7bd2d14"),
                    new Spec(
                            "selinux-service-contexts-api30",
                            "/system/etc/selinux/plat_service_contexts",
                            "e4a9f3406dc9c3ff5a03c4b478941e02bede17ee95798bdbce1a31cc33f40959",
                            "ac366650a5d9e011d299845155d1319a1f35ec92e107cc1cded0973fa945f1b5"),
                    new Spec(
                            "selinux-hash-api30",
                            "/system/etc/selinux/plat_sepolicy_and_mapping.sha256",
                            "391829e0167f44415e54ba64692ad410b1398b16263869beb22e427130eae766",
                            "99c1b908750a0a1320e160aa9b20dc0129c332e5667dbdb3c29f33982a55561a"));

    /** The qinggan11 graph of a profile with the original_navi feature. */
    static final List<Spec> QINGGAN11_ORIGINAL_NAVI_SPECS =
            List.of(
                    new Spec(
                            "keymanager-contexts-api30",
                            "/system/etc/selinux/plat_service_contexts",
                            "e4a9f3406dc9c3ff5a03c4b478941e02bede17ee95798bdbce1a31cc33f40959",
                            "8ab6442c858f19120c1d2dfd8fc51c41bcf10ca517cc788c4682aa6c375cfe20"),
                    new Spec(
                            "public-qg-runtime-api30",
                            "/system/etc/public.libraries.txt",
                            "34c43bf7099fc57daf2db5de07891eb20f76eafa6d9d8a4f4f01e0cefb48c070",
                            "61307bd17de318871f19ed5effede9e65204d7c510e246d91155cc7162744763"),
                    new Spec(
                            "original-navi-selinux",
                            "/system/etc/selinux/plat_mac_permissions.xml",
                            "34309b705a40fbc6a52a96cfc6713c90a683223e0652b936b7227584546169d8",
                            "c5c361ff9623c3c3798f60210684ae10b5eec48bed7e9e43a3b275f2b36db392"),
                    new Spec(
                            "can-simulator-contexts-api30",
                            "/system/etc/selinux/plat_file_contexts",
                            "cf0a4db0a9962781c83e6d1430c23276ebd406c404a54ab2226a1dfa4ac2844c",
                            "7fc4c203185a6036dafacc401472a152111b9d313702f28befb1327b5dab1f5e"),
                    new Spec(
                            "can-early-file-contexts-api30",
                            "/system/etc/selinux/plat_file_contexts",
                            "cf0a4db0a9962781c83e6d1430c23276ebd406c404a54ab2226a1dfa4ac2844c",
                            "873da6472b242a86d657900bdd90d4fa458dbde615c75ea406c6806f06ce8ecc"),
                    new Spec(
                            "can-simulator-policy-api30",
                            "/system/etc/selinux/plat_sepolicy.cil",
                            "f6d5316e443b6830d5331e6586cc0fc1df2ea8a59853ae3b0870945990145a17",
                            "da0a10c128b5c52c67e52795090755fd97fc5d02999c26d150bd9afa27d6fdb1"),
                    new Spec(
                            "can-early-policy-api30",
                            "/system/etc/selinux/plat_sepolicy.cil",
                            "f6d5316e443b6830d5331e6586cc0fc1df2ea8a59853ae3b0870945990145a17",
                            "e8f3b8cb54b3ec09280cf5c630f495b3202f1c9994e796c5a1cf707a5dcd6cf6"),
                    new Spec(
                            "can-early-property-contexts-api30",
                            "/system/etc/selinux/plat_property_contexts",
                            "a49213f01ea1f8ec19b41311116bc9324c682af1482297e4bbbc05265dfd623e",
                            "3ba593c9e010284511a1433a599c345e89c115122059238cd3aa9842fb33cbcd"),
                    new Spec(
                            "selinux-hash-api30",
                            "/system/etc/selinux/plat_sepolicy_and_mapping.sha256",
                            "391829e0167f44415e54ba64692ad410b1398b16263869beb22e427130eae766",
                            "7293ab8b5ff6f3890a7f60b158e6bf28c882896c755edf1e996c9231519c37de"));

    private static final String
            POLICY = "50e7563396d73b053a36a9022d31807121731ecc0ce51b695df65ec7d6838db6",
            HASH = "2f158789774a59073cf85bf2c91272416b0da948eea037f9e13586187338f2c9";

    /**
     * The qinggan11 graph without the original Navi SELinux node; its early policy omits the su
     * read of mac_perms_file, which changes the policy and hash pins.
     */
    static final List<Spec> QINGGAN11_SPECS =
            QINGGAN11_ORIGINAL_NAVI_SPECS.stream()
                    .filter(spec -> !spec.id().equals("original-navi-selinux"))
                    .map(spec ->
                            switch (spec.id()) {
                                case "can-early-policy-api30" -> withOutput(spec, POLICY);
                                case "selinux-hash-api30" -> withOutput(spec, HASH);
                                default -> spec;
                            })
                    .toList();

    static final List<Spec> PASSION_SPECS =
            List.of(
                    new Spec(
                            "passion-services",
                            "/system/etc/selinux/plat_sepolicy.cil",
                            "f6d5316e443b6830d5331e6586cc0fc1df2ea8a59853ae3b0870945990145a17",
                            "538c1d01b76918f891eb48f7e1d901f9227276ed2ab4711212844337294fe0e9"),
                    new Spec(
                            "passion-service-contexts",
                            "/system/etc/selinux/plat_service_contexts",
                            "e4a9f3406dc9c3ff5a03c4b478941e02bede17ee95798bdbce1a31cc33f40959",
                            "25c66b18abdb1bf102f5012387d54336c12a67c80e4ab540b90fdb863c1b82b6"),
                    new Spec(
                            "passion-property-contexts",
                            "/system/etc/selinux/plat_property_contexts",
                            "a49213f01ea1f8ec19b41311116bc9324c682af1482297e4bbbc05265dfd623e",
                            "1f322fc1fdea910bee266cc00126d2e8429b82a4a283250f12655e5d49b83d2c"),
                    new Spec(
                            "passion-hwservice-contexts",
                            "/system/etc/selinux/plat_hwservice_contexts",
                            "8b4e2ffcb1a9f8e56423961a561534dd56f9f6b35d26fc0be2b8492e86797c2e",
                            "2b2ebe82d3b754dc9a00d50de124d7c07ca7c847db91e918d8e1e08778d7ce19"),
                    new Spec(
                            "passion-file-contexts",
                            "/system/etc/selinux/plat_file_contexts",
                            "cf0a4db0a9962781c83e6d1430c23276ebd406c404a54ab2226a1dfa4ac2844c",
                            "7666f90b4e59f6744335d9ea7fccfabf512a70d0911aef9d56533f13c876811e"),
                    new Spec(
                            "passion-policy-hash",
                            "/system/etc/selinux/plat_sepolicy_and_mapping.sha256",
                            "391829e0167f44415e54ba64692ad410b1398b16263869beb22e427130eae766",
                            "aa150c95b8e4f51d3c648273f1eb36d42d2aad9f7f3860e09648633484550bda"));

    private static final Set<String> AUDIO_FILE_OUTPUTS =
            Set.of(
                    "passion-services",
                    "passion-service-contexts",
                    "passion-property-contexts",
                    "passion-file-contexts",
                    "passion-policy-hash");

    private static List<Spec> carAudioSpecs(
            ProfileRegistry.Profile profile, Map<?, ?> target, boolean audioPatch) {
        Failure.require(
                audioPatch
                        && "passion".equals(profile.platform())
                        && "8155".equals(profile.board())
                        && "x86_64".equals(target.get("guestAbi"))
                        && "sdk".equals(target.get("preparation"))
                        && profile.data().get("android") instanceof Map<?, ?> android
                        && "system-images;android-30;default;x86_64".equals(android.get("package")),
                "PROFILE_TARGET",
                "Automotive audio requires the x86 Passion SDK target",
                2);
        Object outputs =
                target.get("carAudio") instanceof Map<?, ?> audio ? audio.get("fileOutputs") : null;

        Failure.require(
                outputs instanceof Map<?, ?> pins
                        && pins.keySet().equals(AUDIO_FILE_OUTPUTS)
                        && pins.values().stream()
                                .allMatch(pin ->
                                        pin instanceof String sha && sha.matches("[0-9a-f]{64}")),
                "PROFILE_TARGET",
                "Resolved automotive audio file output pins required",
                2);
        var pins = (Map<?, ?>) outputs;

        return PASSION_SPECS.stream()
                .map(spec ->
                        pins.get(spec.id()) instanceof String pin ? withOutput(spec, pin) : spec)
                .toList();
    }

    /** Exact multi-step native recipe order mirrored with native_file_patch_steps. */
    static List<String> nodeSteps(String id) {
        return switch (id) {
            case "can-simulator-contexts-api30" -> List.of("can-simulator-contexts-api30.json");
            case "can-early-file-contexts-api30" ->
                    List.of(
                            "can-simulator-contexts-api30.json",
                            "can-early-file-contexts-api30.json");
            case "can-simulator-policy-api30" ->
                    List.of("selinux-services-api30.json", "can-simulator-policy-api30.json");
            case "can-early-policy-api30" ->
                    List.of(
                            "selinux-services-api30.json",
                            "can-simulator-policy-api30.json",
                            "can-early-policy-api30.json");
            case "can-early-property-contexts-api30" ->
                    List.of(
                            "property-contexts-api30.json",
                            "can-early-property-contexts-api30.json");
            default -> List.of(id + ".json");
        };
    }

    /**
     * The native graph of a profile platform; on qinggan11 the original Navi SELinux node joins
     * with the original_navi feature.
     */
    static List<Spec> forPlatform(Object platform, boolean originalNavi) {
        if ("qinggan11".equals(platform)) {
            return originalNavi ? QINGGAN11_ORIGINAL_NAVI_SPECS : QINGGAN11_SPECS;
        }

        return "passion".equals(platform) ? PASSION_SPECS : SPECS;
    }

    static List<Spec> forProfile(ProfileRegistry.Profile profile) {
        var target = profile.data().get("target") instanceof Map<?, ?> value ? value : Map.of();
        boolean audioPatch =
                profile.data().get("patches") instanceof Map<?, ?> patches
                        && patches.containsKey("AudioCarService");

        if (audioPatch || target.containsKey("carAudio")) {
            return carAudioSpecs(profile, target, audioPatch);
        }

        var selected = forPlatform(profile.data().get("platform"), profile.originalNavi());

        if (!(profile.data().get("features") instanceof java.util.Map<?, ?> features)
                || !features.containsKey("ui_observer_root_accessibility")) {
            return selected;
        }

        var enabled = features.get("ui_observer_root_accessibility");
        Failure.require(
                enabled instanceof Boolean,
                "SELINUX_PATCH_SCOPE",
                "Rooted UI observer feature must be boolean",
                2);

        if (!Boolean.TRUE.equals(enabled)) {
            return selected;
        }

        Failure.require(
                "qinggan11".equals(profile.platform())
                        && "8155".equals(profile.board())
                        && Boolean.TRUE.equals(features.get("ui_observer_required"))
                        && profile.data().get("android") instanceof java.util.Map<?, ?> android
                        // The ARM64 and x86_64 API30 bases share the platform policy.
                        && List.of(
                                        "system-images;android-30;default;arm64-v8a",
                                        "system-images;android-30;default;x86_64")
                                .contains(android.get("package"))
                        && android.get("development_kernel") instanceof java.util.Map<?, ?>,
                "SELINUX_PATCH_SCOPE",
                "Rooted UI observer policy baseline differs",
                2);

        // The observer lookup changes the early policy and its hash file on either Navi graph.
        String policy =
                profile.originalNavi()
                        ? "aca4ba2c70dd9e8449684d35b9db6d12b2e68a3c3cccfcd509616cc2c8f1c4ba"
                        : "c09fa9c2a848de40939c87fbeed8391d6fd9c423f7949fdf8909714cbb2c9df4";
        String hashFile =
                profile.originalNavi()
                        ? "2898463b62e7ef558d3915a362128e8e1776c472efea4f95fe4d894f004e7df5"
                        : "9dab355e3fb59473af8c70e6a26541b7e8f646a77d5e35bc375daacdc4d391ad";

        return selected.stream()
                .map(spec ->
                        switch (spec.id()) {
                            case "can-early-policy-api30" -> withOutput(spec, policy);
                            case "selinux-hash-api30" -> withOutput(spec, hashFile);
                            default -> spec;
                        })
                .toList();
    }

    static final String MAPPING = "/system/etc/selinux/mapping/30.0.cil",
            MAPPING_PIN = "c14ab911584595a94e6783600371fed23cec1d56b8001383584a3192d028eb60";

    private static Spec withOutput(Spec spec, String outputPin) {
        return new Spec(spec.id(), spec.target(), spec.inputPin(), outputPin);
    }

    private Api30NativeFiles() {}
}
