#include "error.hpp"
#include "root_certificates.hpp"
#include <CoreFoundation/CoreFoundation.h>
#include <Security/Security.h>
#include <map>

namespace voyemu::os {
namespace {
template <class T> struct Owned {
    T value = nullptr;

    Owned() = default;

    explicit Owned(T owned) : value(owned) {}

    Owned(const Owned &) = delete;
    Owned &operator=(const Owned &) = delete;

    ~Owned() {
        if (value) {
            CFRelease(value);
        }
    }
};

// Whether a trust setting applies to TLS servers: it names no policy or the SSL policy.
bool applies_to_tls(CFDictionaryRef setting) {
    const auto policy = static_cast<SecPolicyRef>(
            const_cast<void *>(CFDictionaryGetValue(setting, kSecTrustSettingsPolicy)));

    if (!policy) {
        return true;
    }

    const Owned<CFDictionaryRef> properties(SecPolicyCopyProperties(policy));
    const void *oid = properties.value ? CFDictionaryGetValue(properties.value, kSecPolicyOid)
                                       : nullptr;

    return oid && CFEqual(oid, kSecPolicyAppleSSL);
}

// The decision of the trust settings of certificate in domain: trusted as a root, denied, or none
// when the domain does not decide it for TLS.
enum class Decision {
    trusted,
    denied,
    none
};

Decision decision(SecCertificateRef certificate, SecTrustSettingsDomain domain) {
    CFArrayRef copied = nullptr;

    if (SecTrustSettingsCopyTrustSettings(certificate, domain, &copied) != errSecSuccess) {
        return Decision::none;
    }

    const Owned<CFArrayRef> settings(copied);
    const auto count = CFArrayGetCount(settings.value);

    // An empty list trusts the certificate as a root for every use.
    if (count == 0) {
        return Decision::trusted;
    }

    for (CFIndex i = 0; i < count; ++i) {
        const auto setting =
                static_cast<CFDictionaryRef>(CFArrayGetValueAtIndex(settings.value, i));

        if (!setting || CFGetTypeID(setting) != CFDictionaryGetTypeID() ||
            !applies_to_tls(setting)) {
            continue;
        }

        SecTrustSettingsResult result = kSecTrustSettingsResultTrustRoot;
        const auto number =
                static_cast<CFNumberRef>(CFDictionaryGetValue(setting, kSecTrustSettingsResult));

        if (number && CFGetTypeID(number) == CFNumberGetTypeID()) {
            CFNumberGetValue(number, kCFNumberSInt32Type, &result);
        }

        if (result == kSecTrustSettingsResultTrustRoot ||
            result == kSecTrustSettingsResultTrustAsRoot) {
            return Decision::trusted;
        }

        if (result == kSecTrustSettingsResultDeny) {
            return Decision::denied;
        }
    }

    return Decision::none;
}
} // namespace

// The trust anchors of the Security framework: the system roots and the certificates that the
// admin and user trust settings trust as roots for TLS. The user domain overrides the admin domain,
// which overrides the system domain, as in the trust evaluation of macOS.
std::string read_root_certificates() {
    std::map<std::string, bool> certificates;

    for (const auto domain : {kSecTrustSettingsDomainUser, kSecTrustSettingsDomainAdmin,
                              kSecTrustSettingsDomainSystem}) {
        CFArrayRef copied = nullptr;

        // errSecNoTrustSettings: the domain has no certificates.
        if (SecTrustSettingsCopyCertificates(domain, &copied) != errSecSuccess) {
            continue;
        }

        const Owned<CFArrayRef> list(copied);

        for (CFIndex i = 0, count = CFArrayGetCount(list.value); i < count; ++i) {
            const auto certificate = static_cast<SecCertificateRef>(
                    const_cast<void *>(CFArrayGetValueAtIndex(list.value, i)));
            const Owned<CFDataRef> data(SecCertificateCopyData(certificate));

            if (!data.value) {
                continue;
            }

            std::string der(reinterpret_cast<const char *>(CFDataGetBytePtr(data.value)),
                            static_cast<std::size_t>(CFDataGetLength(data.value)));

            if (certificates.contains(der)) {
                continue;
            }

            // Every certificate of the system domain is a trusted root.
            const auto decided = domain == kSecTrustSettingsDomainSystem
                                         ? Decision::trusted
                                         : decision(certificate, domain);

            if (decided != Decision::none) {
                certificates.emplace(std::move(der), decided == Decision::trusted);
            }
        }
    }

    std::string pem;

    for (const auto &[der, trusted] : certificates) {
        if (trusted) {
            append_pem_certificate(
                    pem, {reinterpret_cast<const unsigned char *>(der.data()), der.size()});
        }
    }

    if (pem.empty()) {
        throw VoyemuError("DOWNLOAD_TRUST", "the Security framework has no trusted root "
                                            "certificates");
    }

    return pem;
}
} // namespace voyemu::os
