package com.voyemu.prepare;

import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Base64;

/**
 * The platform signing pair is accepted only as one RSA pair whose certificate is the base
 * certificate. The fixtures are an RSA 2048 PKCS #8 key, its self-signed certificate and the
 * certificate of another key.
 */
public final class SigningIdentityTest {
    public static void main(String[] args) throws Exception {
        Path fixtures = Path.of(args[0]).resolve("src/prepare/test/fixtures/apk-signing");
        Path key = fixtures.resolve("key.pk8");
        Path certificate = fixtures.resolve("certificate.der");
        Path other = fixtures.resolve("other-certificate.der");
        String base = NativeCore.hash(Files.readAllBytes(certificate));
        Path work = Files.createTempDirectory("voyemu-signing-identity-test-");

        try {
            SigningIdentity.requireBase(key, certificate, base);
            // The fetched platform certificate is PEM; its DER is what the base pin names.
            Path pem = work.resolve("platform.x509.pem");
            Files.writeString(
                    pem,
                    "-----BEGIN CERTIFICATE-----\n"
                            + Base64.getMimeEncoder(64, new byte[] {'\n'})
                                    .encodeToString(Files.readAllBytes(certificate))
                            + "\n-----END CERTIFICATE-----\n",
                    StandardCharsets.US_ASCII);
            SigningIdentity.requireBase(key, pem, base);
            Path empty = work.resolve("empty.pk8");
            Files.write(empty, new byte[0]);
            Path garbage = work.resolve("garbage.pk8");
            Files.writeString(garbage, "not a key");
            Path large = work.resolve("large.pk8");
            Files.write(large, new byte[16385]);
            rejected(key, other, NativeCore.hash(Files.readAllBytes(other)), "does not match");
            rejected(key, other, base, "differs");
            rejected(key, certificate, "0".repeat(64), "differs");
            rejected(key, certificate, null, "SHA-256");
            rejected(key, certificate, base.toUpperCase(java.util.Locale.ROOT), "SHA-256");
            rejected(empty, certificate, base, "Bounded");
            rejected(large, certificate, base, "Bounded");
            rejected(work.resolve("missing.pk8"), certificate, base, "Bounded");
            rejected(garbage, certificate, base, "invalid");
            rejected(key, garbage, base, "invalid");
        } finally {
            FilesSupport.removeOwnedTree(work);
        }

        System.out.println("Platform signing identity guards passed");
    }

    private static void rejected(Path key, Path certificate, String base, String reason)
            throws Exception {
        try {
            SigningIdentity.requireBase(key, certificate, base);
        } catch (Failure failure) {
            StorageJsonTest.check(
                    failure.code.equals("APK_IDENTITY") && failure.getMessage().contains(reason));

            return;
        }

        throw new AssertionError("Accepted signing identity: " + reason);
    }
}
