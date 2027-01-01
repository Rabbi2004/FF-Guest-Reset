// Guest Farm: options and persistence for automatically created guest IDs.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace ffg {

// One guest ID created by the farm.  Stored in <folder>/guest_ids.csv and as a
// readable "<nickname> Configuration.txt" (or guest_<uid>.txt when unnamed).
struct FarmedGuest {
    std::string uid;
    std::string password;
    std::string openid;
    std::string package;
    std::string app_name;
    std::string created_at;  // local time "YYYY-MM-DD HH:MM:SS"
    std::string nickname;    // in-game name typed by the farm (empty = not named)
    int level = 0;           // lobby badge level read off the proof shot (0 = not recorded)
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
    double tap_x_pct = 43.0;                // tap X as % of screen width
    double tap_y_pct = 89.0;                // tap Y as % of screen height
    double tap_first_delay_sec = 22.0;      // wait after launch before the first tap
    double tap_interval_sec = 5.0;          // repeat delay between taps

    // In-game naming + tutorial walk-through.  Disabled while `nick_prefix` is
    // empty or `nick_start` <= 0.  The game never reports its UI state, so every
    // position is a screen percentage measured on a 1600x900 emulator and every
    // step is a timed tap, finished by a proof screenshot.
    std::string nick_prefix;         // e.g. "Rajshahi-"
    int nick_start = 0;              // first number, e.g. 41 -> Rajshahi-041
    int nick_pad = 3;                // zero padding of the number
    double name_x_pct = 66.8;        // nickname field
    double name_y_pct = 43.6;
    double go_x_pct = 66.4;          // "LET'S GO!"
    double go_y_pct = 76.9;
    int go_taps = 2;                 // the first tap only closes the keyboard
    double exp_x_pct = 80.6;         // experience card ("Veteran" skips the training)
    double exp_y_pct = 47.8;
    double start_x_pct = 50.1;       // "START" below the cards
    double start_y_pct = 90.2;
    double info_x_pct = 50.1;        // "CONFIRM" on the welcome dialog
    double info_y_pct = 64.1;
    double name_screen_wait_sec = 14.0;  // after the new guest ID appears
    double type_wait_sec = 2.5;          // after tapping the field / after typing
    double go_wait_sec = 5.0;            // between the "LET'S GO!" taps
    double load_wait_sec = 18.0;         // after START, while the lobby loads
    // Default-character claim.  Checked on a live account: a fresh guest already
    // owns Dimitri and the Newbie Preset screen has him equipped in the ACTIVE
    // character-skill slot, so there is nothing to claim.  The character card is a
    // toggle - tapping it while equipped unequips the character - so these taps stay
    // off unless a real one-way claim button gets mapped in later.
    std::string claim_name = "Dimitri";
    double claim_x_pct = 0.0;
    double claim_y_pct = 0.0;
    int claim_taps = 0;
    double claim_interval_sec = 4.0;
};

// Builds the series name: prefix "Rajshahi-", start 41, index 0 -> "Rajshahi-041".
std::string nickname_for(const std::string& prefix, int start, int index, int pad = 3);

enum class GuestSaveStatus { Saved, Duplicate, Error };

std::string csv_escape(const std::string& s);
std::string guest_csv_header();
std::string guest_csv_row(const FarmedGuest& g);

// Saves a farmed guest into `dir`:
//  - creates the folder if needed;
//  - skips the append when the UID is already in guest_ids.csv (Duplicate);
//  - appends one row to guest_ids.csv (with header when new);
//  - writes a readable "<nickname> Configuration.txt" (guest_<uid>.txt when the
//    guest has no nickname) with UID, password, OpenID and time.
GuestSaveStatus save_farmed_guest(const std::filesystem::path& dir, const FarmedGuest& g,
                                  std::string* error = nullptr);

// Writes the screenshot taken after a guest was named/claimed as
// "<nickname> proof.png" so every saved ID has visual verification.
bool save_guest_proof(const std::filesystem::path& dir, const std::string& label,
                      const std::vector<uint8_t>& png, std::string* error = nullptr);

// Reads every saved guest from guest_ids.csv (empty when the file is missing).
std::vector<FarmedGuest> load_farmed_guests(const std::filesystem::path& dir);

}  // namespace ffg
