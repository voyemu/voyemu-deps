#include "error.hpp"
#include "root_certificates.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <wincrypt.h>

namespace voyemu::os {
// The certificates of the ROOT system store of the current user, which also shows those of the
// local machine and of group policy.
std::string read_root_certificates() {
    const HCERTSTORE store = CertOpenSystemStoreW(0, L"ROOT");

    if (!store) {
        throw VoyemuError("DOWNLOAD_TRUST", "system ROOT certificate store unavailable: error " +
                                                    std::to_string(GetLastError()));
    }

    std::string pem;
    PCCERT_CONTEXT certificate = nullptr;

    while ((certificate = CertEnumCertificatesInStore(store, certificate)) != nullptr) {
        if (certificate->dwCertEncodingType & X509_ASN_ENCODING) {
            append_pem_certificate(pem, {certificate->pbCertEncoded, certificate->cbCertEncoded});
        }
    }

    CertCloseStore(store, 0);

    return pem;
}
} // namespace voyemu::os
