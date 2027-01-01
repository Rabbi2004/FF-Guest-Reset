// Guest Farm: options and persistence for automatically created guest IDs.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ffg {

// One guest ID created by the farm.  Stored in <folder>/guest_ids.csv and as a
// readable <folder>/guest_<uid>.txt file.
struct FarmedGuest {
    std::string uid;
    std::string password;
    std::string openid;
    std::string package;
    std::string app_name;
    std::string created_at;  // local time "YYYY-MM-DD HH:MM:SS"
};

// How one farm run should behave.  The folder itself comes from
// effective_guest_ids_dir(cfg).
struct FarmRunOptions {
    std::string package;
    std::string app_name;
    int target_count = 3;                   // guest IDs to create; 0 = until stopped
    double watch_timeout_sec = 150.0;       // max wait per cycle for the new guest ID
    double poll_sec = 2.0;                  // guest pref polling interval
    bool auto_tap = true;                   // tap the Guest login spot while waiting
    double tap_x_pct = 50.0;                // tap X as % of screen width
    double tap_y_pct = 84.0;                // tap Y as % of screen height
    double tap_first_delay_sec = 22.0;      // wait after launch before the first tap
    double tap_interval_sec = 5.0;          // repeat delay between taps
};

enum class GuestSaveStatus { Saved, Duplicate, Error };

std::string csv_escape(const std::string& s);
std::string guest_csv_header();
std::string guest_csv_row(const FarmedGuest& g);

// Saves a farmed guest into `dir`:
//  - creates the folder if needed;
//  - skips the append when the UID is already in guest_ids.csv (Duplicate);
//  - appends one row to guest_ids.csv (with header when new);
//  - writes a readable guest_<uid>.txt with UID, password, OpenID and time.
GuestSaveStatus save_farmed_guest(const std::filesystem::path& dir, const FarmedGuest& g,
                                  std::string* error = nullptr);

// Reads every saved guest from guest_ids.csv (empty when the file is missing).
std::vector<FarmedGuest> load_farmed_guests(const std::filesystem::path& dir);

}  // namespace ffg
