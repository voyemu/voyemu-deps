package com.voyemu.prepare;

import org.jf.dexlib2.Opcode;
import org.jf.dexlib2.immutable.instruction.ImmutableInstruction10x;

import java.util.List;

public final class FrameworkBridgeVerifierTest {
    public static void main(String[] args) throws Exception {
        var branchMethod =
                ViewDumpPatchTest.method(
                        ViewDumpPatch.HELPER,
                        List.of(),
                        9,
                        1,
                        List.of(
                                new org.jf.dexlib2.immutable.instruction.ImmutableInstruction21t(
                                        Opcode.IF_EQZ, 0, 4),
                                new org.jf.dexlib2.immutable.instruction.ImmutableInstruction21c(
                                        Opcode.CONST_STRING,
                                        0,
                                        new org.jf.dexlib2.immutable.reference
                                                .ImmutableStringReference("value")),
                                new ImmutableInstruction10x(Opcode.RETURN_VOID)));
        byte[] narrow =
                ViewDumpPatchTest.dex(
                        List.of(
                                ViewDumpPatchTest.type(
                                        ViewDumpPatch.HELPER, List.of(branchMethod))));
        byte[] jumbo = FrameworkBridgeVerifier.jumboHelper(narrow);
        var normalized =
                new org.jf.dexlib2.dexbacked.DexBackedDexFile(
                        org.jf.dexlib2.Opcodes.forApi(28), jumbo);
        var instructions =
                normalized
                        .getClasses()
                        .iterator()
                        .next()
                        .getMethods()
                        .iterator()
                        .next()
                        .getImplementation()
                        .getInstructions()
                        .iterator();

        if (((org.jf.dexlib2.iface.instruction.OffsetInstruction) instructions.next())
                                .getCodeOffset()
                        != 5
                || instructions.next().getOpcode() != Opcode.CONST_STRING_JUMBO
                || !java.util.Arrays.equals(jumbo, FrameworkBridgeVerifier.jumboHelper(jumbo))) {
            throw new AssertionError("jumbo branch labels");
        }

        byte[] source = ViewDumpPatchTest.source(42, 4, "");

        byte[] helper = ViewDumpPatchTest.helper(ViewDumpPatch.HELPER);
        byte[] patched =
                ViewDumpPatch.patch(
                        source, ViewDumpPatch.sha(source), helper, ViewDumpPatch.sha(helper));
        FrameworkBridgeVerifier.verify(source, helper, patched);
        var dex =
                new org.jf.dexlib2.dexbacked.DexBackedDexFile(
                        org.jf.dexlib2.Opcodes.forApi(28), patched);
        var changed = new java.util.ArrayList<org.jf.dexlib2.iface.ClassDef>();

        for (var type : dex.getClasses()) {
            if (type.getType().equals("Lfixture/Unchanged;")) {
                changed.add(
                        ViewDumpPatchTest.type(
                                type.getType(),
                                List.of(
                                        ViewDumpPatchTest.method(
                                                type.getType(),
                                                List.of(),
                                                9,
                                                1,
                                                List.of(
                                                        new ImmutableInstruction10x(
                                                                Opcode.RETURN_VOID))))));
            } else {
                changed.add(type);
            }
        }

        try {
            FrameworkBridgeVerifier.verify(source, helper, ViewDumpPatchTest.dex(changed));
            throw new AssertionError("unrelated mutation accepted");
        } catch (Failure expected) {
            if (!expected.code.equals("FRAMEWORK_BRIDGE_SEMANTICS")) {
                throw expected;
            }
        }

        widenedString();
        System.out.println("PASS bridge exact semantic scope and unrelated mutation rejection");
    }

