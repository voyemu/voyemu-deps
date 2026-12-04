package com.voyemu.prepare;

import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

public final class NativeFilesTest {
    private static final String FREE_611 = "free-11-chinese-20250710-6.11.1";
    private static final String FREE_RC1 = "free-11-russian-20260318-rc1";

    private static void require(boolean value, String message) {
        if (!value) {
            throw new AssertionError(message);
        }
    }

    private static ProfileRegistry.Profile qinggan11(String id, Map<String, Object> patches) {
        return new ProfileRegistry.Profile(
                id, id, Map.of("platform", "qinggan11", "board", "8155", "patches", patches), "");
    }

    public static void main(String[] args) throws Exception {
        checkAudioPolicy();
        checkOtherPolicyGraphs();
    }

    private static void checkAudioPolicy() {
        var passion = new LinkedHashMap<String, Object>();

        passion.put("platform", "passion");
        passion.put("board", "8155");
        passion.put("target", Map.of("guestAbi", "x86_64", "preparation", "sdk"));
        passion.put("patches", Map.of("AudioCarService", Map.of()));
        var sharedPassion =
                Api30NativeFiles.forProfile(
                        new ProfileRegistry.Profile(TestProfiles.SYNTHETIC, "test", passion, ""));
        require(
                sharedPassion
                        .getFirst()
                        .outputPin()
                        .equals("538c1d01b76918f891eb48f7e1d901f9227276ed2ab4711212844337294fe0e9"),
                "A patch name alone must not select the automotive audio policy");
        passion.remove("patches");
        Map<String, Object> outputs =
                Map.of(
                        "passion-services", "a".repeat(64),
                        "passion-service-contexts", "b".repeat(64),
                        "passion-property-contexts", "c".repeat(64),
                        "passion-file-contexts", "d".repeat(64),
                        "passion-policy-hash", "e".repeat(64));
        passion.put(
                "target",
                Map.of(
                        "guestAbi",
                        "x86_64",
                        "preparation",
                        "sdk",
                        "carAudio",
                        Map.of("fileOutputs", outputs)));
        var audioPassion =
                Api30NativeFiles.forProfile(
                        new ProfileRegistry.Profile(TestProfiles.SYNTHETIC, "test", passion, ""));
        require(
                audioPassion.stream()
                        .map(Api30NativeFiles.Spec::id)
                        .toList()
                        .equals(sharedPassion.stream().map(Api30NativeFiles.Spec::id).toList()),
                "Audio target preserves the native graph and order");

        for (int i = 0; i < sharedPassion.size(); i++) {
            var baseline = sharedPassion.get(i);
            var selected = audioPassion.get(i);
            require(
                    selected.target().equals(baseline.target())
                            && selected.inputPin().equals(baseline.inputPin())
                            && selected.outputPin()
                                    .equals(
                                            outputs.getOrDefault(
                                                    baseline.id(), baseline.outputPin())),
                    "Resolved audio output or retained baseline differs for " + baseline.id());
        }

        for (int invalid = 0; invalid < 4; invalid++) {
            var badOutputs = new LinkedHashMap<>(outputs);

            switch (invalid) {
                case 0 -> badOutputs.remove("passion-policy-hash");
                case 1 -> badOutputs.put("passion-hwservice-contexts", "f".repeat(64));
                case 2 -> badOutputs.put("passion-services", "A".repeat(64));
                default -> badOutputs.put("passion-services", 42);
            }

            passion.put(
                    "target",
                    Map.of(
                            "guestAbi",
                            "x86_64",
                            "preparation",
                            "sdk",
                            "carAudio",
                            Map.of("fileOutputs", badOutputs)));
            StorageJsonTest.rejected(() ->
                    Api30NativeFiles.forProfile(
                            new ProfileRegistry.Profile(
                                    TestProfiles.SYNTHETIC, "test", passion, "")));
        }

        passion.put(
                "target",
                Map.of(
                        "guestAbi",
                        "arm64-v8a",
                        "preparation",
                        "sdk",
                        "carAudio",
                        Map.of("fileOutputs", outputs)));
        boolean rejectedArm = false;

        try {
            Api30NativeFiles.forProfile(
                    new ProfileRegistry.Profile(TestProfiles.SYNTHETIC, "test", passion, ""));
        } catch (Failure failure) {
            rejectedArm = "PROFILE_TARGET".equals(failure.code);
        }

        require(rejectedArm, "ARM cannot select x86 audio policy outputs");
    }

