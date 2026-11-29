#include "error.hpp"
#include "session_internal.hpp"

// The QMP command channel of the owned QNX engine on every host: continuing the paused engine,
// with or without a checkpoint, and pausing it for persistence. session_posix.cpp and
// session_windows.cpp only connect to the endpoint and check that it belongs to the engine.
namespace voyemu {
using namespace session_detail;

bool Session::continue_qnx_guest() {
    // No guest instruction runs until the shutdown cause stream of the generation is subscribed.
    if (!connect_qnx_shutdown_monitor()) {
        return false;
    }

    std::function<void()> verify_owner;
    auto stream = connect_qnx_qmp(verify_owner);

    if (!stream) {
        return false;
    }

    QmpClient qmp(std::move(stream), verify_owner);
    const auto restore_boot_roms = [this](const std::string &roms) {
        restore_qnx_checkpoint_boot_roms(
                qnx_checkpoint_,
                std::filesystem::path(expand_session_path(
                        cluster_spec_.at("ram").get<std::string>(), directory_, session_id_)),
                roms);
    };

    // A checkpoint engine continues only from a completed incoming migration.
    if (!qnx_qmp_continue(qmp, qnx_checkpoint_, restore_boot_roms)) {
        return false;
    }

    if (qnx_checkpoint_.resume) {
        logging::write(logging::Level::info, "qnx", "checkpoint.vm_ready",
                       {{"host_elapsed_ms", std::chrono::duration<double, std::milli>(
                                                    std::chrono::steady_clock::now() - qnx_started_)
                                                    .count()}});
    }

    qmp_cont_ = true;

    return true;
}

void Session::set_qnx_persistence_paused(bool paused) {
    if (!qnx_.alive()) {
        throw VoyemuError("QNX_PERSISTENCE", "owned QEMU unavailable");
    }

    std::function<void()> verify_owner;
    auto stream = connect_qnx_qmp(verify_owner);

    if (!stream) {
        throw VoyemuError("QMP_OWNER", "owned QEMU does not serve its QMP endpoint");
    }

    QmpClient qmp(std::move(stream), verify_owner);

    // A stop whose reply is lost may already have paused the engine.
    if (paused) {
        qnx_persistence_paused_ = true;
    }

    qnx_qmp_set_paused(qmp, paused);
    qnx_persistence_paused_ = paused;
}
} // namespace voyemu
