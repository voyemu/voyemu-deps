#include "qmp_client.hpp"
#include "error.hpp"

namespace voyemu::session_detail {
namespace {
Json message(const std::string &line) {
    auto value = Json::parse(line, nullptr, false);

    return value.is_object() ? value : Json{};
}
} // namespace

QmpClient::QmpClient(std::unique_ptr<QmpStream> stream, std::function<void()> owner)
    : stream_(std::move(stream)), verify_owner_(std::move(owner)) {
    verify_owner();

    if (!message(stream_->read_line(read_timeout_ms)).contains("QMP")) {
        throw VoyemuError("QMP_GREETING", "invalid server");
    }

    verify_owner();
    query("qmp_capabilities", nullptr, "QMP_CAPABILITIES");
}

void QmpClient::verify_owner() const {
    if (verify_owner_) {
        verify_owner_();
    }
}

Json QmpClient::query(std::string_view command, const Json &arguments, const std::string &code) {
    return exchange(command, arguments, code, code);
}

Json QmpClient::change(std::string_view command, const Json &arguments, const std::string &code) {
    verify_owner();

    return exchange(command, arguments, code, code + "_UNKNOWN");
}

Json QmpClient::exchange(std::string_view command, const Json &arguments, const std::string &code,
                         const std::string &missing) {
    const auto id = "voyemu-" + std::to_string(++sequence_);
    Json request{{"execute", command}, {"id", id}};

    if (!arguments.is_null()) {
        request["arguments"] = arguments;
    }

    stream_->write(request.dump() + "\n", read_timeout_ms);

    for (unsigned i = 0; i < reply_bound; ++i) {
        const auto reply = message(stream_->read_line(read_timeout_ms));

        if (reply.is_null()) {
            throw VoyemuError(missing.c_str(), std::string(command) + " reply malformed");
        }

        if (!reply.contains("id") || reply.at("id") != id) {
            continue; // An event or the reply to another id.
        }

        if (reply.contains("error")) {
            throw VoyemuError(code.c_str(), std::string(command) + " rejected");
        }

        if (!reply.contains("return")) {
            throw VoyemuError(missing.c_str(), std::string(command) + " reply malformed");
        }

        return reply.at("return");
    }

    throw VoyemuError(missing.c_str(), std::string(command) + " reply missing");
}

bool qnx_qmp_continue(QmpClient &qmp, const QnxCheckpoint &checkpoint,
                      const std::function<void(const std::string &roms)> &restore_boot_roms) {
    if (checkpoint.resume) {
        const auto migration = qmp.query("query-migrate", nullptr, "QNX_CHECKPOINT");
        const auto status = qmp.query("query-status", nullptr, "QNX_CHECKPOINT");

        if (checkpoint.external_ram && migration.value("status", std::string{"none"}) == "none") {
            if (!status.contains("running") || !status.at("running").is_boolean() ||
                status.at("running").get<bool>() ||
                status.value("status", std::string{}) != "inmigrate") {
                throw VoyemuError("QNX_CACHE_RAM", "deferred guest must remain paused");
            }

            const auto roms = qmp.query("human-monitor-command", {{"command-line", "info roms"}},
                                        "QNX_CHECKPOINT");

            if (!roms.is_string()) {
                throw VoyemuError("QNX_CHECKPOINT", "info roms reply malformed");
            }

            restore_boot_roms(roms.get<std::string>());
            qmp.change("migrate-set-parameters", {{"mode", "cpr-reboot"}}, "QNX_CHECKPOINT");
            qmp.change("migrate-set-capabilities",
                       {{"capabilities",
                         Json::array({{{"capability", "x-ignore-shared"}, {"state", true}}})}},
                       "QNX_CHECKPOINT");
            qmp.change("migrate-incoming",
                       {{"uri", "file:" + (checkpoint.directory / "vmstate.bin").string()}},
                       "QNX_CHECKPOINT");

            return false;
        }

        if (!qnx_checkpoint_migration_ready(migration, status)) {
            return false;
        }
    }

    qmp.change("cont", nullptr, "QMP_CONT");

    return true;
}

void qnx_qmp_set_paused(QmpClient &qmp, bool paused) {
    qmp.change(paused ? "stop" : "cont", nullptr, "QNX_PERSISTENCE");
    const auto status = qmp.query("query-status", nullptr, "QNX_PERSISTENCE");

    if (!status.contains("running") || !status.at("running").is_boolean() ||
        status.at("running").get<bool>() == paused) {
        throw VoyemuError("QNX_PERSISTENCE", "QMP pause state unverified");
    }

    qmp.verify_owner();
}
} // namespace voyemu::session_detail
