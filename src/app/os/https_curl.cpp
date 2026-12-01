#include "https_curl.hpp"
#include "error.hpp"
#include "interruption.hpp"
#include "root_certificates.hpp"
#include <curl/curl.h>
#include <exception>
#include <limits>
#include <memory>
#include <stdexcept>

namespace voyemu::os {
namespace {
struct Output {
    CURL *client;
    const std::function<void(std::string_view)> *sink;
    const std::function<void(std::uint64_t)> *length;
    bool started;
    std::exception_ptr error;
};

std::size_t write_body(char *data, std::size_t size, std::size_t count, void *opaque) noexcept {
    auto &result = *static_cast<Output *>(opaque);

    if (size && count > std::numeric_limits<std::size_t>::max() / size) {
        return 0;
    }

    try {
        // The write function receives only the body of the final response.
        if (!result.started) {
            result.started = true;
            curl_off_t total = -1;

            if (*result.length &&
                curl_easy_getinfo(result.client, CURLINFO_CONTENT_LENGTH_DOWNLOAD_T, &total) ==
                        CURLE_OK &&
                total >= 0) {
                (*result.length)(static_cast<std::uint64_t>(total));
            }
        }

        const auto bytes = size * count;
        (*result.sink)({data, bytes});

        return bytes;
    } catch (...) {
        result.error = std::current_exception();

        return 0;
    }
}

// One easy transfer driven through a multi handle, which waits on the sockets in short slices so
// that an interrupted command does not wait for a stalled transfer, also while the TLS handshake
// or the name lookup stalls, when curl calls no transfer information function.
CURLcode perform(CURL *client, const Output &output) {
    struct Multi {
        CURLM *value = curl_multi_init();
        CURL *added = nullptr;

        Multi() = default;
        Multi(const Multi &) = delete;
        Multi &operator=(const Multi &) = delete;

        ~Multi() {
            if (added) {
                curl_multi_remove_handle(value, added);
            }

            curl_multi_cleanup(value);
        }
    } multi;

    if (!multi.value || curl_multi_add_handle(multi.value, client) != CURLM_OK) {
        throw VoyemuError("DOWNLOAD_HTTP", "allocation failed");
    }

    multi.added = client;

    for (int running = 1; running;) {
        interruption::check();

        if (curl_multi_perform(multi.value, &running) != CURLM_OK ||
            (running && curl_multi_poll(multi.value, nullptr, 0, 200, nullptr) != CURLM_OK)) {
            throw VoyemuError("DOWNLOAD_HTTP", "curl transfer loop failed");
        }

        if (output.error) {
            break;
        }
    }

    int queued = 0;

    while (const auto *message = curl_multi_info_read(multi.value, &queued)) {
        if (message->msg == CURLMSG_DONE && message->easy_handle == client) {
            return message->data.result;
        }
    }

    return CURLE_ABORTED_BY_CALLBACK;
}
} // namespace

void https_get_trusting(const std::string &authorities, const std::string &url,
                        const std::vector<std::string> &headers,
                        const std::function<void(std::string_view)> &sink,
                        const std::function<void(std::uint64_t)> &length) {
    // The global initialization also starts the PSA core of Mbed TLS.
    static const bool ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;

    if (!ready) {
        throw VoyemuError("DOWNLOAD_HTTP", "curl initialization failed");
    }

    const std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> client(curl_easy_init(),
                                                                     curl_easy_cleanup);

    if (!client) {
        throw VoyemuError("DOWNLOAD_HTTP", "allocation failed");
    }

    Output output{client.get(), &sink, &length, false, {}};
    struct Headers {
        curl_slist *value = nullptr;

        Headers() = default;
        Headers(const Headers &) = delete;
        Headers &operator=(const Headers &) = delete;

        ~Headers() {
            curl_slist_free_all(value);
        }
    } list;

    for (const auto &header : headers) {
        auto *appended = curl_slist_append(list.value, header.c_str());

        if (!appended) {
            throw VoyemuError("DOWNLOAD_HTTP", "header allocation failed");
        }

        list.value = appended;
    }

    char detail[CURL_ERROR_SIZE]{};
    // curl refers to the authorities, which outlive the transfer; Mbed TLS parses them for each
    // connection.
    curl_blob trust{const_cast<char *>(authorities.data()), authorities.size(), CURL_BLOB_NOCOPY};
    auto set = [&](CURLoption option, auto value) {
        return curl_easy_setopt(client.get(), option, value);
    };

    // A proxy comes from the https_proxy, all_proxy and no_proxy environment variables; the
    // redirects stay on HTTPS.
    if (set(CURLOPT_PROTOCOLS_STR, "https") != CURLE_OK ||
        set(CURLOPT_REDIR_PROTOCOLS_STR, "https") != CURLE_OK ||
        set(CURLOPT_URL, url.c_str()) != CURLE_OK || set(CURLOPT_FOLLOWLOCATION, 1L) != CURLE_OK ||
        set(CURLOPT_MAXREDIRS, 5L) != CURLE_OK || set(CURLOPT_FAILONERROR, 1L) != CURLE_OK ||
        set(CURLOPT_CONNECTTIMEOUT, 30L) != CURLE_OK ||
        set(CURLOPT_LOW_SPEED_LIMIT, 1L) != CURLE_OK ||
        set(CURLOPT_LOW_SPEED_TIME, 60L) != CURLE_OK || set(CURLOPT_NOSIGNAL, 1L) != CURLE_OK ||
        set(CURLOPT_WRITEFUNCTION, write_body) != CURLE_OK ||
        set(CURLOPT_WRITEDATA, static_cast<void *>(&output)) != CURLE_OK ||
        set(CURLOPT_USERAGENT, "Voyemu/1.0") != CURLE_OK ||
        set(CURLOPT_ERRORBUFFER, static_cast<char *>(detail)) != CURLE_OK ||
        set(CURLOPT_CAINFO_BLOB, &trust) != CURLE_OK ||
        set(CURLOPT_PROXY_CAINFO_BLOB, &trust) != CURLE_OK ||
        (list.value && set(CURLOPT_HTTPHEADER, list.value) != CURLE_OK)) {
        throw VoyemuError("DOWNLOAD_HTTP", "curl rejected the HTTPS transfer options");
    }

    const auto result = perform(client.get(), output);

    if (output.error) {
        std::rethrow_exception(output.error);
    }

    long status = 0;
    curl_easy_getinfo(client.get(), CURLINFO_RESPONSE_CODE, &status);

    // A refusal for now or a server error, such as the HTTP 618 that GitHub release downloads
    // answer under load, is transient.
    if (status == 429 || status >= 500) {
        // Seconds of Retry-After, as delay or HTTP date; 0 when the header is absent.
        curl_off_t retry_after = 0;

        if (curl_easy_getinfo(client.get(), CURLINFO_RETRY_AFTER, &retry_after) != CURLE_OK ||
            retry_after <= 0) {
            retry_after = -1;
        }

        throw HttpsBusy(status, retry_after);
    }

    if (result != CURLE_OK || status != 200) {
        const char *reason = detail[0] ? detail : curl_easy_strerror(result);
        const auto message = "successful complete HTTPS response required: " +
                             std::string(reason ? reason : "unknown curl failure");

        if (status >= 400) {
            throw HttpsFailure(HttpsFailure::Kind::status, status, message);
        }

        // No proxy or host resolves or accepts the connection, or the transfer times out: before
        // a response while connecting, after one while the body stalls.
        if (result == CURLE_COULDNT_RESOLVE_PROXY || result == CURLE_COULDNT_RESOLVE_HOST ||
            result == CURLE_COULDNT_CONNECT ||
            (result == CURLE_OPERATION_TIMEDOUT && status == 0)) {
            throw HttpsFailure(HttpsFailure::Kind::unreachable, 0, message);
        }

        if (result == CURLE_OPERATION_TIMEDOUT) {
            throw HttpsFailure(HttpsFailure::Kind::stalled, status, message);
        }

        throw VoyemuError("DOWNLOAD_HTTP", message);
    }
}

void https_get(const std::string &url, const std::vector<std::string> &headers,
               const std::function<void(std::string_view)> &sink,
               const std::function<void(std::uint64_t)> &length) {
    https_get_trusting(root_certificates(), url, headers, sink, length);
}
} // namespace voyemu::os