    private static void checkOtherPolicyGraphs() throws Exception {
        var graph611 = Api30NativeFiles.forProfile(qinggan11(FREE_611, Map.of()));
        var graphWithoutNavi = Api30NativeFiles.forPlatform("qinggan11", false);
        var graph731 = Api30NativeFiles.forPlatform("qinggan11", true);

        require(
                graph611.size() == 8 && graph731.size() == 9,
                "Exact Free native graph sizes required");
        require(graphWithoutNavi.equals(graph611), "qinggan11 non-Navi graph differs");

        for (var graph : List.of(graph611, graph731)) {
            require(
                    graph.stream()
                            .filter(spec -> spec.id().equals("can-early-property-contexts-api30"))
                            .map(Api30NativeFiles.Spec::outputPin)
                            .toList()
                            .equals(
                                    List.of(
                                            "3ba593c9e010284511a1433a599c345e89c115122059238cd3aa9842fb33cbcd")),
                    "Rear screen standby property output must match the native producer");
        }

        require(
                graph731.stream()
                        .filter(spec -> !graph611.contains(spec))
                        .map(Api30NativeFiles.Spec::id)
                        .toList()
                        .equals(
                                List.of(
                                        "original-navi-selinux",
                                        "can-early-policy-api30",
                                        "selinux-hash-api30")),
                "Only the Navi SELinux node, the policy pin and sidecar may differ");
        require(
                graph731.stream()
                        .map(Api30NativeFiles.Spec::id)
                        .filter(id -> !id.equals("original-navi-selinux"))
                        .toList()
                        .equals(graph611.stream().map(Api30NativeFiles.Spec::id).toList()),
                "qinggan11 non-Navi node order differs");
        require(
                Api30NativeFiles.forProfile(qinggan11(FREE_RC1, Map.of())).equals(graph611),
                "RC1 must select the common graph");
        var featured =
                new ProfileRegistry.Profile(
                        TestProfiles.SYNTHETIC,
                        "test",
                        Map.of(
                                "platform",
                                "qinggan11",
                                "board",
                                "8155",
                                "features",
                                Map.of("original_navi", true),
                                "patches",
                                Map.of()),
                        "");
        require(
                Api30NativeFiles.forProfile(featured).equals(graph731),
                "The original_navi feature must select the original Navi SELinux graph");
        require(
                Api30NativeFiles.forProfile(
                                qinggan11(
                                        TestProfiles.SYNTHETIC,
                                        Map.of("original-navi-selinux", Map.of("type", "file"))))
                        .equals(graph611),
                "A step name without the original_navi feature must not select Navi");
        require(
                graph611.stream().noneMatch(spec -> spec.id().equals("original-navi-selinux")),
                "qinggan11 without original Navi must not select Navi SELinux");
        require(
                Api30NativeFiles.nodeSteps("can-early-policy-api30")
                        .equals(
                                List.of(
                                        "selinux-services-api30.json",
                                        "can-simulator-policy-api30.json",
                                        "can-early-policy-api30.json")),
                "Early policy step order differs");
        require(
                Api30NativeFiles.nodeSteps("can-early-property-contexts-api30")
                        .equals(
                                List.of(
                                        "property-contexts-api30.json",
                                        "can-early-property-contexts-api30.json")),
                "Early property step order differs");
        checkObserverPolicy(featured, graph731);
        boolean denied;

        for (int count : List.of(0, 1, 7)) {
            var patches = new LinkedHashMap<String, Object>();

            for (int i = 0; i < count; ++i) {
                patches.put(graph611.get(i).id(), Map.of("type", "file"));
            }

            var data =
                    Map.<String, Object>of(
                            "patches", patches, "platform", "qinggan11", "board", "8155");
            var profile = new ProfileRegistry.Profile(TestProfiles.SYNTHETIC, "test", data, "");
            denied = false;

            try {
                PreparationMain.nativeFileOutputs(
                        Map.of(), profile, Map.of(), Map.of(), (path, pin) -> path);
            } catch (Failure expected) {
                denied = "PREPARATION_NATIVE_FILE".equals(expected.code);
            }

            require(denied, "qinggan11 accepted incomplete native graph of size " + count);
        }

        require(
                !Api30NativeFiles.forPlatform("qinggan09", false).equals(graph611),
                "Another platform selected the qinggan11 graph");
        System.out.println("qinggan11 native graph and negative selection checks passed");
    }

