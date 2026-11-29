package com.voyemu.prepare;

import java.io.ByteArrayInputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.GeneralSecurityException;
import java.security.KeyFactory;
import java.security.PrivateKey;
import java.security.Signature;
import java.security.cert.CertificateFactory;
import java.security.cert.X509Certificate;
import java.security.interfaces.RSAPrivateKey;
import java.security.spec.PKCS8EncodedKeySpec;

/**
 * The platform signing pair that signs prepared APKs: an RSA PKCS #8 key and its X.509 certificate,
 * which must be the v2 signer certificate of the selected clean base.
 */
final class SigningIdentity {
    private static final byte[] PROBE =
            "Voyemu APK identity validation".getBytes(StandardCharsets.US_ASCII);

    private SigningIdentity() {}

    /**
     * Rejects a key and certificate that are not one RSA pair of 2048 to 16384 bits, or whose
     * certificate DER differs from baseCertificateSha256. Reads only the two files and never
     * reports key bytes.
     */
    static void requireBase(Path key, Path certificate, String baseCertificateSha256)
            throws Exception {
        Failure.require(
                baseCertificateSha256 != null && baseCertificateSha256.matches("[a-f0-9]{64}"),
                "APK_IDENTITY",
                "Platform certificate SHA-256 of the selected base required",
                3);
        byte[] keyBytes = bounded(key, 16384);
        byte[] certificateBytes = bounded(certificate, 131072);
        PrivateKey privateKey;
        X509Certificate parsed;

        try {
            privateKey =
                    KeyFactory.getInstance("RSA")
                            .generatePrivate(new PKCS8EncodedKeySpec(keyBytes));
            parsed =
                    (X509Certificate)
                            CertificateFactory.getInstance("X.509")
                                    .generateCertificate(
                                            new ByteArrayInputStream(certificateBytes));
        } catch (GeneralSecurityException | ClassCastException error) {
            throw new Failure("APK_IDENTITY", "Platform key or certificate is invalid", 3);
        }

        int bits = ((RSAPrivateKey) privateKey).getModulus().bitLength();
        Failure.require(
                bits >= 2048 && bits <= 16384,
                "APK_IDENTITY",
                "Platform key must be RSA of 2048 to 16384 bits",
                3);
        Failure.require(
                NativeCore.hash(parsed.getEncoded()).equals(baseCertificateSha256),
                "APK_IDENTITY",
                "Platform certificate differs from the certificate of the selected base",
                3);
        boolean pair;

        try {
            Signature signer = Signature.getInstance("SHA256withRSA");
            signer.initSign(privateKey);
            signer.update(PROBE);
            byte[] signature = signer.sign();
            Signature verifier = Signature.getInstance("SHA256withRSA");
            verifier.initVerify(parsed.getPublicKey());
            verifier.update(PROBE);
            pair = verifier.verify(signature);
        } catch (GeneralSecurityException error) {
            pair = false;
        }

        Failure.require(pair, "APK_IDENTITY", "Platform key does not match its certificate", 3);
    }

    private static byte[] bounded(Path file, long maximum) throws Exception {
        Failure.require(
                Files.isRegularFile(file)
                        && !Files.isSymbolicLink(file)
                        && Files.size(file) > 0
                        && Files.size(file) <= maximum,
                "APK_IDENTITY",
                "Bounded regular platform key and certificate files required",
                3);

        return Files.readAllBytes(file);
    }
}
