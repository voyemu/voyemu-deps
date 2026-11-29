#pragma once
// The private files of AdmissionStore behind one interface. admission.cpp holds the file names and
// the write protocol of every host; admission_posix.cpp and admission_windows.cpp hold only the
// primitives on the held store directory of their host.
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>

namespace voyemu::api::admission {
// The largest record of the store.
inline constexpr std::size_t record_limit = 8 * 1024 * 1024;

// The files of one request in the store: its locked reservation, its state record and the new state
// record before it replaces the old one.
inline std::string reservation_file(const std::string &name) {
    return name + ".lock";
}

inline std::string state_file(const std::string &name) {
    return name + ".json";
}

inline std::string pending_state_file(const std::string &name) {
    return name + ".pending";
}

[[noreturn]] void fail();
// Opens the private store directory, creating it when create is set; throws on a foreign or linked
// directory.
void open_store_directory(const std::filesystem::path &store, bool create);
// Whether the store holds the reservation of name; throws on any other failure than its absence.
bool reservation_exists(const std::filesystem::path &store, const std::string &name);
// Whether the store directory holds an entry called file; throws on any other failure than its
// absence. Host primitive.
bool store_entry_exists(const std::filesystem::path &store, const std::string &file);

// The reservation of one request, held under its exclusive lock while the object lives.
class Reservation {
public:
    // Creates the reservation when create is set and none exists, else opens the existing one, then
    // flushes the store directory: the durable entry is a fail-closed reservation after a crash.
    Reservation(const std::filesystem::path &store, const std::string &name, bool create);
    Reservation(const Reservation &) = delete;
    Reservation &operator=(const Reservation &) = delete;
    // Whether this object created the reservation.
    bool created() const;
    std::string read_reservation();
    void write_reservation(const std::string &text);
    // The state record of the request, none before the first one.
    std::optional<std::string> read_state();
    // Writes the new state record durably under its pending name, replaces the state record with it
    // and flushes the store directory.
    void write_state(const std::string &text);

private:
    struct Impl;

    struct ImplDelete {
        void operator()(Impl *impl) const noexcept;
    };

    // The host primitives on the held store directory. open() opens or creates the locked
    // reservation file. create_durable() creates file as a new private file with text flushed to
    // the device, failing when it exists. replace() atomically gives from the name to, replacing an
    // existing to. read_entry() reads file, none when it is absent. flush_directory() makes the
    // entries of the store directory durable.
    static Impl *open(const std::filesystem::path &store, const std::string &file, bool create);
    void create_durable(const std::string &file, const std::string &text);
    void replace(const std::string &from, const std::string &to);
    std::optional<std::string> read_entry(const std::string &file);
    void flush_directory();

    std::string name_;
    std::unique_ptr<Impl, ImplDelete> impl_;
};
} // namespace voyemu::api::admission
