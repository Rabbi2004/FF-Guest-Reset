#include "core/farm.h"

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

}  // namespace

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
    return "uid,password,openid,package,app_name,created_at";
}

std::string guest_csv_row(const FarmedGuest& g) {
    return csv_escape(g.uid) + "," + csv_escape(g.password) + "," + csv_escape(g.openid) + "," +
           csv_escape(g.package) + "," + csv_escape(g.app_name) + "," + csv_escape(g.created_at);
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
        if (content.back() != '\n') content.push_back('\n');
    } else {
        content = guest_csv_header() + "\n";
    }
    content += guest_csv_row(g) + "\n";
    if (!write_file_atomic(csv, content)) {
        if (error) *error = "Cannot write " + path_utf8(csv);
        return GuestSaveStatus::Error;
    }

    const std::filesystem::path detail = dir / (L"guest_" + utf8_to_wide(g.uid) + L".txt");
    std::string info;
    info += "guest_uid: " + g.uid + "\n";
    info += "guest_password: " + g.password + "\n";
    info += "openid: " + g.openid + "\n";
    info += "package: " + g.package + "\n";
    info += "game: " + g.app_name + "\n";
    info += "created_at: " + g.created_at + "\n";
    if (!write_file_atomic(detail, info)) {
        if (error) *error = "Cannot write " + path_utf8(detail);
        return GuestSaveStatus::Error;
    }
    return GuestSaveStatus::Saved;
}

}  // namespace ffg
