#include "os/https_curl.hpp"
#include "core/download.hpp"
#include "core/process.hpp"
#include "os/root_certificates.hpp"
#include "os/socket.hpp"
#include <atomic>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>
#include <stdexcept>
#include <string>
#include <thread>
#include <tuple>

using namespace voyemu;

namespace {
std::string read_file(const std::filesystem::path &path) {
    std::ifstream input(path, std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(input), std::istreambuf_iterator<char>()};

    if (!input.good() && !input.eof()) {
        throw std::runtime_error("fixture unreadable: " + path.string());
    }

    return text;
}

// A local HTTPS server on the pinned Mbed TLS with the fixture certificate for 127.0.0.1.
class Server {
public:
    explicit Server(const std::filesystem::path &fixtures) {
        if (sockets_.error() || psa_crypto_init() != PSA_SUCCESS) {
            throw std::runtime_error("TLS server libraries unavailable");
        }

        mbedtls_x509_crt_init(&certificate_);
        mbedtls_pk_init(&key_);
        mbedtls_ssl_config_init(&config_);
        // Mbed TLS parses PEM text with its terminating NUL.
        const auto pem = read_file(fixtures / "server.pem");
        const auto der = read_file(fixtures / "server-key.der");

        if (mbedtls_x509_crt_parse(&certificate_,
                                   reinterpret_cast<const unsigned char *>(pem.c_str()),
                                   pem.size() + 1) != 0 ||
            mbedtls_pk_parse_key(&key_, reinterpret_cast<const unsigned char *>(der.data()),
                                 der.size(), nullptr, 0) != 0 ||
            mbedtls_ssl_config_defaults(&config_, MBEDTLS_SSL_IS_SERVER,
                                        MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0 ||
            mbedtls_ssl_conf_own_cert(&config_, &certificate_, &key_) != 0) {
            throw std::runtime_error("TLS server identity rejected");
        }

        listener_ = os::open_stream_socket(AF_INET);
        sockaddr_in address{};
        address.sin_family = AF_INET;
        address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        os::SocketLength size = sizeof address;

        if (listener_ == os::no_socket ||
            !os::bind_socket(listener_, reinterpret_cast<sockaddr *>(&address), sizeof address) ||
            !os::listen_socket(listener_, 8) ||
            !os::socket_name(listener_, reinterpret_cast<sockaddr *>(&address), &size)) {
            throw std::runtime_error("TLS server socket failed");
        }

        port_ = ntohs(address.sin_port);
        thread_ = std::thread([this] {
            serve();
        });
    }

    ~Server() {
        stop_ = true;
        thread_.join();
        os::close_socket(listener_);
        mbedtls_ssl_config_free(&config_);
        mbedtls_pk_free(&key_);
        mbedtls_x509_crt_free(&certificate_);
    }

    Server(const Server &) = delete;
    Server &operator=(const Server &) = delete;

    std::string url(const std::string &path) const {
        return "https://127.0.0.1:" + std::to_string(port_) + path;
    }

    static std::string body() {
        std::string text;

        for (unsigned i = 0; text.size() < 300000; ++i) {
            text += "pinned body " + std::to_string(i) + "\n";
        }

        return text;
    }

private:
    static int send(void *context, const unsigned char *data, std::size_t size) {
        const auto sent = os::send_socket(*static_cast<os::SocketHandle *>(context),
                                          reinterpret_cast<const char *>(data), size);

        return sent < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : static_cast<int>(sent);
    }

    static int receive(void *context, unsigned char *data, std::size_t size) {
        const auto received = os::receive_socket(*static_cast<os::SocketHandle *>(context),
                                                 reinterpret_cast<char *>(data), size);

        return received < 0 ? MBEDTLS_ERR_SSL_INTERNAL_ERROR : static_cast<int>(received);
    }

    void serve() {
        while (!stop_) {
            if (os::poll_socket(listener_, false, 100) != 1) {
                continue;
            }

            auto client = os::accept_socket(listener_);

            if (client != os::no_socket) {
                os::suppress_socket_signal(client);
                answer(client);
                os::close_socket(client);
            }
        }
    }

    void answer(os::SocketHandle &client) {
        mbedtls_ssl_context session;

        mbedtls_ssl_init(&session);
        int handshake = mbedtls_ssl_setup(&session, &config_);

        if (handshake == 0) {
            mbedtls_ssl_set_bio(&session, &client, send, receive, nullptr);

            do {
                handshake = mbedtls_ssl_handshake(&session);
            } while (handshake == MBEDTLS_ERR_SSL_WANT_READ ||
                     handshake == MBEDTLS_ERR_SSL_WANT_WRITE);
        }

        if (handshake == 0) {
            respond(session);
            mbedtls_ssl_close_notify(&session);
        }

        mbedtls_ssl_free(&session);
    }

    void respond(mbedtls_ssl_context &session) {
        std::string request;
        unsigned char buffer[4096];

        while (request.find("\r\n\r\n") == std::string::npos) {
            const int count = mbedtls_ssl_read(&session, buffer, sizeof buffer);

            if (count == MBEDTLS_ERR_SSL_WANT_READ || count == MBEDTLS_ERR_SSL_WANT_WRITE) {
                continue;
            }

            if (count <= 0) {
                return;
            }

            request.append(reinterpret_cast<const char *>(buffer), static_cast<std::size_t>(count));
        }

        const auto path = request.substr(4, request.find(' ', 4) - 4);
        std::string status = "200 OK", headers, content = body();

        if (path == "/missing") {
            status = "404 Not Found";
            content = "missing";
        } else if (path == "/redirect-http") {
            status = "302 Found";
            headers = "Location: http://127.0.0.1:" + std::to_string(port_) + "/ok\r\n";
            content.clear();
        } else if (path == "/redirect-https") {
            status = "302 Found";
            headers = "Location: /ok\r\n";
            content.clear();
        } else if (path == "/redirect-loop") {
            status = "302 Found";
            headers = "Location: /redirect-loop\r\n";
            content.clear();
        } else if (path == "/busy") {
            status = "429 Too Many Requests";
            headers = "Retry-After: 1\r\n";
            content = "slow down";
        } else if (path == "/unavailable" || (path == "/busy-once" && !busy_once_++)) {
            status = "503 Service Unavailable";
            headers = path == "/busy-once" ? "Retry-After: 1\r\n" : "";
            content = "later";
        } else if (path == "/github-618") {
            status = "618 Unknown";
            content = "later";
        } else if (path == "/authorized" &&
                   request.find("\r\nAuthorization: Bearer QQ==\r\n") == std::string::npos) {
            status = "403 Forbidden";
            content = "header missing";
        }

        const auto response = "HTTP/1.1 " + status + "\r\n" + headers +
                              "Content-Length: " + std::to_string(content.size()) +
                              "\r\nConnection: close\r\n\r\n" + content;

        for (std::size_t sent = 0; sent < response.size();) {
            const int count = mbedtls_ssl_write(
                    &session, reinterpret_cast<const unsigned char *>(response.data() + sent),
                    response.size() - sent);

            if (count == MBEDTLS_ERR_SSL_WANT_READ || count == MBEDTLS_ERR_SSL_WANT_WRITE) {
                continue;
            }

            if (count <= 0) {
                return;
            }

            sent += static_cast<std::size_t>(count);
        }
    }

    os::SocketLibrary sockets_;
    mbedtls_x509_crt certificate_{};
    mbedtls_pk_context key_{};
    mbedtls_ssl_config config_{};
    unsigned busy_once_ = 0;
    os::SocketHandle listener_ = os::no_socket;
    unsigned short port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

// The body of a GET through the pinned curl, or the failure prefixed by "!".
std::string get(const Server &server, const std::string &path,
                const std::vector<std::string> &headers, const std::string &trust) {
    std::string body;

    try {
        os::https_get_trusting(trust, path.starts_with("http") ? path : server.url(path), headers,
                               [&](std::string_view bytes) {
                                   body.append(bytes);
                               });
    } catch (const std::runtime_error &error) {
        return "!" + std::string(error.what());
    }

    return body;
}

// Sets an environment variable of this process; an empty value removes it.
void set_environment(const char *name, const char *value) {
#ifdef _WIN32
    _putenv_s(name, value);
#else
    if (*value) {
        setenv(name, value, 1);
    } else {
        unsetenv(name);
    }
#endif
}

void check(bool value, const std::string &message) {
    if (!value) {
        throw std::runtime_error(message);
    }
}
} // namespace

int main(int argc, char **argv) {
    try {
        if (argc != 2) {
            throw std::runtime_error("usage: https_curl_test FIXTURES");
        }

        const std::filesystem::path fixtures = argv[1];

        // The local server is reached directly whatever proxy the test host configures.
        for (const auto *name :
             {"https_proxy", "HTTPS_PROXY", "all_proxy", "ALL_PROXY", "no_proxy", "NO_PROXY"}) {
            set_environment(name, "");
        }

        const Server server(fixtures);
        const auto trust = read_file(fixtures / "server.pem");
        check(get(server, "/ok", {}, trust) == Server::body(), "trusted HTTPS body differs");
        check(get(server, "/redirect-https", {}, trust) == Server::body(),
              "HTTPS redirect not followed");
        check(get(server, "/redirect-loop", {}, trust).starts_with("!DOWNLOAD_HTTP:"),
              "endless redirects followed");
        // The size of the final response arrives before its body.
        std::uint64_t announced = 0;
        std::string order;
        os::https_get_trusting(
                trust, server.url("/redirect-https"), {},
                [&](std::string_view) {
                    order += order.ends_with('B') ? "" : "B";
                },
                [&](std::uint64_t total) {
                    announced = total;
                    order += 'L';
                });
        check(announced == Server::body().size() && order == "LB",
              "response size not announced before the body");
        check(get(server, "/authorized", {"Authorization: Bearer QQ=="}, trust) == Server::body(),
              "request header not sent");
        check(get(server, "/missing", {}, trust).starts_with("!DOWNLOAD_HTTP:"),
              "error status accepted");
        check(get(server, "/redirect-http", {}, trust).starts_with("!DOWNLOAD_HTTP:"),
              "redirect to plain HTTP followed");
        check(get(server, "http://127.0.0.1:1/ok", {}, trust).starts_with("!DOWNLOAD_HTTP:"),
              "plain HTTP accepted");
        // Neither the root certificate authorities of the host nor an unrelated certificate trust
        // the fixture certificate.
        check(get(server, "/ok", {}, os::root_certificates()).starts_with("!DOWNLOAD_HTTP:"),
              "untrusted certificate accepted through the host authorities");
        std::string unrelated;
        const unsigned char der[] = {0x30, 0x03, 0x02, 0x01, 0x01};
        os::append_pem_certificate(unrelated, der);
        check(unrelated == "-----BEGIN CERTIFICATE-----\nMAMCAQE=\n-----END CERTIFICATE-----\n",
              "PEM encoding differs");
        check(get(server, "/ok", {}, unrelated).starts_with("!DOWNLOAD_HTTP:"),
              "authorities without the server certificate accepted");

        // HTTP 429 and server errors, including the 618 of GitHub release downloads, report the
        // Retry-After delay, or -1 without one.
        for (const auto &[path, code, delay] :
             {std::tuple<const char *, long, long long>{"/busy", 429, 1},
              std::tuple<const char *, long, long long>{"/unavailable", 503, -1},
              std::tuple<const char *, long, long long>{"/github-618", 618, -1}}) {
            bool busy = false;
            try {
                os::https_get_trusting(trust, server.url(path), {}, [](std::string_view) {});
            } catch (const os::HttpsBusy &error) {
                busy = error.status == code && error.retry_after_seconds == delay &&
                       std::string_view(error.what()).starts_with("DOWNLOAD_HTTP:");
            }

            check(busy, std::string("busy server response not reported: ") + path);
        }

        // The proxy of the environment carries the transfer unless no_proxy exempts the host; a
        // proxy that refuses the connection leaves the host unreachable.
        set_environment("https_proxy", "http://127.0.0.1:1");
        bool proxied = false;
        try {
            os::https_get_trusting(trust, server.url("/ok"), {}, [](std::string_view) {});
        } catch (const os::HttpsFailure &error) {
            proxied = error.kind == os::HttpsFailure::Kind::unreachable;
        }

        check(proxied, "https_proxy not used");
        set_environment("no_proxy", "127.0.0.1");
        check(get(server, "/ok", {}, trust) == Server::body(), "no_proxy not honoured");
        set_environment("https_proxy", "");
        set_environment("no_proxy", "");

        bool stopped = false;
        try {
            os::https_get_trusting(trust, server.url("/ok"), {}, [](std::string_view) {
                throw std::logic_error("sink stop");
            });
        } catch (const std::logic_error &) {
            stopped = true;
        }

        check(stopped, "sink exception lost");
        // The pinned download verifies and publishes the bytes that curl received.
        const auto cache = std::filesystem::canonical(std::filesystem::temp_directory_path()) /
                           ("voyemu-https-curl-" + random_token());
        struct Cleanup {
            std::filesystem::path path;

            ~Cleanup() {
                std::error_code ignored;
                std::filesystem::remove_all(path, ignored);
            }
        } cleanup{cache};
        const DownloadPin pin{server.url("/ok"), sha256_bytes(Server::body()), 1 << 20};
        const auto blob = download_pinned(
                pin, cache, false, 0, [&](const DownloadPin &requested, const DownloadSink &sink) {
                    os::https_get_trusting(trust, requested.url, {}, sink);
                });
        check(!blob.cached && blob.bytes == Server::body().size() &&
                      sha256_file(blob.file) == pin.sha256,
              "pinned download through curl differs");
        // The pinned download waits out a busy server and then receives the body.
        const DownloadPin busy{server.url("/busy-once"), pin.sha256, 1 << 20};
        const auto retried =
                download_pinned(busy, cache / "busy", false, 0,
                                [&](const DownloadPin &requested, const DownloadSink &sink) {
                                    os::https_get_trusting(trust, requested.url, {}, sink);
                                });
        check(!retried.cached && sha256_file(retried.file) == pin.sha256,
              "pinned download after HTTP 503 differs");
        std::cout << "local HTTPS through the pinned curl and Mbed TLS passed\n";

        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';

        return 1;
    }
}