    // A framework with more than 65535 strings whose last narrow const-string the helper strings
    // push past index 65535, so the writer widens it to const-string/jumbo and moves the branch.
    private static void widenedString() throws Exception {
        byte[] helper =
                FrameworkBridgeVerifier.jumboHelper(
                        ViewDumpPatchTest.dex(
                                List.of(
                                        new org.jf.dexlib2.dexbacked.DexBackedDexFile(
                                                        org.jf.dexlib2.Opcodes.forApi(28),
                                                        ViewDumpPatchTest.helper(
                                                                ViewDumpPatch.HELPER))
                                                .getClasses()
                                                .iterator()
                                                .next(),
                                        ViewDumpPatchTest.type(
                                                "Lcom/voyemu/api/ViewDumpBridge$Extra;",
                                                List.of()))));
        String wide = "Lfixture/Wide;";
        var load =
                ViewDumpPatchTest.method(
                        wide,
                        List.of(),
                        9,
                        1,
                        List.of(
                                new org.jf.dexlib2.immutable.instruction.ImmutableInstruction21t(
                                        Opcode.IF_EQZ, 0, 3),
                                new org.jf.dexlib2.immutable.instruction.ImmutableInstruction21c(
                                        Opcode.CONST_STRING,
                                        0,
                                        new org.jf.dexlib2.immutable.reference
                                                .ImmutableStringReference("t")),
                                new ImmutableInstruction10x(Opcode.RETURN_VOID)));
        byte[] source = pool(wide, load, 0);
        int padding = 65535 - index(source, "t");

        source = pool(wide, load, padding);
        ViewDumpPatchTest.check(
                index(source, "t") == 65535 && opcode(source, wide) == Opcode.CONST_STRING);
        byte[] patched =
                ViewDumpPatch.patch(
                        source, ViewDumpPatch.sha(source), helper, ViewDumpPatch.sha(helper));
        ViewDumpPatchTest.check(opcode(patched, wide) == Opcode.CONST_STRING_JUMBO);
        FrameworkBridgeVerifier.verify(source, helper, patched);
        var other =
                ViewDumpPatchTest.method(
                        wide,
                        List.of(),
                        9,
                        1,
                        List.of(
                                new org.jf.dexlib2.immutable.instruction.ImmutableInstruction21t(
                                        Opcode.IF_EQZ, 0, 3),
                                new org.jf.dexlib2.immutable.instruction.ImmutableInstruction21c(
                                        Opcode.CONST_STRING,
                                        0,
                                        new org.jf.dexlib2.immutable.reference
                                                .ImmutableStringReference("u")),
                                new ImmutableInstruction10x(Opcode.RETURN_VOID)));

        try {
            FrameworkBridgeVerifier.verify(pool(wide, other, padding), helper, patched);
            throw new AssertionError("widened string change accepted");
        } catch (Failure expected) {
            if (!expected.code.equals("FRAMEWORK_BRIDGE_SEMANTICS")) {
                throw expected;
            }
        }
    }

    // The fixture framework plus the wide class annotated with padding strings sorting before "t".
    private static byte[] pool(String wide, org.jf.dexlib2.iface.Method load, int padding)
            throws Exception {
        var strings = new java.util.ArrayList<org.jf.dexlib2.iface.value.EncodedValue>();

        for (int index = 0; index < padding; index++) {
            strings.add(
                    new org.jf.dexlib2.immutable.value.ImmutableStringEncodedValue(
                            String.format("s%05d", index)));
        }

        var annotation =
                new org.jf.dexlib2.immutable.ImmutableAnnotation(
                        org.jf.dexlib2.AnnotationVisibility.BUILD,
                        "Lfixture/Strings;",
                        java.util.Set.of(
                                new org.jf.dexlib2.immutable.ImmutableAnnotationElement(
                                        "value",
                                        new org.jf.dexlib2.immutable.value
                                                .ImmutableArrayEncodedValue(strings))));
        var classes = new java.util.ArrayList<org.jf.dexlib2.iface.ClassDef>();

        for (var type :
                new org.jf.dexlib2.dexbacked.DexBackedDexFile(
                                org.jf.dexlib2.Opcodes.forApi(28),
                                ViewDumpPatchTest.source(42, 4, ""))
                        .getClasses()) {
            classes.add(type);
        }

        classes.add(
                new org.jf.dexlib2.immutable.ImmutableClassDef(
                        wide,
                        1,
                        "Ljava/lang/Object;",
                        List.of(),
                        null,
                        java.util.Set.of(annotation),
                        List.of(),
                        List.of(load)));

        return ViewDumpPatchTest.dex(classes);
    }

    private static int index(byte[] dex, String value) {
        var strings =
                new org.jf.dexlib2.dexbacked.DexBackedDexFile(
                                org.jf.dexlib2.Opcodes.forApi(28), dex)
                        .getStringSection();

        for (int index = 0; index < strings.size(); index++) {
            if (strings.get(index).equals(value)) {
                return index;
            }
        }

        throw new AssertionError("missing string " + value);
    }

    private static Opcode opcode(byte[] dex, String owner) {
        for (var type :
                new org.jf.dexlib2.dexbacked.DexBackedDexFile(
                                org.jf.dexlib2.Opcodes.forApi(28), dex)
                        .getClasses()) {
            if (type.getType().equals(owner)) {
                var instructions =
                        type.getMethods().iterator().next().getImplementation().getInstructions();
                var iterator = instructions.iterator();
                iterator.next();

                return iterator.next().getOpcode();
            }
        }

        throw new AssertionError("missing class " + owner);
    }
}