    private static void checkObserverPolicy(
            ProfileRegistry.Profile featured, List<Api30NativeFiles.Spec> graph731) {
        var observerData = new LinkedHashMap<String, Object>(featured.data());

        observerData.put(
                "features",
                Map.of(
                        "original_navi",
                        true,
                        "ui_observer_required",
                        true,
                        "ui_observer_root_accessibility",
                        true));
        observerData.put(
                "android",
                Map.of(
                        "package",
                        "system-images;android-30;default;arm64-v8a",
                        "development_kernel",
                        Map.of("abi", "arm64-v8a")));
        var observerProfile =
                new ProfileRegistry.Profile(TestProfiles.SYNTHETIC, "test", observerData, "");
        var observerGraph = Api30NativeFiles.forProfile(observerProfile);
        require(observerGraph.size() == graph731.size(), "Observer graph changed node inventory");
        require(
                observerGraph.stream()
                        .filter(spec -> !graph731.contains(spec))
                        .map(Api30NativeFiles.Spec::id)
                        .toList()
                        .equals(List.of("can-early-policy-api30", "selinux-hash-api30")),
                "Observer graph changes only policy and derived digest");

        var sharedData = new LinkedHashMap<>(observerData);
        sharedData.put(
                "features",
                Map.of("ui_observer_required", true, "ui_observer_root_accessibility", true));
        var sharedGraph =
                Api30NativeFiles.forProfile(
                        new ProfileRegistry.Profile(
                                TestProfiles.SYNTHETIC, "test", sharedData, ""));
        var sharedBase = Api30NativeFiles.forPlatform("qinggan11", false);
        require(
                sharedGraph.size() == sharedBase.size()
                        && sharedGraph.stream()
                                .filter(spec -> !sharedBase.contains(spec))
                                .map(spec -> spec.id() + "=" + spec.outputPin())
                                .toList()
                                .equals(
                                        List.of(
                                                "can-early-policy-api30=c09fa9c2a848de40939c87fbeed8391d6fd9c423f7949fdf8909714cbb2c9df4",
                                                "selinux-hash-api30=9dab355e3fb59473af8c70e6a26541b7e8f646a77d5e35bc375daacdc4d391ad")),
                "Observer graph without Navi changes only its policy and derived digest");

        var x86Data = new LinkedHashMap<>(sharedData);
        x86Data.put(
                "android",
                Map.of(
                        "package",
                        "system-images;android-30;default;x86_64",
                        "development_kernel",
                        Map.of("abi", "x86_64")));
        require(
                Api30NativeFiles.forProfile(
                                new ProfileRegistry.Profile(
                                        TestProfiles.SYNTHETIC, "test", x86Data, ""))
                        .equals(sharedGraph),
                "Observer graph of the x86_64 API30 base differs");

        for (int mutation = 0; mutation < 6; mutation++) {
            var changed = new LinkedHashMap<>(observerData);

            switch (mutation) {
                case 0 -> changed.put("platform", "passion");
                case 1 -> changed.put("board", "nxp");
                case 2 ->
                        changed.put(
                                "features",
                                Map.of(
                                        "ui_observer_root_accessibility",
                                        true,
                                        "original_navi",
                                        true));
                case 3 -> changed.put("android", Map.of("package", "other"));
                case 4 ->
                        changed.put(
                                "android",
                                Map.of(
                                        "package",
                                        "system-images;android-28;default;x86_64",
                                        "development_kernel",
                                        Map.of("abi", "x86_64")));
                default ->
                        changed.put("features", Map.of("ui_observer_root_accessibility", "true"));
            }

            boolean rejected = false;

            try {
                Api30NativeFiles.forProfile(
                        new ProfileRegistry.Profile(TestProfiles.SYNTHETIC, "test", changed, ""));
            } catch (Failure failure) {
                rejected = "SELINUX_PATCH_SCOPE".equals(failure.code);
            }

            require(rejected, "Observer graph accepted another scope or malformed opt-in");
        }
    }
}
