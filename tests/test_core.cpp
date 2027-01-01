// Core unit tests for FF Guest Reset (no UI).  Run from the project root:
//   tests_core.exe tests/data
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>

#include "core/adb.h"
#include "core/backup.h"
#include "core/config.h"
#include "core/crypto.h"
#include "core/farm.h"
#include "core/ocr.h"
#include "core/json.h"
#include "core/updater.h"
#include "core/util.h"

using namespace ffg;

static int g_fail = 0, g_pass = 0;

#define CHECK(cond)                                                              \
    do {                                                                         \
        if (cond) {                                                              \
            ++g_pass;                                                            \
        } else {                                                                 \
            ++g_fail;                                                            \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);          \
        }                                                                        \
    } while (0)

#define CHECK_EQ(a, b)                                                                                     \
    do {                                                                                                   \
        auto _va = (a);                                                                                    \
        auto _vb = (b);                                                                                    \
        if (_va == _vb) {                                                                                  \
            ++g_pass;                                                                                      \
        } else {                                                                                           \
            ++g_fail;                                                                                      \
            std::printf("FAIL %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b);                             \
        }                                                                                                  \
    } while (0)

static void test_util_json() {
    CHECK_EQ(sha256_hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    CHECK_EQ(sha256_hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(sha256_hex("The quick brown fox jumps over the lazy dog"),
             std::string("d7a8fbb307d7809469ca9abcb0082e4f8d5651e46d3cdb762d02d0bf37c9e592"));

    auto b64 = base64_encode(std::string_view("hello\x01\x02\xff world", 14));
    auto dec = base64_decode(b64);
    CHECK(dec.has_value());
    CHECK(dec && std::string(dec->begin(), dec->end()) == std::string("hello\x01\x02\xff world", 14));
    CHECK(!base64_decode("!!!notbase64").has_value());

    auto j = Json::parse(R"({"a": 1, "b": [true, false, null, "x\ny"], "u": "caf\u00e9 \ud83d\ude00"})");
    CHECK(j.has_value());
    if (j) {
        CHECK_EQ(j->get_int("a"), 1);
        CHECK(j->find("b") && j->find("b")->as_array().size() == 4);
        CHECK_EQ(j->find("u")->as_string(), std::string("caf\xC3\xA9 \xF0\x9F\x98\x80"));
        auto round = Json::parse(j->dump(2));
        CHECK(round.has_value() && *round == *j);
    }
    CHECK(!Json::parse("{bad}").has_value());
    CHECK(!Json::parse("{\"a\": 1,}").has_value());
    CHECK(!Json::parse("[1,2] trailing").has_value());

    CHECK_EQ(utf8_to_wide("abc"), std::wstring(L"abc"));
    CHECK_EQ(wide_to_utf8(utf8_to_wide("caf\xC3\xA9")), std::string("caf\xC3\xA9"));
    CHECK_EQ(trim("  hi \r\n"), std::string("hi"));
    CHECK_EQ(to_hex(std::vector<uint8_t>{0x0a, 0xff}), std::string("0aff"));
    CHECK_EQ(ellipsize_middle("1234567890", 8), std::string("123…7890"));
    CHECK_EQ(ellipsize_middle("short", 8), std::string("short"));
}

static void test_versions_urls() {
    CHECK(is_valid_version("1.0.0"));
    CHECK(is_valid_version("10.20.30.40"));
    CHECK(!is_valid_version("1"));
    CHECK(!is_valid_version("v1.0.0"));
    CHECK(!is_valid_version("1.0.0-beta"));
    CHECK(!is_valid_version("1..0"));
    CHECK(compare_versions("1.10.0", "1.9.9") > 0);
    CHECK(compare_versions("1.0.0", "1.0") == 0);
    CHECK(compare_versions("2.0.0", "1.99.99") > 0);
    CHECK(compare_versions("1.0.1", "1.0.0") > 0);

    CHECK(is_valid_update_url("https://updates.example.com/ffgr/latest.json"));
    CHECK(is_valid_update_url("http://127.0.0.1:8765/latest.json"));
    CHECK(is_valid_update_url("http://localhost:8765/latest.json"));
    CHECK(!is_valid_update_url("http://example.com/latest.json"));
    CHECK(!is_valid_update_url("ftp://example.com/x"));
    CHECK(!is_valid_update_url(""));
}

static void test_manifest(const std::string& data_dir) {
    auto text = read_file_text(path_from_utf8(data_dir) / L"latest_test.json");
    CHECK(text.has_value());
    if (!text) return;
    UpdateInfo info;
    std::string err;
    CHECK(parse_update_manifest(*text, info, &err));
    if (err.empty()) {
        CHECK_EQ(info.version, std::string("1.1.0"));
        CHECK_EQ(info.size, 16ULL);
        CHECK_EQ(info.sha256, std::string("74228703d2d0dcf060d50f1046edb9d7273d901e50b728afd50a4d42be752674"));
        CHECK_EQ(info.published, std::string("2026-12-27T00:00:00Z"));
        CHECK_EQ(info.notes, std::string("Test release notes\n- line two\nUnicode check: caf\xC3\xA9 \xE2\x9C\x93"));
        // canonical payload must match what Python signed
        std::string payload = build_update_payload(info);
        CHECK_EQ(payload, std::string("ffgr-update-v1\n1.1.0\n2026-12-27T00:00:00Z\n"
                                      "74228703d2d0dcf060d50f1046edb9d7273d901e50b728afd50a4d42be752674\n16\n"
                                      "https://updates.example.com/ffgr/FF-Guest-Reset-1.1.0.exe\n\nTest release notes\n"
                                      "- line two\nUnicode check: caf\xC3\xA9 \xE2\x9C\x93"));
    }

    // Tamper with signed fields -> must be rejected.
    {
        std::string tampered = replace_all(*text, "Test release notes", "Evil release notes");
        UpdateInfo bad;
        std::string e;
        CHECK(!parse_update_manifest(tampered, bad, &e));
        CHECK(e.find("signature") != std::string::npos);
    }
    {
        std::string tampered = replace_all(*text, "\"size\": 16", "\"size\": 17");
        UpdateInfo bad;
        CHECK(!parse_update_manifest(tampered, bad));
    }
    {
        std::string tampered = replace_all(*text, "https://updates.example.com", "http://updates.example.com");
        UpdateInfo bad;
        CHECK(!parse_update_manifest(tampered, bad));
    }
    {
        std::string tampered = replace_all(*text, "\"schema\": 1", "\"schema\": 2");
        UpdateInfo bad;
        CHECK(!parse_update_manifest(tampered, bad));
    }
}

static void make_fake_backup(const fs::path& dir, const std::string& guest, std::string* manifest_out = nullptr) {
    ensure_dir(dir);
    std::vector<uint8_t> gz = {0x1F, 0x8B, 0x08, 0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08};
    CHECK(write_file_bytes(dir / L"shared_prefs.tar.gz", gz));
    BackupRecord rec;
    rec.schema = 2;
    rec.app = "FF Guest Reset";
    rec.app_version = "1.0.0";
    rec.package = "com.dts.freefiremax";
    rec.app_name = "Free Fire MAX";
    rec.created_at = "2026-12-27T01:02:03";
    rec.created_unix = 1798326123;
    rec.guest_uid = guest;
    rec.guest_password = "pw";
    rec.openid = "abc123";
    rec.backup_folder = path_utf8(dir.filename());
    auto add = [&](const std::string& rel) {
        auto bytes = read_file_bytes(dir / path_from_utf8(rel));
        CHECK(bytes.has_value());
        if (!bytes) return;
        rec.files.push_back({rel, bytes->size(), sha256_hex(bytes->data(), bytes->size())});
    };
    CHECK(write_file_text(dir / L"info.json", backup_info_json(rec)));
    add("shared_prefs.tar.gz");
    add("info.json");
    std::string manifest = backup_manifest_json(rec);
    CHECK(write_file_text(dir / L"backup_manifest.json", manifest));
    CHECK(write_file_text(dir / L"manifest.sha256", sha256_hex(manifest) + "\n"));
    if (manifest_out) *manifest_out = manifest;
}

static void test_backup() {
    fs::path root = fs::path(exe_dir()) / L"test_backup_tmp";
    remove_all_quiet(root);
    ensure_dir(root);
    fs::path b1 = root / L"com.dts.freefiremax_8621313131_20261227-010203";
    make_fake_backup(b1, "8621313131");
    auto v = verify_backup_dir(b1);
    CHECK(v.ok);
    CHECK_EQ(v.files_checked, 2u);
    CHECK_EQ(v.record.guest_uid, std::string("8621313131"));
    CHECK(!v.manifest_sha256.empty());

    // Tamper with a backed up file -> size mismatch or hash mismatch.
    {
        fs::path b2 = root / L"tampered_hash";
        make_fake_backup(b2, "111");
        auto p = b2 / L"info.json";
        std::string t = *read_file_text(p);
        t[0] = t[0] == '{' ? '[' : '{';
        write_file_text(p, t);
        auto r = verify_backup_dir(b2);
        CHECK(!r.ok);
    }
    // Tamper with manifest -> manifest.sha256 mismatch.
    {
        fs::path b3 = root / L"tampered_manifest";
        make_fake_backup(b3, "222");
        auto p = b3 / L"backup_manifest.json";
        write_file_text(p, *read_file_text(p) + " ");
        auto r = verify_backup_dir(b3);
        CHECK(!r.ok);
        CHECK(r.error.find("manifest") != std::string::npos);
    }
    // Missing file.
    {
        fs::path b4 = root / L"missing_file";
        make_fake_backup(b4, "333");
        std::error_code ec;
        fs::remove(b4 / L"shared_prefs.tar.gz", ec);
        auto r = verify_backup_dir(b4);
        CHECK(!r.ok);
    }
    // Legacy backup folder (info.json only) is still listed.
    {
        fs::path legacy = root / L"com.dts.freefiremax_8616304796_20261225-204102";
        ensure_dir(legacy);
        write_file_text(legacy / L"info.json",
                        R"({"package":"com.dts.freefiremax","backed_up_at":"20261225_204102","guest":{"guest_uid":"8616304796"}})");
    }
    auto list = scan_backups(root);
    CHECK_EQ(list.size(), 2u);
    if (list.size() >= 2) {
        CHECK_EQ(list[0].name, std::string("com.dts.freefiremax_8621313131_20261227-010203"));
        CHECK(list[0].verified && !list[0].legacy);
        CHECK_EQ(list[0].guest_uid, std::string("8621313131"));
        CHECK_EQ(list[0].guest_password, std::string("pw"));
        CHECK_EQ(list[0].app_name, std::string("Free Fire MAX"));
        CHECK_EQ(list[0].created_at, std::string("2026-12-27T01:02:03"));
        CHECK(list[1].legacy);
        CHECK_EQ(list[1].guest_uid, std::string("8616304796"));
        CHECK(list[1].guest_password.empty());
    }
    remove_all_quiet(root);
}

static void test_old_guest_validation() {
    BackupRecord rec;
    rec.schema = 2;
    rec.app_name = "Free Fire MAX";
    rec.package = "com.dts.freefiremax";
    rec.guest_uid = "8631300604";
    rec.guest_password = "ACE5AF36D1124F7FEC8A4FEE15EEA759DA654FE338ECCA8F46011E0CC850C52F";
    std::string why;

    // Matching game, UID and password is accepted.
    CHECK(validate_old_guest(rec, "com.dts.freefiremax", "8631300604", rec.guest_password, &why));
    // A password is optional: an empty wanted password still matches.
    CHECK(validate_old_guest(rec, "com.dts.freefiremax", "8631300604", "", &why));
    // An empty backup password cannot be compared, so any wanted password is accepted.
    {
        BackupRecord no_pw = rec;
        no_pw.guest_password.clear();
        CHECK(validate_old_guest(no_pw, "com.dts.freefiremax", "8631300604", "anything", &why));
    }
    // Wrong game is rejected with a readable reason.
    CHECK(!validate_old_guest(rec, "com.dts.freefireth", "8631300604", "", &why));
    CHECK(why.find("Free Fire MAX") != std::string::npos);
    // Wrong UID is rejected.
    CHECK(!validate_old_guest(rec, "com.dts.freefiremax", "8621313131", "", &why));
    CHECK(why.find("8631300604") != std::string::npos);
    // Wrong password is rejected.
    CHECK(!validate_old_guest(rec, "com.dts.freefiremax", "8631300604", "WRONGPW", &why));
    CHECK(why.find("password") != std::string::npos);
    // Backups without a guest ID or from an older schema cannot be used.
    {
        BackupRecord no_guest = rec;
        no_guest.guest_uid.clear();
        CHECK(!validate_old_guest(no_guest, "com.dts.freefiremax", "", "", &why));
    }
    {
        BackupRecord old_schema = rec;
        old_schema.schema = 1;
        CHECK(!validate_old_guest(old_schema, "com.dts.freefiremax", "8631300604", "", &why));
    }
    {
        BackupRecord no_pkg = rec;
        no_pkg.package.clear();
        CHECK(!validate_old_guest(no_pkg, "com.dts.freefiremax", "8631300604", "", &why));
    }
}

static void test_device_parsers() {
    auto devs = Adb::parse_devices("List of devices attached\nemulator-5554\tdevice\n127.0.0.1:5555\toffline\n\n");
    CHECK_EQ(devs.size(), 2u);
    CHECK(devs.size() == 2 && devs[0].first == "emulator-5554" && devs[0].second == "device");
    CHECK(devs.size() == 2 && devs[1].second == "offline");

    auto ext = Device::parse_ext_listing("guest100067.dat\nguest2.dat\nfoo.txt\nguestX.dat\n");
    CHECK_EQ(ext.size(), 2u);
    CHECK_EQ(Device::ext_uid(R"({"guest_account_info":{"com.garena.msdk.guest_uid":"8621313131"}})"),
             std::string("8621313131"));
    CHECK_EQ(Device::ext_uid(R"({"guest_account_info":{"com.garena.msdk.guest_uid":8621313132}})"),
             std::string("8621313132"));
    CHECK_EQ(Device::ext_uid(R"({"com.garena.msdk.guest_uid":"999")"), std::string("999"));

    std::string dump =
        "AuthenticatorDescription {type=com.garena.msdk100067max}, ComponentInfo{com.dts.freefiremax/"
        "com.garena.auth.MaxAuth}\n"
        "AuthenticatorDescription {type=com.garena.msdk100067}, ComponentInfo{com.dts.freefireth/"
        "com.garena.auth.Auth}\n"
        "AuthenticatorDescription {type=com.google}, ComponentInfo{com.google.android.gms/com.google.auth}\n";
    auto tmax = Device::parse_account_types(dump, "com.dts.freefiremax");
    CHECK_EQ(tmax.size(), 1u);
    CHECK(tmax.size() == 1 && tmax[0] == "com.garena.msdk100067max");
    auto tfallback = Device::parse_account_types("", "com.dts.freefiremax");
    CHECK(tfallback.size() == 1 && tfallback[0] == "com.garena.msdk100067max");
    auto tff = Device::parse_account_types("", "com.dts.freefireth");
    CHECK(tff.size() == 1 && tff[0] == "com.garena.msdk100067");

    std::string rows_out =
        "DB:/data/system_ce/0/accounts_ce.db\n"
        "1|8616304796|com.garena.msdk100067max\n"
        "2|someone@gmail.com|com.google\n"
        "garbage line\n"
        "DB:/data/system_de/0/accounts_de.db\n"
        "7|8616304796|com.garena.msdk100067max\n";
    auto rows = Device::parse_account_rows(rows_out);
    CHECK_EQ(rows.size(), 3u);
    if (rows.size() == 3) {
        CHECK_EQ(rows[0].db, std::string("/data/system_ce/0/accounts_ce.db"));
        CHECK_EQ(rows[0].id, std::string("1"));
        CHECK_EQ(rows[0].name, std::string("8616304796"));
        CHECK_EQ(rows[0].type, std::string("com.garena.msdk100067max"));
        CHECK_EQ(rows[2].db, std::string("/data/system_de/0/accounts_de.db"));
    }
    CHECK(Device::is_garena_type("com.garena.msdk100067"));
    CHECK(!Device::is_garena_type("com.google"));

    std::tm tmv{};
    tmv.tm_year = 2026 - 1900;
    tmv.tm_mon = 12 - 1;
    tmv.tm_mday = 27;
    tmv.tm_hour = 1;
    tmv.tm_min = 2;
    tmv.tm_sec = 3;
    tmv.tm_isdst = -1;
    CHECK_EQ(parse_unix_from_backup_name("com.dts.freefiremax_8621313131_20261227-010203"),
             static_cast<int64_t>(std::mktime(&tmv)));
}

static void test_config() {
    // Android ID is never rotated, and GAID rotation is opt-in.
    CHECK(!AppConfig::defaults().rotate_gaid);

    fs::path dir = fs::path(exe_dir()) / L"test_config_tmp";
    remove_all_quiet(dir);
    ensure_dir(dir);
#ifdef _WIN32
    _putenv_s("FFGR_CONFIG_DIR", path_utf8(dir).c_str());
#else
    setenv("FFGR_CONFIG_DIR", path_utf8(dir).c_str(), 1);
#endif

    // v3 configs carrying rotate_gaid/rotate_ids true are migrated to opt-out,
    // and an empty saved feed URL falls back to the URL embedded at build time.
    CHECK(write_file_text(config_file(),
                          R"({"config_version":3,"backup_dir":"C:\\b","update_url":"","rotate_gaid":true,"rotate_ids":true})"));
    AppConfig migrated = AppConfig::load();
    CHECK(!migrated.rotate_gaid);
    CHECK_EQ(migrated.update_url, std::string(FFGR_DEFAULT_UPDATE_URL));

    // A custom saved feed URL survives the migration.
    CHECK(write_file_text(config_file(),
                          R"({"config_version":3,"update_url":"https://updates.example.com/ffgr/latest.json"})"));
    CHECK_EQ(AppConfig::load().update_url, std::string("https://updates.example.com/ffgr/latest.json"));

    // v4 configs keep an explicit opt-in choice.
    CHECK(write_file_text(config_file(), R"({"config_version":4,"rotate_gaid":true})"));
    CHECK(AppConfig::load().rotate_gaid);

    // v5 configs (and the saved output) no longer carry a window size.
    CHECK(write_file_text(config_file(),
                          R"({"config_version":5,"rotate_gaid":false,"window_width":960,"window_height":700})"));
    CHECK(!AppConfig::load().rotate_gaid);
    // Saving writes v5 and keeps rotate_ids false for older builds.
    AppConfig saved = AppConfig::defaults();
    CHECK(saved.save());
    AppConfig loaded = AppConfig::load();
    CHECK(!loaded.rotate_gaid);
    auto text = read_file_text(config_file());
    CHECK(text && text->find("\"config_version\": 5") != std::string::npos);
    CHECK(text && text->find("\"rotate_ids\": false") != std::string::npos);
    CHECK(text && text->find("window_width") == std::string::npos);
    CHECK(text && text->find("window_height") == std::string::npos);

    // Guest farm settings round-trip through config.json.
    AppConfig fc = AppConfig::defaults();
    CHECK_EQ(fc.farm_count, 3);
    CHECK(fc.farm_auto_tap);
    fc.guest_ids_dir = "C:\\ids";
    fc.farm_count = 7;
    fc.farm_auto_tap = false;
    fc.farm_tap_x = 42.5;
    fc.farm_tap_y = 77.0;
    fc.farm_game = 1;
    CHECK(fc.save());
    AppConfig fl = AppConfig::load();
    CHECK_EQ(fl.guest_ids_dir, std::string("C:\\ids"));
    CHECK_EQ(fl.farm_count, 7);
    CHECK(!fl.farm_auto_tap);
    CHECK(fl.farm_tap_x > 42.49 && fl.farm_tap_x < 42.51);
    CHECK(fl.farm_tap_y > 76.99 && fl.farm_tap_y < 77.01);
    CHECK_EQ(fl.farm_game, 1);

#ifdef _WIN32
    _putenv_s("FFGR_CONFIG_DIR", "");
#else
    unsetenv("FFGR_CONFIG_DIR");
#endif
    remove_all_quiet(dir);
}

static void test_helpers() {
    CHECK_EQ(format_bytes(512), std::string("512 B"));
    CHECK_EQ(format_bytes(2048), std::string("2.0 KB"));
    CHECK_EQ(format_bytes(5 * 1024 * 1024), std::string("5.00 MB"));
    auto u = uuid4();
    CHECK_EQ(u.size(), 36u);
    CHECK_EQ(u[14], '4');
    CHECK_EQ(sanitize_component("a/b:c*?"), std::string("a_b_c__"));
    CHECK(is_valid_version(current_version()));
}

static void test_ocr_level() {
    // A synthetic 1600x900 lobby frame: dark background with the level drawn into
    // the avatar badge rectangle using the reader's own templates.
    const int W = 1600, H = 900, S = W * 4;
    std::vector<uint8_t> px(static_cast<size_t>(S) * H, 0x10);
    auto put = [&](int x, int y) {
        uint8_t* p = &px[static_cast<size_t>(y) * S + static_cast<size_t>(x) * 4];
        p[0] = p[1] = p[2] = 0xF0;
        p[3] = 0xFF;
    };
    auto digit = [&](int dx, int d) {
        for (int r = 0; r < 12; ++r)
            for (int c = 0; c < 8; ++c)
                if (ocr_digit_art(d, r)[c] == '#') {
                    put(dx + c, 43 + r * 2);
                    put(dx + c, 44 + r * 2);
                }
    };
    digit(55, 2);
    digit(64, 3);
    CHECK_EQ(ocr_level_from_bgra(px.data(), W, H, S), 23);
    std::fill(px.begin(), px.end(), 0x10);
    digit(55, 7);
    CHECK_EQ(ocr_level_from_bgra(px.data(), W, H, S), 7);
    std::fill(px.begin(), px.end(), 0x10);
    CHECK_EQ(ocr_level_from_bgra(px.data(), W, H, S), 0);  // empty badge
    for (int y = 43; y < 67; ++y)                          // popup covering it
        for (int x = 55; x < 72; ++x) put(x, y);
    CHECK_EQ(ocr_level_from_bgra(px.data(), W, H, S), 0);

    // The level rides along in the CSV and the per-guest configuration file.
    fs::path lv_dir = fs::path(exe_dir()) / L"test_farm_level";
    FarmedGuest g;
    g.uid = "8600000009";
    g.password = "pw";
    g.openid = "oi";
    g.package = "com.dts.freefiremax";
    g.app_name = "Free Fire MAX";
    g.created_at = "2026-01-01 09:00:00";
    g.nickname = "Rajshahi-047";
    g.level = 5;
    CHECK(save_farmed_guest(lv_dir, g) == GuestSaveStatus::Saved);
    auto rows = load_farmed_guests(lv_dir);
    CHECK_EQ(rows.size(), 1u);
    CHECK_EQ(rows[0].level, 5);
    auto txt = read_file_text(lv_dir / L"Rajshahi-047 Configuration.txt");
    CHECK(txt && txt->find("level: 5") != std::string::npos);
    std::error_code ec;
    fs::remove_all(lv_dir, ec);
}

static void test_farm_saving() {
    // CSV escaping and row formatting.
    CHECK_EQ(csv_escape("plain"), std::string("plain"));
    CHECK_EQ(csv_escape("a,b"), std::string("\"a,b\""));
    CHECK_EQ(csv_escape("say \"hi\""), std::string("\"say \"\"hi\"\"\""));
    FarmedGuest g;
    g.uid = "8625834874";
    g.password = "pw123";
    g.openid = "abc123";
    g.package = "com.dts.freefiremax";
    g.app_name = "Free Fire MAX";
    g.created_at = "2026-12-28 10:00:00";
    CHECK_EQ(guest_csv_row(g),
             std::string("8625834874,pw123,abc123,com.dts.freefiremax,Free Fire MAX,2026-12-28 10:00:00,,0"));

    fs::path dir = fs::path(exe_dir()) / L"test_farm_tmp";
    remove_all_quiet(dir);
    std::string err;
    CHECK(save_farmed_guest(dir, g, &err) == GuestSaveStatus::Saved);
    CHECK(file_exists(dir / L"guest_ids.csv"));
    CHECK(file_exists(dir / L"guest_8625834874.txt"));
    auto info = read_file_text(dir / L"guest_8625834874.txt");
    CHECK(info && info->find("guest_uid: 8625834874") != std::string::npos);
    CHECK(info && info->find("guest_password: pw123") != std::string::npos);

    // Same UID again is a duplicate and is not appended twice.
    CHECK(save_farmed_guest(dir, g, &err) == GuestSaveStatus::Duplicate);
    auto loaded = load_farmed_guests(dir);
    CHECK_EQ(loaded.size(), 1u);
    if (loaded.size() == 1) {
        CHECK_EQ(loaded[0].uid, g.uid);
        CHECK_EQ(loaded[0].password, g.password);
        CHECK_EQ(loaded[0].openid, g.openid);
        CHECK_EQ(loaded[0].package, g.package);
        CHECK_EQ(loaded[0].app_name, g.app_name);
        CHECK_EQ(loaded[0].created_at, g.created_at);
    }

    // Second guest, with a comma in the name to exercise CSV quoting.
    FarmedGuest g2 = g;
    g2.uid = "8625834875";
    g2.app_name = "Free Fire, MAX";
    CHECK(save_farmed_guest(dir, g2, &err) == GuestSaveStatus::Saved);
    loaded = load_farmed_guests(dir);
    CHECK_EQ(loaded.size(), 2u);
    if (loaded.size() == 2) CHECK_EQ(loaded[1].app_name, std::string("Free Fire, MAX"));

    // Invalid UIDs are rejected.
    FarmedGuest bad = g;
    bad.uid = "12ab";
    CHECK(save_farmed_guest(dir, bad, &err) == GuestSaveStatus::Error);
    bad.uid.clear();
    CHECK(save_farmed_guest(dir, bad, &err) == GuestSaveStatus::Error);

    // Older CSV files have no nickname column; their rows must still load.
    {
        fs::path old_dir = fs::path(exe_dir()) / L"test_farm_old";
        remove_all_quiet(old_dir);
        ensure_dir(old_dir);
        write_file_atomic(old_dir / L"guest_ids.csv",
                          std::string("8600000001,pw,oi,com.dts.freefiremax,Free Fire MAX,2026-01-01 09:00:00\n"));
        auto rows = load_farmed_guests(old_dir);
        CHECK_EQ(rows.size(), 1u);
        if (!rows.empty()) {
            CHECK_EQ(rows[0].uid, std::string("8600000001"));
            CHECK(rows[0].nickname.empty());
        }
        remove_all_quiet(old_dir);
    }

    // A stale 6-column header is upgraded when the next guest is appended, and the
    // rows that were already there survive the rewrite.
    {
        fs::path up_dir = fs::path(exe_dir()) / L"test_farm_upgrade";
        remove_all_quiet(up_dir);
        ensure_dir(up_dir);
        write_file_atomic(up_dir / L"guest_ids.csv",
                          std::string("uid,password,openid,package,app_name,created_at\n"
                                      "8600000003,pw,oi,com.dts.freefiremax,Free Fire MAX,2026-01-01 09:00:00\n"));
        FarmedGuest newer;
        newer.uid = "8600000004";
        newer.password = "pw2";
        newer.openid = "oi2";
        newer.package = "com.dts.freefiremax";
        newer.app_name = "Free Fire MAX";
        newer.created_at = "2027-01-01 10:00:00";
        newer.nickname = "Rajshahi-042";
        std::string uerr;
        CHECK(save_farmed_guest(up_dir, newer, &uerr) == GuestSaveStatus::Saved);
        auto csv = read_file_text(up_dir / L"guest_ids.csv");
        CHECK(csv && csv->substr(0, guest_csv_header().size()) == guest_csv_header());
        auto rows = load_farmed_guests(up_dir);
        CHECK_EQ(rows.size(), 2u);
        if (rows.size() == 2) {
            CHECK_EQ(rows[0].uid, std::string("8600000003"));
            CHECK(rows[0].nickname.empty());
            CHECK_EQ(rows[1].nickname, std::string("Rajshahi-042"));
        }
        remove_all_quiet(up_dir);
    }

    // effective_guest_ids_dir honours FFGR_GUEST_IDS_DIR.
    _putenv_s("FFGR_GUEST_IDS_DIR", path_utf8(dir).c_str());
    CHECK(effective_guest_ids_dir(AppConfig::defaults()) == dir);
    _putenv_s("FFGR_GUEST_IDS_DIR", "");
    remove_all_quiet(dir);
}

static void test_farm_naming() {
    // Name series: prefix + zero-padded running number.
    CHECK_EQ(nickname_for("Rajshahi-", 41, 0), std::string("Rajshahi-041"));
    CHECK_EQ(nickname_for("Rajshahi-", 41, 4), std::string("Rajshahi-045"));
    CHECK_EQ(nickname_for("Rajshahi-", 99, 1), std::string("Rajshahi-100"));
    CHECK_EQ(nickname_for("Rajshahi-", 41, 0, 0), std::string("Rajshahi-41"));
    CHECK(nickname_for("", 41, 0).empty());
    CHECK(nickname_for("Rajshahi-", 0, 0).empty());

    // Typing goes through a POSIX shell, so the text is single-quoted.
    CHECK_EQ(Device::escape_input_text("Rajshahi-041"), std::string("'Rajshahi-041'"));
    CHECK_EQ(Device::escape_input_text("Two Words"), std::string("'Two Words'"));
    CHECK_EQ(Device::escape_input_text("a'b"), std::string("'a'\\''b'"));
    CHECK(Device::escape_input_text("\n\t").empty());

    // A named guest is stored as "<nickname> Configuration.txt" and round-trips
    // through the CSV, so the ID and its configuration can always be matched.
    fs::path dir = fs::path(exe_dir()) / L"test_farm_named";
    remove_all_quiet(dir);
    FarmedGuest g;
    g.uid = "8625834880";
    g.password = "abcd1234";
    g.openid = "open-1";
    g.package = "com.dts.freefiremax";
    g.app_name = "Free Fire MAX";
    g.created_at = "2027-01-01 10:00:00";
    g.nickname = "Rajshahi-041";
    std::string err;
    CHECK(save_farmed_guest(dir, g, &err) == GuestSaveStatus::Saved);
    CHECK(file_exists(dir / L"Rajshahi-041 Configuration.txt"));
    CHECK(!file_exists(dir / L"guest_8625834880.txt"));
    auto info = read_file_text(dir / L"Rajshahi-041 Configuration.txt");
    CHECK(info && info->find("guest_name: Rajshahi-041") != std::string::npos);
    CHECK(info && info->find("guest_uid: 8625834880") != std::string::npos);
    auto rows = load_farmed_guests(dir);
    CHECK_EQ(rows.size(), 1u);
    if (!rows.empty()) {
        CHECK_EQ(rows[0].nickname, std::string("Rajshahi-041"));
        CHECK_EQ(rows[0].uid, g.uid);
    }

    // Unsafe characters are replaced instead of breaking the file name.
    FarmedGuest weird = g;
    weird.uid = "8625834881";
    weird.nickname = "bad/name:here";
    CHECK(save_farmed_guest(dir, weird, &err) == GuestSaveStatus::Saved);
    CHECK(file_exists(dir / L"bad_name_here Configuration.txt"));

    // Proof screenshots land next to the configuration under the same label.
    const std::vector<uint8_t> png{0x89, 'P', 'N', 'G', 0x0d, 0x0a, 0x1a, 0x0a};
    CHECK(save_guest_proof(dir, "Rajshahi-041", png, &err));
    CHECK(file_exists(dir / L"Rajshahi-041 proof.png"));
    auto saved_png = read_file_bytes(dir / L"Rajshahi-041 proof.png");
    CHECK(saved_png && saved_png->size() == png.size());
    CHECK(!save_guest_proof(dir, "Rajshahi-041", {}, &err));
    remove_all_quiet(dir);
}

static void test_wm_size_parser() {
    auto p = Device::parse_wm_size("Physical size: 1080x1920\n");
    CHECK_EQ(p.first, 1080);
    CHECK_EQ(p.second, 1920);
    auto o = Device::parse_wm_size("Physical size: 1080x1920\nOverride size: 1920x1080\n");
    CHECK_EQ(o.first, 1920);
    CHECK_EQ(o.second, 1080);
    auto bad = Device::parse_wm_size("");
    CHECK_EQ(bad.first, 0);
    CHECK_EQ(bad.second, 0);
}

// FFGR_OFFLINE must make the emulator unreachable even on a machine that has an
// emulator installed, so a UI-only run can never reset a live account.
static void test_offline_mode() {
    _putenv_s("FFGR_OFFLINE", "");
    CHECK(!offline_mode());
    _putenv_s("FFGR_OFFLINE", "0");
    CHECK(!offline_mode());
    _putenv_s("FFGR_OFFLINE", "false");
    CHECK(!offline_mode());
    _putenv_s("FFGR_OFFLINE", "off");
    CHECK(!offline_mode());
    _putenv_s("FFGR_OFFLINE", "1");
    CHECK(offline_mode());
    CHECK(!find_adb().has_value());
    _putenv_s("FFGR_OFFLINE", "");
}

#include "core/weather.h"
static void test_weather_solar() {
    // Solar model: Rajshahi late-December sunrise ~06:50, sunset ~17:40 local.
    auto si = ffg::solar_info(2026, 12, 29, 12.0);
    CHECK(si.sunrise_hour > 5.5 && si.sunrise_hour < 7.5);
    CHECK(si.sunset_hour > 16.5 && si.sunset_hour < 18.5);
    CHECK(si.sunset_hour > si.sunrise_hour);
    CHECK(si.elevation_deg > 30.0 && si.elevation_deg < 60.0);  // winter solar noon
    CHECK(si.day);
    auto night = ffg::solar_info(2026, 12, 29, 0.0);
    CHECK(!night.day);
    CHECK(night.elevation_deg < -20.0);
    auto sum = ffg::solar_info(2026, 6, 21, 12.0);
    CHECK(sum.elevation_deg > 75.0);          // summer sun nearly overhead
    CHECK(sum.sunset_hour > si.sunset_hour);  // longer day in June
    // WMO weather-code mapping.
    CHECK(ffg::sky_kind_for_code(0) == ffg::SkyKind::Clear);
    CHECK(ffg::sky_kind_for_code(2) == ffg::SkyKind::PartlyCloudy);
    CHECK(ffg::sky_kind_for_code(45) == ffg::SkyKind::Fog);
    CHECK(ffg::sky_kind_for_code(63) == ffg::SkyKind::Rain);
    CHECK(ffg::sky_kind_for_code(95) == ffg::SkyKind::Thunderstorm);
    // Climate fallback stays plausible when offline.
    CHECK(ffg::seasonal_default(1, 5.0).temp_c < 20.0);  // cool winter dawn
    CHECK(ffg::seasonal_default(7, 14.0).kind == ffg::SkyKind::Rain);  // monsoon
    int y = 0, mo = 0, d = 0;
    double hh = -1.0;
    ffg::dhaka_now(y, mo, d, hh);
    CHECK(hh >= 0.0 && hh < 24.0);
    CHECK(mo >= 1 && mo <= 12);
}

static void test_weather_qa_overrides() {
    // FFGR_FORCE_MONTH / _DAY / _HOUR pin the Dhaka clock for screenshot QA.
    _putenv_s("FFGR_FORCE_MONTH", "1");
    _putenv_s("FFGR_FORCE_DAY", "15");
    _putenv_s("FFGR_FORCE_HOUR", "6.0");
    int y = 0, mo = 0, d = 0;
    double hh = -1.0;
    ffg::dhaka_now(y, mo, d, hh);
    CHECK(mo == 1);
    CHECK(d == 15);
    CHECK(hh > 5.99 && hh < 6.01);

    // FFGR_FORCE_WMO_CODE synthesizes a matching live observation.
    _putenv_s("FFGR_FORCE_WMO_CODE", "45");  // winter fog at dawn
    auto fog = ffg::weather_snapshot();
    CHECK(fog.valid);
    CHECK(fog.kind == ffg::SkyKind::Fog);
    CHECK(fog.visibility_m < 2000.0);
    CHECK(ffg::weather_source_text() == "Forced QA observation");

    _putenv_s("FFGR_FORCE_WMO_CODE", "95");  // monsoon thunderstorm at midday
    auto storm = ffg::weather_snapshot();
    CHECK(storm.kind == ffg::SkyKind::Thunderstorm);
    CHECK(storm.cloud_cover > 90.0);

    _putenv_s("FFGR_FORCE_WMO_CODE", "0");  // clear summer night
    auto clr = ffg::weather_snapshot();
    CHECK(clr.kind == ffg::SkyKind::Clear);

    // FFGR_FORCE_SEASONAL exercises the expired-cache climate fallback.
    _putenv_s("FFGR_FORCE_WMO_CODE", "");
    _putenv_s("FFGR_FORCE_SEASONAL", "1");
    _putenv_s("FFGR_FORCE_MONTH", "7");
    _putenv_s("FFGR_FORCE_HOUR", "14");
    auto seas = ffg::weather_snapshot();
    CHECK(!seas.valid);
    CHECK(seas.kind == ffg::SkyKind::Rain);  // monsoon climate model
    CHECK(ffg::weather_source_text() == "Forced QA climate model");

    // Clear every override so later tests see the real clock.
    _putenv_s("FFGR_FORCE_SEASONAL", "");
    _putenv_s("FFGR_FORCE_MONTH", "");
    _putenv_s("FFGR_FORCE_DAY", "");
    _putenv_s("FFGR_FORCE_HOUR", "");
}

int main(int argc, char** argv) {
    std::string data_dir = argc > 1 ? argv[1] : "tests/data";
    test_util_json();
    test_weather_solar();
    test_weather_qa_overrides();
    test_versions_urls();
    test_manifest(data_dir);
    test_backup();
    test_old_guest_validation();
    test_device_parsers();
    test_config();
    test_helpers();
    test_farm_saving();
    test_ocr_level();
    test_farm_naming();
    test_wm_size_parser();
    test_offline_mode();
    std::printf("\n%d passed, %d failed\n", g_pass, g_fail);
    return g_fail == 0 ? 0 : 1;
}
