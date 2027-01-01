#include "core/farm.h"

#include <cwchar>
#include <cstdlib>

#include "core/util.h"

namespace ffg {

namespace {

std::vector<std::string> parse_csv_line(const std::string& line) {
    std::vector<std::string> out;
    std::string cur;
    bool in_quotes = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char ch = line[i];
        if (in_quotes) {
            if (ch == '"') {
                if (i + 1 < line.size() && line[i + 1] == '"') {
                    cur.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                cur.push_back(ch);
            }
        } else if (ch == '"') {
            in_quotes = true;
        } else if (ch == ',') {
            out.push_back(cur);
            cur.clear();
        } else {
            cur.push_back(ch);
        }
    }
    out.push_back(cur);
    return out;
}

// Windows cannot use these in a file name; nicknames are otherwise kept verbatim
// so the file matches the in-game name exactly.
std::wstring sanitize_name(const std::string& utf8) {
    std::wstring w = utf8_to_wide(trim(utf8));
    static const wchar_t* bad = L"\\/:*?\"<>|";
    std::wstring out;
    out.reserve(w.size());
    for (wchar_t ch : w) {
        if (ch < 32 || wcschr(bad, ch) != nullptr)
            out.push_back(L'_');
        else
            out.push_back(ch);
    }
    while (!out.empty() && (out.back() == L' ' || out.back() == L'.')) out.pop_back();
    if (out.size() > 80) out.resize(80);
    return out;
}

}  // namespace

std::string nickname_for(const std::string& prefix, int start, int index, int pad) {
    if (prefix.empty() || start <= 0) return std::string();
    const int n = start + (index > 0 ? index : 0);
    std::string num = std::to_string(n);
    const int width = pad < 1 ? 1 : pad;
    while (static_cast<int>(num.size()) < width) num.insert(num.begin(), '0');
    return prefix + num;
}

std::string csv_escape(const std::string& s) {
    bool need = false;
    for (char ch : s) {
        if (ch == ',' || ch == '"' || ch == '\n' || ch == '\r') {
            need = true;
            break;
        }
    }
    if (!need) return s;
    std::string out;
    out.reserve(s.size() + 2);
    out.push_back('"');
    for (char ch : s) {
        if (ch == '"') out.push_back('"');
        out.push_back(ch);
    }
    out.push_back('"');
    return out;
}

std::string guest_csv_header() {
    return "uid,password,openid,package,app_name,created_at,nickname,level";
}

std::string guest_csv_row(const FarmedGuest& g) {
    return csv_escape(g.uid) + "," + csv_escape(g.password) + "," + csv_escape(g.openid) + "," +
           csv_escape(g.package) + "," + csv_escape(g.app_name) + "," + csv_escape(g.created_at) + "," +
           csv_escape(g.nickname) + "," + std::to_string(g.level);
}

std::vector<FarmedGuest> load_farmed_guests(const std::filesystem::path& dir) {
    std::vector<FarmedGuest> out;
    auto text = read_file_text(dir / L"guest_ids.csv");
    if (!text) return out;
    bool first = true;
    for (const auto& raw : split_lines(*text)) {
        const std::string line = trim_right(raw);
        if (trim(line).empty()) continue;
        auto f = parse_csv_line(line);
        if (first) {
            first = false;
            if (!f.empty() && f[0] == "uid") continue;  // header
        }
        if (f.size() < 6 || f[0].empty()) continue;
        FarmedGuest g;
        g.uid = f[0];
        g.password = f[1];
        g.openid = f[2];
        g.package = f[3];
        g.app_name = f[4];
        g.created_at = f[5];
        if (f.size() >= 7) g.nickname = f[6];  // added later: older rows stay readable
        if (f.size() >= 8) g.level = std::atoi(f[7].c_str());  // level column, same story
        out.push_back(std::move(g));
    }
    return out;
}

GuestSaveStatus save_farmed_guest(const std::filesystem::path& dir, const FarmedGuest& g, std::string* error) {
    if (g.uid.empty()) {
        if (error) *error = "Guest UID is empty";
        return GuestSaveStatus::Error;
    }
    for (char ch : g.uid) {
        if (ch < '0' || ch > '9') {
            if (error) *error = "Guest UID contains invalid characters: " + g.uid;
            return GuestSaveStatus::Error;
        }
    }
    if (!ensure_dir(dir)) {
        if (error) *error = "Cannot create folder: " + path_utf8(dir);
        return GuestSaveStatus::Error;
    }
    for (const auto& existing : load_farmed_guests(dir)) {
        if (existing.uid == g.uid) return GuestSaveStatus::Duplicate;
    }

    const std::filesystem::path csv = dir / L"guest_ids.csv";
    std::string content;
    if (auto old = read_file_text(csv); old && !old->empty()) {
        content = *old;
        // Files written before the newest column carry an older header (6 or 7
        // fields).  Rows now have 8, so the header is upgraded once to keep the
        // columns lined up when the CSV is opened in a spreadsheet.
        const size_t nl = content.find('\n');
        const std::string head = trim_right(nl == std::string::npos ? content : content.substr(0, nl));
        if (starts_with(head, "uid") && head != guest_csv_header()) {
            const std::string tail = nl == std::string::npos ? std::string("\n") : content.substr(nl);
            content = guest_csv_header() + tail;
        }
        if (content.back() != '\n') content.push_back('\n');
    } else {
        content = guest_csv_header() + "\n";
    }
    content += guest_csv_row(g) + "\n";
    if (!write_file_atomic(csv, content)) {
        if (error) *error = "Cannot write " + path_utf8(csv);
        return GuestSaveStatus::Error;
    }

    // Named guests get "<nickname> Configuration.txt" so the file itself says
    // which Guest ID it belongs to; unnamed ones keep the UID-based name.
    const std::wstring stem = g.nickname.empty() ? (L"guest_" + utf8_to_wide(g.uid))
                                                 : (sanitize_name(g.nickname) + L" Configuration");
    const std::filesystem::path detail = dir / (stem + L".txt");
    std::string info;
    if (!g.nickname.empty()) info += "guest_name: " + g.nickname + "\n";
    info += "guest_uid: " + g.uid + "\n";
    info += "guest_password: " + g.password + "\n";
    info += "openid: " + g.openid + "\n";
    info += "package: " + g.package + "\n";
    info += "game: " + g.app_name + "\n";
    info += "created_at: " + g.created_at + "\n";
    if (g.level > 0) info += "level: " + std::to_string(g.level) + "\n";
    if (!write_file_atomic(detail, info)) {
        if (error) *error = "Cannot write " + path_utf8(detail);
        return GuestSaveStatus::Error;
    }
    return GuestSaveStatus::Saved;
}

bool save_guest_proof(const std::filesystem::path& dir, const std::string& label,
                      const std::vector<uint8_t>& png, std::string* error) {
    if (png.empty()) {
        if (error) *error = "Screenshot is empty";
        return false;
    }
    std::wstring stem = sanitize_name(label);
    if (stem.empty()) stem = L"guest";
    const std::filesystem::path out = dir / (stem + L" proof.png");
    if (!ensure_dir(dir)) {
        if (error) *error = "Cannot create folder: " + path_utf8(dir);
        return false;
    }
    if (!write_file_atomic(out, png)) {
        if (error) *error = "Cannot write " + path_utf8(out);
        return false;
    }
    return true;
}

}  // namespace ffg
