// GDJ PS5 Trainer Uploader V2.0 (Native C++20 / Win32 / WinHTTP)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <shellapi.h>

#include "../common/json.hpp"
#include "../common/mc4_parser.hpp"
#include "../common/platform_net.hpp"
#include "../common/trainer_common.hpp"
#include "../platform_win/win_ui_common.hpp"
#include "../platform_win/win_utils.hpp"
#include "resource.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;
using namespace gdj;
using namespace gdj::win;

namespace {

// PS5 Obsidian Neon 다크 테마 팔레트 (시안 A)
constexpr COLORREF COL_BG_MAIN      = RGB(8, 12, 20);     // #080c14
constexpr COLORREF COL_BG_CARD      = RGB(15, 22, 35);    // #0f1623
constexpr COLORREF COL_BG_DROP      = RGB(16, 30, 56);    // #101e38
constexpr COLORREF COL_BG_DROP_OK   = RGB(20, 83, 45);    // #14532d
constexpr COLORREF COL_BORDER       = RGB(36, 52, 82);    // #243452
constexpr COLORREF COL_TEXT_PRIMARY = RGB(238, 244, 255); // #eef4ff
constexpr COLORREF COL_TEXT_MUTED   = RGB(139, 155, 180); // #8b9bb4
constexpr COLORREF COL_TITLE_BLUE   = RGB(0, 212, 255);   // #00d4ff
constexpr COLORREF COL_ACCENT       = RGB(47, 129, 247);  // #2f81f7
constexpr COLORREF COL_ACCENT_HOV   = RGB(0, 212, 255);   // #00d4ff
constexpr COLORREF COL_SEC_BTN      = RGB(21, 30, 46);    // #151e2e
constexpr COLORREF COL_DANGER       = RGB(220, 38, 38);   // #dc2626
constexpr COLORREF COL_DANGER_HOV   = RGB(185, 28, 28);   // #b91c1c
constexpr COLORREF COL_LOG_BG       = RGB(5, 8, 14);      // #05080e
constexpr COLORREF COL_LOG_FG       = RGB(159, 179, 200); // #9fb3c8
constexpr COLORREF COL_DUP_BG       = RGB(59, 38, 8);     // #3b2608
constexpr COLORREF COL_DUP_FG       = RGB(253, 224, 71);  // #fde047
constexpr COLORREF COL_SKIP_BG      = RGB(69, 10, 10);    // #450a0a
constexpr COLORREF COL_SKIP_FG      = RGB(252, 165, 165); // #fca5a5
constexpr COLORREF COL_OK_GREEN     = RGB(74, 222, 128);  // #4ade80
constexpr COLORREF COL_WARN_YELLOW  = RGB(251, 191, 36);  // #fbbf24

constexpr int WATCH_INTERVAL_SEC = 10;

enum CtrlId {
    IDC_BTN_OPEN_GH = 2001,
    IDC_EDIT_TOKEN,
    IDC_CHK_SHOW_TOKEN,
    IDC_BTN_VERIFY_TOKEN,
    IDC_BTN_TOKEN_HELP,
    IDC_BTN_CHANGE_TOKEN,
    IDC_BTN_SYNC_SAVED,
    IDC_EDIT_WATCH_DIR,
    IDC_BTN_WATCH_BROWSE,
    IDC_BTN_WATCH_NOW,
    IDC_BTN_WATCH_TOGGLE,
    IDC_TAB_BTN_UPLOAD,
    IDC_TAB_BTN_REMOTE,
    // Tab 0
    IDC_BTN_ADD_FILES,
    IDC_BTN_ADD_FOLDER,
    IDC_BTN_REMOVE_SEL,
    IDC_BTN_CLEAR_ALL,
    IDC_BTN_DROP_ZONE,
    IDC_LV_UPLOAD,
    IDC_EDIT_TID,
    IDC_EDIT_VER,
    IDC_EDIT_EN,
    IDC_EDIT_KO,
    IDC_EDIT_CHEATS,
    IDC_BTN_LOOKUP,
    IDC_BTN_APPLY_EDIT,
    IDC_CHK_UPD_README,
    IDC_EDIT_COMMIT_MSG,
    IDC_BTN_UPLOAD,
    // Tab 1
    IDC_EDIT_REMOTE_SEARCH,
    IDC_BTN_REMOTE_SEARCH,
    IDC_BTN_REMOTE_SYNC,
    IDC_BTN_REMOTE_DEL,
    IDC_LV_REMOTE,
    // Bottom
    IDC_PROGRESS,
    IDC_EDIT_LOG,
};

enum CustomMsg {
    WM_APP_LOG = WM_APP + 50,
    WM_APP_MSGBOX,
    WM_APP_PROGRESS_RANGE,
    WM_APP_PROGRESS_POS,
    WM_APP_AUTH_DONE,
    WM_APP_README_SYNCED,
    WM_APP_LOOKUP_DONE,
    WM_APP_UPLOAD_DONE,
    WM_APP_WATCH_VISUAL,
    WM_APP_WATCH_DONE,
    WM_APP_DELETE_DONE,
};

enum TimerId {
    IDT_DROP_RESET = 101,
    IDT_WATCH_TICK = 102,
};

struct UploadItem {
    int id = 0;
    std::string local_path;
    std::string filename;
    std::string title_id;
    std::string version;
    std::string game_en;
    std::string game_ko;
    std::string cheats;
    std::vector<std::string> cheat_titles;
    bool is_dup = false;
    std::string status;
};

struct MsgBoxData {
    UINT type;
    std::wstring title;
    std::wstring text;
};

struct LookupResultMsg {
    int item_id;
    std::string game_en;
    std::string game_ko;
    bool manual_trigger;
};

struct WatchVisualMsg {
    std::string state; // off, scanning, uploading, on
    std::string text;
    COLORREF fg;
};

struct ReadmeSyncMsg {
    bool ok;
    bool silent;
    std::string err;
    std::vector<ReadmeRow> rows;
};

struct AppState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;

    // Header
    HWND lbl_title = nullptr, lbl_sub = nullptr, btn_open_gh = nullptr;

    // Auth Card
    HWND lbl_tok = nullptr, edit_tok = nullptr, chk_show_tok = nullptr, btn_verify_tok = nullptr, btn_tok_help = nullptr;
    HWND lbl_auth_saved = nullptr, btn_change_tok = nullptr, btn_sync_saved = nullptr;

    // Watch Card
    HWND lbl_watch = nullptr, edit_watch_dir = nullptr, btn_watch_browse = nullptr, btn_watch_now = nullptr, btn_watch_toggle = nullptr;
    HWND lbl_watch_badge = nullptr, lbl_watch_status = nullptr;

    // Tabs (심플한 라운드 필 탭 버튼)
    HWND btn_tab_upload = nullptr, btn_tab_remote = nullptr;
    int active_tab = 0;

    // Tab 0 (Upload)
    HWND btn_add_files = nullptr, btn_add_folder = nullptr, btn_remove_sel = nullptr, btn_clear_all = nullptr, lbl_wait_cnt = nullptr;
    HWND btn_drop_zone = nullptr;
    HWND lv_upload = nullptr;
    HWND lbl_edit_hint = nullptr;
    HWND lbl_tid = nullptr, edit_tid = nullptr, lbl_ver = nullptr, edit_ver = nullptr;
    HWND lbl_en = nullptr, edit_en = nullptr, lbl_ko = nullptr, edit_ko = nullptr, lbl_ch = nullptr, edit_ch = nullptr;
    HWND btn_lookup = nullptr, btn_apply_edit = nullptr;
    HWND chk_upd_readme = nullptr, lbl_commit = nullptr, edit_commit = nullptr, btn_upload = nullptr;

    // Tab 1 (Remote)
    HWND lbl_rem_search = nullptr, edit_rem_search = nullptr, btn_rem_search = nullptr, btn_rem_sync = nullptr;
    HWND lbl_rem_cnt = nullptr, btn_rem_del = nullptr, lbl_rem_notice = nullptr, lv_remote = nullptr;

    // Bottom
    HWND progress = nullptr, edit_log = nullptr;

    HFONT f_title = nullptr, f_ui = nullptr, f_ui_bold = nullptr, f_small = nullptr, f_small_bold = nullptr, f_mono = nullptr, f_log = nullptr;
    HBRUSH br_main = nullptr, br_card = nullptr, br_log = nullptr;

    std::string base_dir;
    std::string config_file;

    bool token_verified = false;
    std::string verified_user;
    bool is_uploading = false;
    bool is_watching = false;
    int watch_countdown = 0;
    std::string watch_last_summary;
    std::string watch_badge_state = "off";
    COLORREF watch_status_fg = COL_TEXT_MUTED;
    bool drop_zone_green = false;

    int next_item_id = 1;
    std::vector<UploadItem> items;
    std::vector<ReadmeRow> remote_rows;
    std::vector<ReadmeRow> remote_filtered;
    std::map<std::string, std::pair<std::string, std::string>> readme_cache_by_title;
    std::map<std::string, ReadmeRow> existing_files_map;
    std::map<std::string, std::string> watch_seen_sha;
    std::set<std::string> watch_logged_skips;

    bool loaded_zoomed = false;
};

AppState g;

void post_log(const std::string& msg) {
    if (!g.hwnd) return;
    PostMessageW(g.hwnd, WM_APP_LOG, 0, reinterpret_cast<LPARAM>(new std::string(msg)));
}

void post_msgbox(UINT type, const std::string& title, const std::string& text) {
    if (!g.hwnd) return;
    PostMessageW(g.hwnd, WM_APP_MSGBOX, 0, reinterpret_cast<LPARAM>(new MsgBoxData{ type, utf8_to_wide(title), utf8_to_wide(text) }));
}

void save_config() {
    if (!g.hwnd) return;
    WINDOWPLACEMENT wp{ sizeof(wp) };
    GetWindowPlacement(g.hwnd, &wp);
    bool zoomed = (wp.showCmd == SW_SHOWMAXIMIZED);
    RECT rc = wp.rcNormalPosition;
    char geom[64]{};
    std::snprintf(geom, sizeof(geom), "%dx%d+%d+%d", rc.right - rc.left, rc.bottom - rc.top, rc.left, rc.top);

    JsonValue cfg = JsonValue::object();
    cfg["token"] = trim_copy(get_window_text_utf8(g.edit_tok));
    cfg["verified"] = g.token_verified;
    cfg["user"] = g.verified_user;
    cfg["watch_dir"] = trim_copy(get_window_text_utf8(g.edit_watch_dir));
    cfg["auto_watch_enabled"] = g.is_watching;
    cfg["window_geometry"] = std::string(geom);
    cfg["window_zoomed"] = zoomed;

    std::ofstream ofs(utf8_to_wide(g.config_file).c_str(), std::ios::binary);
    if (ofs) {
        std::string s = cfg.dump(2);
        ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
    }
}

void switch_auth_ui(bool verified) {
    g.token_verified = verified;
    int s_edit = verified ? SW_HIDE : SW_SHOW;
    int s_saved = verified ? SW_SHOW : SW_HIDE;
    for (HWND h : { g.lbl_tok, g.edit_tok, g.chk_show_tok, g.btn_verify_tok, g.btn_tok_help }) ShowWindow(h, s_edit);
    for (HWND h : { g.lbl_auth_saved, g.btn_change_tok, g.btn_sync_saved }) ShowWindow(h, s_saved);
    if (verified) {
        std::string u = g.verified_user.empty() ? "" : (" (" + g.verified_user + ")");
        set_window_text_utf8(g.lbl_auth_saved, "✅ GitHub 자동 로그인됨" + u + " · 변경 전까지 토큰 재입력 불필요");
    }
}

void load_config() {
    std::ifstream ifs(utf8_to_wide(g.config_file).c_str(), std::ios::binary);
    if (!ifs) return;
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    JsonValue cfg;
    if (!JsonValue::parse(raw, cfg) || !cfg.is_object()) return;

    std::string tok = trim_copy(cfg.get_string("token"));
    set_window_text_utf8(g.edit_tok, tok);
    g.verified_user = cfg.get_string("user");
    if (!tok.empty() && cfg.get_bool("verified", false)) {
        switch_auth_ui(true);
        post_log("[자동 로그인] 저장된 GitHub 토큰을 불러왔습니다.");
    }
    std::string wdir = trim_copy(cfg.get_string("watch_dir"));
    if (!wdir.empty()) {
        set_window_text_utf8(g.edit_watch_dir, wdir);
        post_log("[감시 폴더] 저장된 감시 폴더를 불러왔습니다: " + wdir);
    }

    std::string geom = trim_copy(cfg.get_string("window_geometry"));
    int w = 0, h = 0, x = 0, y = 0;
    if (std::sscanf(geom.c_str(), "%dx%d%d%d", &w, &h, &x, &y) == 4 && w >= 600 && h >= 400) {
        int sw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int sh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (x > -w + 80 && y > -40 && x < sw - 80 && y < sh - 80) {
            SetWindowPos(g.hwnd, nullptr, x, y, w, h, SWP_NOZORDER);
        }
    }
    g.loaded_zoomed = cfg.get_bool("window_zoomed", false);

    std::error_code ec;
    if (cfg.get_bool("auto_watch_enabled", false) && !wdir.empty() && fs::is_directory(utf8_to_wide(wdir), ec) && !tok.empty()) {
        PostMessageW(g.hwnd, WM_COMMAND, MAKEWPARAM(IDC_BTN_WATCH_TOGGLE, BN_CLICKED), 0);
    }
}

void update_upload_count() {
    set_window_text_utf8(g.lbl_wait_cnt, "대기 파일: " + std::to_string(g.items.size()) + "개");
}

void refresh_upload_row(int idx) {
    if (idx < 0 || idx >= static_cast<int>(g.items.size())) return;
    const auto& it = g.items[idx];
    std::wstring cols[7] = {
        utf8_to_wide(it.game_en),
        utf8_to_wide(it.game_ko),
        utf8_to_wide(it.title_id),
        utf8_to_wide(it.version),
        utf8_to_wide(it.cheats),
        utf8_to_wide(it.filename),
        utf8_to_wide(it.status)
    };
    for (int c = 0; c < 7; ++c) {
        ListView_SetItemText(g.lv_upload, idx, c, const_cast<wchar_t*>(cols[c].c_str()));
    }
}

void rebuild_upload_listview() {
    ListView_DeleteAllItems(g.lv_upload);
    for (int i = 0; i < static_cast<int>(g.items.size()); ++i) {
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT | LVIF_PARAM;
        lvi.iItem = i;
        lvi.lParam = g.items[i].id;
        std::wstring w0 = utf8_to_wide(g.items[i].game_en);
        lvi.pszText = const_cast<wchar_t*>(w0.c_str());
        ListView_InsertItem(g.lv_upload, &lvi);
        refresh_upload_row(i);
    }
    update_upload_count();
}

void load_selected_to_edit() {
    int sel = ListView_GetNextItem(g.lv_upload, -1, LVNI_SELECTED);
    if (sel < 0 || sel >= static_cast<int>(g.items.size())) return;
    const auto& it = g.items[sel];
    set_window_text_utf8(g.edit_tid, it.title_id);
    set_window_text_utf8(g.edit_ver, it.version);
    set_window_text_utf8(g.edit_en, it.game_en);
    set_window_text_utf8(g.edit_ko, it.game_ko);
    set_window_text_utf8(g.edit_ch, it.cheats);
}

void apply_edit_to_selected() {
    int sel = -1;
    while ((sel = ListView_GetNextItem(g.lv_upload, sel, LVNI_SELECTED)) != -1) {
        if (sel < 0 || sel >= static_cast<int>(g.items.size())) continue;
        auto& it = g.items[sel];
        std::string tid = to_upper_copy(trim_copy(get_window_text_utf8(g.edit_tid)));
        std::string ver = trim_copy(get_window_text_utf8(g.edit_ver));
        if (!tid.empty() && !ver.empty()) {
            size_t dot = it.filename.find_last_of('.');
            std::string ext = (dot == std::string::npos) ? ".mc4" : to_lower_copy(it.filename.substr(dot));
            it.title_id = tid;
            it.version = ver;
            it.filename = tid + "_" + ver + ext;
        }
        it.game_en = trim_copy(get_window_text_utf8(g.edit_en));
        it.game_ko = trim_copy(get_window_text_utf8(g.edit_ko));
        it.cheats = trim_copy(get_window_text_utf8(g.edit_ch));
        auto reasons = validate_trainer_entry(it.title_id, it.game_en, it.game_ko, it.cheats);
        if (!reasons.empty()) {
            it.status = "제외 예정 (" + reasons[0] + (reasons.size() > 1 ? " 등" : "") + ")";
        } else if (it.is_dup) {
            it.status = "중복 (덮어쓰기 가능)";
        } else {
            it.status = "준비 완료";
        }
        refresh_upload_row(sel);
    }
    InvalidateRect(g.lv_upload, nullptr, FALSE);
}

void refresh_remote_listview() {
    ListView_DeleteAllItems(g.lv_remote);
    g.remote_filtered.clear();
    std::string q = to_lower_copy(trim_copy(get_window_text_utf8(g.edit_rem_search)));
    if (q.empty()) {
        set_window_text_utf8(g.lbl_rem_cnt, "검색어 입력 후 [조회]를 눌러주세요 (GitHub 전체 " + std::to_string(g.remote_rows.size()) + "개)");
        return;
    }
    for (const auto& r : g.remote_rows) {
        std::string hay = to_lower_copy(r.game_en + " " + r.game_ko + " " + r.title_id + " " + r.version + " " + r.filename);
        if (hay.find(q) != std::string::npos) {
            g.remote_filtered.push_back(r);
        }
    }
    for (int i = 0; i < static_cast<int>(g.remote_filtered.size()); ++i) {
        const auto& r = g.remote_filtered[i];
        std::wstring w0 = utf8_to_wide(r.game_en);
        LVITEMW lvi{};
        lvi.mask = LVIF_TEXT;
        lvi.iItem = i;
        lvi.pszText = const_cast<wchar_t*>(w0.c_str());
        ListView_InsertItem(g.lv_remote, &lvi);
        std::wstring wcols[5] = {
            utf8_to_wide(r.game_ko), utf8_to_wide(r.title_id),
            utf8_to_wide(r.version), utf8_to_wide(r.cheats), utf8_to_wide(r.filename)
        };
        for (int c = 0; c < 5; ++c) {
            ListView_SetItemText(g.lv_remote, i, c + 1, const_cast<wchar_t*>(wcols[c].c_str()));
        }
    }
    set_window_text_utf8(g.lbl_rem_cnt, "조회 결과: " + std::to_string(g.remote_filtered.size()) + "개 (GitHub 전체 " + std::to_string(g.remote_rows.size()) + "개 중)");
}

void sync_readme_cache(bool silent) {
    std::string token = trim_copy(get_window_text_utf8(g.edit_tok));
    std::thread([token, silent]() {
        auto* msg = new ReadmeSyncMsg{ false, silent, "", {} };
        try {
            std::string readme_text;
            if (!token.empty()) {
                JsonValue rdata = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md?ref=" + BRANCH, token);
                auto dec = base64_decode(rdata.get_string("content"));
                readme_text.assign(dec.begin(), dec.end());
            } else {
                auto raw = fetch_url_bytes(raw_base_url() + "/README.md", 12);
                readme_text.assign(raw.begin(), raw.end());
            }
            msg->rows = parse_readme_table(readme_text).rows;
            msg->ok = true;
        } catch (const std::exception& e) {
            msg->err = e.what();
        }
        if (g.hwnd) PostMessageW(g.hwnd, WM_APP_README_SYNCED, 0, reinterpret_cast<LPARAM>(msg));
        else delete msg;
    }).detach();
}

void append_paths(const std::vector<std::string>& paths) {
    std::vector<std::pair<int, bool>> added;
    std::vector<std::string> dup_notices;

    for (const auto& path : paths) {
        std::wstring wp = utf8_to_wide(path);
        std::error_code ec;
        fs::path abs_p = fs::weakly_canonical(wp, ec);
        g.items.erase(std::remove_if(g.items.begin(), g.items.end(), [&](const UploadItem& old) {
            std::error_code ec2;
            return fs::weakly_canonical(utf8_to_wide(old.local_path), ec2) == abs_p;
        }), g.items.end());

        std::string basename = wide_to_utf8(fs::path(wp).filename().wstring());
        std::string title_id, version, ext = ".mc4";
        std::string norm_name = basename;
        if (match_trainer_filename(basename, title_id, version, ext)) {
            norm_name = title_id + "_" + version + ext;
        } else {
            size_t dot = basename.find_last_of('.');
            if (dot != std::string::npos) ext = to_lower_copy(basename.substr(dot));
        }

        ParsedTrainer parsed = parse_trainer_file(path);
        if (title_id.empty() && !parsed.title_id.empty()) title_id = parsed.title_id;
        if (version.empty() && !parsed.version.empty()) version = parsed.version;
        if (!title_id.empty() && !version.empty()) norm_name = title_id + "_" + version + ext;

        std::string cheats_num = (parsed.cheat_count > 0) ? std::to_string(parsed.cheat_count) : "";
        std::string cached_en, cached_ko;
        if (g.readme_cache_by_title.count(title_id)) {
            cached_en = g.readme_cache_by_title[title_id].first;
            cached_ko = g.readme_cache_by_title[title_id].second;
        }

        std::string game_en, game_ko;
        if (!parsed.game.empty()) {
            if (has_korean(parsed.game)) { game_ko = parsed.game; game_en = cached_en; }
            else { game_en = parsed.game; game_ko = cached_ko; }
        } else {
            game_en = cached_en;
            game_ko = cached_ko;
        }

        bool is_dup = g.existing_files_map.count(to_lower_copy(norm_name)) > 0;
        if (is_dup) {
            std::string old_ch = g.existing_files_map[to_lower_copy(norm_name)].cheats;
            dup_notices.push_back("• " + norm_name + " (기존 치트 " + (old_ch.empty() ? "?" : old_ch) + "개 → 새 파일 " + (cheats_num.empty() ? "?" : cheats_num) + "개)");
        }

        bool needs_lookup = (!title_id.empty() && (game_en.empty() || game_ko.empty())) ||
                            (!game_en.empty() && game_ko.empty()) ||
                            (!game_ko.empty() && game_en.empty());

        UploadItem item;
        item.id = g.next_item_id++;
        item.local_path = path;
        item.filename = norm_name;
        item.title_id = title_id;
        item.version = version;
        item.game_en = game_en;
        item.game_ko = game_ko;
        item.cheats = cheats_num;
        item.cheat_titles = parsed.cheat_titles;
        item.is_dup = is_dup;

        auto reasons = validate_trainer_entry(item.title_id, item.game_en, item.game_ko, item.cheats);
        if (needs_lookup && (reasons.empty() || (reasons.size() == 1 && reasons[0] == "게임 제목 없음"))) {
            item.status = "품번 검색 중...";
        } else if (!reasons.empty()) {
            item.status = "제외 예정 (" + reasons[0] + (reasons.size() > 1 ? " 등" : "") + ")";
        } else if (is_dup) {
            item.status = "중복 (덮어쓰기 가능)";
        } else {
            item.status = "준비 완료";
        }

        post_log("[분석] " + norm_name + " | 게임: " + (!game_en.empty() ? game_en : (!game_ko.empty() ? game_ko : "-")) +
                 " | 치트: " + (cheats_num.empty() ? "0" : cheats_num) + "개" + (is_dup ? " [중복 파일]" : ""));
        added.emplace_back(item.id, needs_lookup);
        g.items.push_back(std::move(item));
    }

    rebuild_upload_listview();
    if (!g.items.empty()) {
        int first_idx = static_cast<int>(g.items.size()) - static_cast<int>(added.size());
        ListView_SetItemState(g.lv_upload, first_idx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        load_selected_to_edit();
    }

    for (const auto& [item_id, needs_lookup] : added) {
        if (!needs_lookup) continue;
        std::string tid, ce, ck;
        for (const auto& it : g.items) {
            if (it.id == item_id) { tid = it.title_id; ce = it.game_en; ck = it.game_ko; break; }
        }
        std::thread([item_id, tid, ce, ck]() {
            std::string en = ce, ko = ck;
            lookup_game_by_title_id(tid, en, ko);
            if (g.hwnd) PostMessageW(g.hwnd, WM_APP_LOOKUP_DONE, 0, reinterpret_cast<LPARAM>(new LookupResultMsg{ item_id, en, ko, false }));
        }).detach();
    }

    if (!dup_notices.empty()) {
        std::ostringstream oss;
        oss << "이미 GitHub에 올라가 있는 중복 파일입니다.\n치트 개수나 내용이 변경되었다면 그대로 업로드하여 덮어쓸 수 있습니다.\n\n";
        for (size_t i = 0; i < std::min<size_t>(12, dup_notices.size()); ++i) oss << dup_notices[i] << "\n";
        if (dup_notices.size() > 12) oss << "... 외 " << (dup_notices.size() - 12) << "개";
        MessageBoxW(g.hwnd, utf8_to_wide(oss.str()).c_str(), L"중복 파일 알림", MB_ICONWARNING);
    }
}

void handle_dropped_paths(const std::vector<std::string>& raw_paths) {
    std::vector<std::string> files;
    int skipped = 0;
    for (const auto& p : raw_paths) {
        std::wstring wp = utf8_to_wide(trim_copy(p));
        std::error_code ec;
        if (fs::is_directory(wp, ec)) {
            std::vector<std::string> sub;
            for (const auto& ent : fs::directory_iterator(wp, ec)) {
                if (ent.is_regular_file(ec)) {
                    std::string fp = wide_to_utf8(ent.path().wstring());
                    if (is_supported_trainer_file(fp)) sub.push_back(fp);
                }
            }
            std::sort(sub.begin(), sub.end());
            files.insert(files.end(), sub.begin(), sub.end());
        } else if (fs::is_regular_file(wp, ec)) {
            if (is_supported_trainer_file(p)) files.push_back(p);
            else ++skipped;
        }
    }
    if (!files.empty()) {
        append_paths(files);
        g.drop_zone_green = true;
        set_window_text_utf8(g.btn_drop_zone, "✓ " + std::to_string(files.size()) + "개 트레이너 파일 분석 완료!");
        InvalidateRect(g.btn_drop_zone, nullptr, TRUE);
        SetTimer(g.hwnd, IDT_DROP_RESET, 2200, nullptr);
    } else if (skipped > 0) {
        post_log("[안내] 지원 형식(.mc4/.shn/.json/.xml)이 아닌 파일 " + std::to_string(skipped) + "개는 제외되었습니다.");
    }
}

bool update_catalog_json_remote(const std::string& token, const std::vector<UploadItem>& uploaded, const std::string& custom_msg) {
    std::string now_iso = format_iso_utc_now();
    std::string existing_sha;
    JsonValue catalog_data = JsonValue::object();
    catalog_data["updated_at"] = now_iso;
    catalog_data["items"] = JsonValue::object();

    try {
        int st = 0;
        JsonValue info = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + CATALOG_FILE + "?ref=" + BRANCH, token, nullptr, &st);
        existing_sha = info.get_string("sha");
        auto dec = base64_decode(info.get_string("content"));
        JsonValue parsed;
        if (JsonValue::parse(std::string(dec.begin(), dec.end()), parsed) && parsed.is_object() && parsed.get("items").is_object()) {
            catalog_data["items"] = parsed.get("items");
        }
    } catch (const std::exception& e) {
        if (std::string(e.what()).find("HTTP 404") == std::string::npos) throw;
    }

    JsonObject& items_obj = catalog_data["items"].as_object_mut();
    for (const auto& entry : uploaded) {
        JsonValue m = JsonValue::object();
        m["filename"] = entry.filename;
        m["title_id"] = entry.title_id;
        m["version"] = entry.version;
        m["game_en"] = entry.game_en.empty() ? "-" : entry.game_en;
        m["game_ko"] = entry.game_ko.empty() ? "-" : entry.game_ko;
        m["cheats"] = trim_copy(entry.cheats).empty() ? "-" : entry.cheats;
        JsonArray titles;
        for (const auto& t : entry.cheat_titles) titles.push_back(t);
        m["cheat_titles"] = JsonValue(std::move(titles));
        m["uploaded_at"] = now_iso;
        items_obj[entry.filename] = std::move(m);
    }

    std::string dumped = catalog_data.dump(2);
    JsonValue payload = JsonValue::object();
    payload["message"] = custom_msg.empty() ? ("Update " + std::string(CATALOG_FILE) + " (" + std::to_string(uploaded.size()) + " new/updated)") : custom_msg;
    payload["content"] = base64_encode(std::vector<uint8_t>(dumped.begin(), dumped.end()));
    payload["branch"] = BRANCH;
    if (!existing_sha.empty()) payload["sha"] = existing_sha;

    github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + CATALOG_FILE, token, &payload);
    return true;
}

void start_upload() {
    if (g.is_uploading) return;
    if (ListView_GetNextItem(g.lv_upload, -1, LVNI_SELECTED) != -1) apply_edit_to_selected();

    std::string token = trim_copy(get_window_text_utf8(g.edit_tok));
    if (token.empty()) {
        MessageBoxW(g.hwnd, L"GitHub 토큰(PAT)을 먼저 입력하고 [토큰 확인 및 자동 저장]을 눌러주세요.", L"토큰 필요", MB_ICONWARNING);
        return;
    }
    if (g.items.empty()) {
        MessageBoxW(g.hwnd, L"업로드할 트레이너 파일을 먼저 드래그 앤 드롭해 주세요.", L"파일 없음", MB_ICONWARNING);
        return;
    }

    std::vector<UploadItem> valid;
    std::vector<std::pair<std::string, std::string>> excluded;
    for (int i = 0; i < static_cast<int>(g.items.size()); ++i) {
        auto reasons = validate_trainer_entry(g.items[i].title_id, g.items[i].game_en, g.items[i].game_ko, g.items[i].cheats);
        if (!reasons.empty()) {
            std::string rs = reasons[0];
            for (size_t k = 1; k < reasons.size(); ++k) rs += ", " + reasons[k];
            g.items[i].status = "제외됨 (" + rs + ")";
            refresh_upload_row(i);
            excluded.emplace_back(g.items[i].filename, rs);
            post_log("[업로드 제외] " + g.items[i].filename + " — 사유: " + rs);
        } else {
            valid.push_back(g.items[i]);
        }
    }
    InvalidateRect(g.lv_upload, nullptr, FALSE);

    if (valid.empty()) {
        std::ostringstream oss;
        oss << "품번(Title ID), 게임 제목, 트레이너 항목(치트) 중 누락된 항목이 있어\n모든 파일이 업로드에서 제외되었습니다:\n\n";
        for (size_t i = 0; i < std::min<size_t>(10, excluded.size()); ++i) oss << "• " << excluded[i].first << " (" << excluded[i].second << ")\n";
        MessageBoxW(g.hwnd, utf8_to_wide(oss.str()).c_str(), L"업로드 대상 없음 (필수 항목 누락)", MB_ICONWARNING);
        return;
    }

    g.is_uploading = true;
    EnableWindow(g.btn_upload, FALSE);
    bool do_readme = (SendMessageW(g.chk_upd_readme, BM_GETCHECK, 0, 0) == BST_CHECKED);
    std::string custom_msg = trim_copy(get_window_text_utf8(g.edit_commit));
    int excluded_cnt = static_cast<int>(excluded.size());

    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, static_cast<LPARAM>(valid.size() + (do_readme ? 2 : 0)));
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);

    std::thread([token, valid, do_readme, custom_msg, excluded_cnt]() {
        std::vector<UploadItem> uploaded;
        int errors = 0, step = 0;
        for (const auto& item : valid) {
            std::string rpath = get_remote_dir_for_file(item.filename) + "/" + item.filename;
            try {
                std::ifstream ifs(utf8_to_wide(item.local_path).c_str(), std::ios::binary);
                if (!ifs) throw std::runtime_error("로컬 파일 읽기 실패");
                std::vector<uint8_t> raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                std::string b64 = base64_encode(raw);

                std::string existing_sha;
                try {
                    JsonValue info = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + url_encode_path(rpath) + "?ref=" + BRANCH, token);
                    existing_sha = info.get_string("sha");
                } catch (const std::exception& e) {
                    if (std::string(e.what()).find("HTTP 404") == std::string::npos) throw;
                }

                std::string act = existing_sha.empty() ? "Add" : "Update";
                JsonValue payload = JsonValue::object();
                payload["message"] = custom_msg.empty() ? (act + " " + item.filename) : custom_msg;
                payload["content"] = b64;
                payload["branch"] = BRANCH;
                if (!existing_sha.empty()) payload["sha"] = existing_sha;

                github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + url_encode_path(rpath), token, &payload);
                uploaded.push_back(item);
                post_log("[성공] " + rpath + " (" + act + ")");
            } catch (const std::exception& e) {
                ++errors;
                post_log("[실패] " + item.filename + ": " + e.what());
            }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);
        }

        if (do_readme && !uploaded.empty()) {
            post_log("[README] 기존과 동일한 6컬럼 표 형식으로 README.md 자동 업데이트 중...");
            try {
                JsonValue rinfo = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md?ref=" + BRANCH, token);
                std::string rsha = rinfo.get_string("sha");
                auto rdec = base64_decode(rinfo.get_string("content"));
                std::string rtext(rdec.begin(), rdec.end());
                std::vector<ReadmeRow> entries;
                for (const auto& u : uploaded) {
                    entries.push_back({ u.game_en, u.game_ko, u.title_id, u.version, u.cheats, u.filename, "" });
                }
                std::string new_readme;
                std::vector<ReadmeRow> merged;
                if (update_readme_content(rtext, entries, new_readme, merged) && new_readme != rtext) {
                    JsonValue rp = JsonValue::object();
                    rp["message"] = custom_msg.empty() ? ("Update README.md (" + std::to_string(uploaded.size()) + " trainer(s))") : custom_msg;
                    rp["content"] = base64_encode(std::vector<uint8_t>(new_readme.begin(), new_readme.end()));
                    rp["sha"] = rsha;
                    rp["branch"] = BRANCH;
                    github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md", token, &rp);
                    post_log("[README] README.md 표 및 총 개수 업데이트 완료 ✓");
                }
            } catch (const std::exception& e) {
                ++errors;
                post_log(std::string("[README 실패] ") + e.what());
            }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);

            post_log("[NEW] catalog.json 신규 업로드 일시 및 치트 목록 기록 중...");
            try {
                update_catalog_json_remote(token, uploaded, custom_msg);
                post_log("[NEW] catalog.json 업데이트 완료 ✓");
            } catch (const std::exception& e) {
                ++errors;
                post_log(std::string("[NEW 실패] ") + e.what());
            }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);
        }

        std::string summary = "업로드 완료: 성공 " + std::to_string(uploaded.size()) + "개, 제외 " + std::to_string(excluded_cnt) + "개, 실패 " + std::to_string(errors) + "개";
        post_log("=== " + summary + " ===");
        post_msgbox(MB_ICONINFORMATION, "작업 완료", summary);
        PostMessageW(g.hwnd, WM_APP_UPLOAD_DONE, 0, 0);
    }).detach();
}

void set_watch_visual(const std::string& state, const std::string& text, COLORREF fg) {
    if (!g.hwnd) return;
    PostMessageW(g.hwnd, WM_APP_WATCH_VISUAL, 0, reinterpret_cast<LPARAM>(new WatchVisualMsg{ state, text, fg }));
}

void run_watch_sync(bool manual) {
    if (g.is_uploading) return;
    std::string watch_dir = trim_copy(get_window_text_utf8(g.edit_watch_dir));
    std::string token = trim_copy(get_window_text_utf8(g.edit_tok));
    std::error_code ec;
    if (watch_dir.empty() || !fs::is_directory(utf8_to_wide(watch_dir), ec) || token.empty()) return;

    KillTimer(g.hwnd, IDT_WATCH_TICK);
    g.is_uploading = true;
    EnableWindow(g.btn_upload, FALSE);
    EnableWindow(g.btn_watch_now, FALSE);
    set_watch_visual("scanning", "GitHub 저장소와 폴더 비교 중...", COL_TITLE_BLUE);
    if (manual) post_log("[폴더 비교] " + watch_dir + " ↔ GitHub 비교 시작...");

    auto cache_copy = g.readme_cache_by_title;
    auto seen_copy = g.watch_seen_sha;
    auto skips_copy = g.watch_logged_skips;
    bool do_readme = (SendMessageW(g.chk_upd_readme, BM_GETCHECK, 0, 0) == BST_CHECKED);

    std::thread([watch_dir, token, manual, cache_copy, seen_copy, skips_copy, do_readme]() mutable {
        std::string summary;
        try {
            std::map<std::string, std::string> remote_shas;
            bool tree_ok = false;
            try {
                JsonValue tdata = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/git/trees/" + BRANCH + "?recursive=1", token);
                for (const auto& e : tdata.get("tree").as_array()) {
                    if (e.get_string("type") == "blob") {
                        std::string p = to_lower_copy(e.get_string("path"));
                        if (p.rfind("mc4/", 0) == 0 || p.rfind("shn/", 0) == 0 || p.rfind("json/", 0) == 0) {
                            remote_shas[p] = e.get_string("sha");
                        }
                    }
                }
                tree_ok = true;
            } catch (...) {}

            if (!tree_ok) {
                for (const std::string& sub : { "mc4", "shn", "json" }) {
                    try {
                        JsonValue arr = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + sub + "?ref=" + BRANCH, token);
                        for (const auto& e : arr.as_array()) {
                            if (e.get_string("type") == "file") {
                                remote_shas[to_lower_copy(sub + "/" + e.get_string("name"))] = e.get_string("sha");
                            }
                        }
                    } catch (...) {}
                }
            }

            std::map<std::string, double> remote_ts;
            try {
                JsonValue cinfo = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + CATALOG_FILE + "?ref=" + BRANCH, token);
                auto cdec = base64_decode(cinfo.get_string("content"));
                JsonValue cp;
                if (JsonValue::parse(std::string(cdec.begin(), cdec.end()), cp)) {
                    for (const auto& [fn, meta] : cp.get("items").as_object()) {
                        double ts = 0;
                        if (parse_iso_utc(meta.get_string("uploaded_at"), ts)) remote_ts[to_lower_copy(fn)] = ts;
                    }
                }
            } catch (...) {}

            struct LocalInfo {
                std::string full_path, norm_name, title_id, version;
                double mtime = 0;
                ParsedTrainer parsed;
                bool has_parsed = false;
            };
            std::map<std::string, LocalInfo> latest;
            std::set<std::string> ignored = { ".git", "__pycache__", "dist", "build", "gdj_trainer_tools", "icon_cache" };

            std::error_code ec2;
            for (auto it = fs::recursive_directory_iterator(utf8_to_wide(watch_dir), fs::directory_options::skip_permission_denied, ec2);
                 it != fs::recursive_directory_iterator(); ++it) {
                if (it->is_directory(ec2)) {
                    std::string dn = to_lower_copy(wide_to_utf8(it->path().filename().wstring()));
                    if (ignored.count(dn)) it.disable_recursion_pending();
                    continue;
                }
                if (!it->is_regular_file(ec2)) continue;
                std::string fp = wide_to_utf8(it->path().wstring());
                std::string en = wide_to_utf8(it->path().filename().wstring());
                if (!is_supported_trainer_file(en)) continue;

                std::string tid, ver, ext = ".mc4", norm_name = en;
                bool matched = match_trainer_filename(en, tid, ver, ext);
                ParsedTrainer pt;
                if (matched) {
                    norm_name = tid + "_" + ver + ext;
                } else {
                    size_t dot = en.find_last_of('.');
                    if (dot != std::string::npos) ext = to_lower_copy(en.substr(dot));
                    pt = parse_trainer_file(fp);
                    tid = pt.title_id; ver = pt.version;
                    if (!tid.empty() && !ver.empty()) norm_name = tid + "_" + ver + ext;
                }
                auto ftime = it->last_write_time(ec2);
                auto sctp = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
                    ftime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());
                double mtime = static_cast<double>(std::chrono::duration_cast<std::chrono::seconds>(sctp.time_since_epoch()).count());

                std::string key = to_lower_copy(norm_name);
                if (!latest.count(key) || mtime > latest[key].mtime) {
                    latest[key] = { fp, norm_name, tid, ver, mtime, pt, !matched };
                }
            }

            struct Cand {
                UploadItem item;
                std::string remote_path, remote_sha, change_kind;
                std::vector<uint8_t> raw;
            };
            std::vector<Cand> cands;
            int skipped_older = 0, skipped_invalid = 0;

            for (auto& [key, info] : latest) {
                std::string rpath = get_remote_dir_for_file(info.norm_name) + "/" + info.norm_name;
                std::ifstream ifs(utf8_to_wide(info.full_path).c_str(), std::ios::binary);
                if (!ifs) continue;
                std::vector<uint8_t> raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
                std::string lsha = git_blob_sha1(raw);
                std::string rsha = remote_shas.count(to_lower_copy(rpath)) ? remote_shas[to_lower_copy(rpath)] : "";
                bool changed_watching = seen_copy.count(key) && seen_copy[key] != lsha;
                seen_copy[key] = lsha;

                std::string kind;
                if (rsha.empty()) kind = "신규";
                else if (rsha == lsha) continue;
                else if (changed_watching) kind = "실시간 수정 감지";
                else {
                    if (remote_ts.count(key) && info.mtime <= remote_ts[key] - 5.0) {
                        ++skipped_older;
                        std::string sig = key + "|" + lsha + "|older";
                        if (manual || !skips_copy.count(sig)) {
                            skips_copy.insert(sig);
                            post_log("[건너뜀] " + info.norm_name + " (로컬 수정시각이 GitHub 업로드 시각보다 이전임)");
                        }
                        continue;
                    }
                    kind = "최신 업데이트";
                }

                ParsedTrainer pt = info.has_parsed ? info.parsed : parse_trainer_file(info.full_path);
                std::string tid = !info.title_id.empty() ? info.title_id : pt.title_id;
                std::string ver = !info.version.empty() ? info.version : pt.version;
                std::string cen = cache_copy.count(tid) ? cache_copy[tid].first : "";
                std::string cko = cache_copy.count(tid) ? cache_copy[tid].second : "";
                std::string ge, gk;
                if (!pt.game.empty()) {
                    if (has_korean(pt.game)) { gk = pt.game; ge = cen; }
                    else { ge = pt.game; gk = cko; }
                } else { ge = cen; gk = cko; }
                if ((ge.empty() || gk.empty()) && (!tid.empty() || !ge.empty() || !gk.empty())) {
                    lookup_game_by_title_id(tid, ge, gk);
                }
                std::string ch = pt.cheat_count > 0 ? std::to_string(pt.cheat_count) : "";
                auto reasons = validate_trainer_entry(tid, ge, gk, ch);
                if (!reasons.empty()) {
                    ++skipped_invalid;
                    std::string sig = key + "|" + lsha + "|invalid";
                    if (manual || !skips_copy.count(sig)) {
                        skips_copy.insert(sig);
                        post_log("[자동 업로드 제외] " + info.norm_name + " — 사유: " + reasons[0]);
                    }
                    continue;
                }
                UploadItem ui;
                ui.local_path = info.full_path;
                ui.filename = info.norm_name;
                ui.title_id = tid;
                ui.version = ver;
                ui.game_en = ge;
                ui.game_ko = gk;
                ui.cheats = ch;
                ui.cheat_titles = pt.cheat_titles;
                cands.push_back({ std::move(ui), rpath, rsha, kind, std::move(raw) });
            }

            std::string hms = format_local_hms_now();
            if (cands.empty()) {
                summary = "마지막 확인 " + hms + " · 로컬 " + std::to_string(latest.size()) + "개 스캔 · 변경 없음";
                if (skipped_invalid > 0) summary += " (누락 제외 " + std::to_string(skipped_invalid) + "개)";
                if (manual) {
                    std::string m = "로컬 " + std::to_string(latest.size()) + "개 확인 완료 — 업로드할 신규/최신 정상 트레이너가 없습니다.";
                    post_log("[폴더 비교] " + m);
                    post_msgbox(MB_ICONINFORMATION, "비교 완료", m);
                }
            } else {
                int new_c = 0, upd_c = 0;
                for (const auto& c : cands) (c.change_kind == "신규") ? ++new_c : ++upd_c;
                set_watch_visual("uploading", "신규 " + std::to_string(new_c) + "개 · 수정 " + std::to_string(upd_c) + "개 감지! GitHub 자동 업로드 중...", COL_TITLE_BLUE);
                post_log("[자동 감지] 신규 " + std::to_string(new_c) + "개, 최신 업데이트 " + std::to_string(upd_c) + "개 발견 -> 자동 업로드 시작...");
                PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, static_cast<LPARAM>(cands.size() + 2));
                PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);

                std::vector<UploadItem> uploaded;
                int errors = 0, step = 0;
                for (const auto& c : cands) {
                    try {
                        std::string act = c.remote_sha.empty() ? "Add" : "Update";
                        JsonValue pl = JsonValue::object();
                        pl["message"] = "Auto " + act + " " + c.item.filename + " (v" + CPP_APP_VERSION + ")";
                        pl["content"] = base64_encode(c.raw);
                        pl["branch"] = BRANCH;
                        if (!c.remote_sha.empty()) pl["sha"] = c.remote_sha;
                        github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + url_encode_path(c.remote_path), token, &pl);
                        uploaded.push_back(c.item);
                        post_log("[자동 업로드 성공] " + c.item.filename + " (" + c.change_kind + " · 치트 " + c.item.cheats + "개)");
                    } catch (const std::exception& e) {
                        ++errors;
                        post_log("[자동 업로드 실패] " + c.item.filename + ": " + e.what());
                    }
                    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);
                }

                if (!uploaded.empty() && do_readme) {
                    try {
                        JsonValue rinfo = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md?ref=" + BRANCH, token);
                        std::string rsha = rinfo.get_string("sha");
                        auto rdec = base64_decode(rinfo.get_string("content"));
                        std::string rtext(rdec.begin(), rdec.end());
                        std::vector<ReadmeRow> entries;
                        for (const auto& u : uploaded) entries.push_back({ u.game_en, u.game_ko, u.title_id, u.version, u.cheats, u.filename, "" });
                        std::string new_r;
                        std::vector<ReadmeRow> merged;
                        if (update_readme_content(rtext, entries, new_r, merged) && new_r != rtext) {
                            JsonValue rp = JsonValue::object();
                            rp["message"] = "Auto update README.md (" + std::to_string(uploaded.size()) + " files)";
                            rp["content"] = base64_encode(std::vector<uint8_t>(new_r.begin(), new_r.end()));
                            rp["sha"] = rsha;
                            rp["branch"] = BRANCH;
                            github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md", token, &rp);
                            post_log("[자동 README] README.md 표 자동 갱신 완료 ✓");
                        }
                    } catch (const std::exception& e) { ++errors; post_log(std::string("[자동 README 실패] ") + e.what()); }
                    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);

                    try {
                        update_catalog_json_remote(token, uploaded, "Auto update catalog.json (" + std::to_string(uploaded.size()) + " files)");
                        post_log("[자동 NEW] catalog.json 최신 치트 목록 갱신 완료 ✓");
                    } catch (const std::exception& e) { ++errors; post_log(std::string("[자동 NEW 실패] ") + e.what()); }
                    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);
                }

                summary = "✅ 자동 업로드 완료 (" + format_local_hms_now() + "): 신규 " + std::to_string(new_c) + "개, 수정 " + std::to_string(upd_c) + "개 (실패 " + std::to_string(errors) + "개)";
                post_log("=== " + summary + " ===");
                if (manual) post_msgbox(MB_ICONINFORMATION, "자동 업로드 완료", summary);
            }
        } catch (const std::exception& e) {
            post_log(std::string("[자동 감시 오류] ") + e.what());
            summary = "⚠ 오류 발생 (" + format_local_hms_now() + ") — 로그 확인";
            if (manual) post_msgbox(MB_ICONERROR, "폴더 비교 오류", e.what());
        }

        g.watch_seen_sha = std::move(seen_copy);
        g.watch_logged_skips = std::move(skips_copy);
        if (g.hwnd) PostMessageW(g.hwnd, WM_APP_WATCH_DONE, 0, reinterpret_cast<LPARAM>(new std::string(summary)));
    }).detach();
}

void delete_selected_remote() {
    if (g.is_uploading) {
        MessageBoxW(g.hwnd, L"현재 업로드 또는 동기화 작업이 진행 중입니다. 완료 후 다시 시도해 주세요.", L"작업 중", MB_ICONWARNING);
        return;
    }
    std::string token = trim_copy(get_window_text_utf8(g.edit_tok));
    if (token.empty()) {
        MessageBoxW(g.hwnd, L"GitHub에서 삭제하려면 GitHub 토큰(PAT)을 먼저 확인·저장해 주세요.", L"토큰 필요", MB_ICONWARNING);
        return;
    }
    std::vector<ReadmeRow> targets;
    int sel = -1;
    while ((sel = ListView_GetNextItem(g.lv_remote, sel, LVNI_SELECTED)) != -1) {
        if (sel >= 0 && sel < static_cast<int>(g.remote_filtered.size())) targets.push_back(g.remote_filtered[sel]);
    }
    if (targets.empty()) {
        MessageBoxW(g.hwnd, L"GitHub에서 삭제할 트레이너를 조회 결과에서 선택해 주세요.", L"선택 필요", MB_ICONINFORMATION);
        return;
    }

    std::ostringstream oss;
    oss << "선택한 " << targets.size() << "개 트레이너를 GitHub 저장소에서 삭제하시겠습니까?\n\n";
    for (size_t i = 0; i < std::min<size_t>(12, targets.size()); ++i) {
        oss << "• " << targets[i].filename << " (" << (!targets[i].game_ko.empty() ? targets[i].game_ko : targets[i].game_en) << ")\n";
    }
    oss << "\n※ 내 PC의 로컬 파일은 삭제되지 않으며,\n   GitHub의 트레이너 파일 · README.md · catalog.json에서만 삭제됩니다.";

    if (MessageBoxW(g.hwnd, utf8_to_wide(oss.str()).c_str(), L"GitHub에서만 삭제 확인", MB_YESNO | MB_ICONQUESTION) != IDYES) return;

    g.is_uploading = true;
    EnableWindow(g.btn_upload, FALSE);
    EnableWindow(g.btn_watch_now, FALSE);
    EnableWindow(g.btn_rem_del, FALSE);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, static_cast<LPARAM>(targets.size() + 2));
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);

    std::thread([token, targets]() {
        std::vector<std::string> deleted;
        int errors = 0, step = 0;
        for (const auto& t : targets) {
            std::string rpath = get_remote_dir_for_file(t.filename) + "/" + t.filename;
            try {
                JsonValue fi = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + url_encode_path(rpath) + "?ref=" + BRANCH, token);
                JsonValue dp = JsonValue::object();
                dp["message"] = "Delete " + t.filename;
                dp["sha"] = fi.get_string("sha");
                dp["branch"] = BRANCH;
                github_api_request("DELETE", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + url_encode_path(rpath), token, &dp);
                deleted.push_back(t.filename);
                post_log("[GitHub 삭제 완료] " + rpath + " (PC 로컬 파일 유지)");
            } catch (const std::exception& e) {
                if (std::string(e.what()).find("HTTP 404") != std::string::npos) {
                    deleted.push_back(t.filename);
                    post_log("[GitHub 정리] " + rpath + " (파일은 이미 없음 → 목록에서 제거)");
                } else {
                    ++errors;
                    post_log("[GitHub 삭제 실패] " + t.filename + ": " + e.what());
                }
            }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);
        }

        if (!deleted.empty()) {
            try {
                JsonValue rinfo = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md?ref=" + BRANCH, token);
                std::string rsha = rinfo.get_string("sha");
                auto rdec = base64_decode(rinfo.get_string("content"));
                std::string rtext(rdec.begin(), rdec.end());
                std::string new_r;
                if (remove_readme_entries(rtext, deleted, new_r) && new_r != rtext) {
                    JsonValue rp = JsonValue::object();
                    rp["message"] = "Remove " + std::to_string(deleted.size()) + " trainer(s) from README.md";
                    rp["content"] = base64_encode(std::vector<uint8_t>(new_r.begin(), new_r.end()));
                    rp["sha"] = rsha;
                    rp["branch"] = BRANCH;
                    github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/README.md", token, &rp);
                    post_log("[README 삭제 반영] README.md 표 및 총 개수 업데이트 완료 ✓");
                }
            } catch (const std::exception& e) { ++errors; post_log(std::string("[README 삭제 반영 실패] ") + e.what()); }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);

            try {
                JsonValue cinfo = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + CATALOG_FILE + "?ref=" + BRANCH, token);
                auto cdec = base64_decode(cinfo.get_string("content"));
                JsonValue cp;
                if (JsonValue::parse(std::string(cdec.begin(), cdec.end()), cp) && cp.get("items").is_object()) {
                    std::set<std::string> rset;
                    for (const auto& fn : deleted) rset.insert(to_lower_copy(fn));
                    JsonObject new_items;
                    for (const auto& [k, v] : cp.get("items").as_object()) {
                        if (!rset.count(to_lower_copy(k))) new_items[k] = v;
                    }
                    JsonValue cat = JsonValue::object();
                    cat["updated_at"] = format_iso_utc_now();
                    cat["items"] = JsonValue(std::move(new_items));
                    std::string dumped = cat.dump(2);
                    JsonValue pl = JsonValue::object();
                    pl["message"] = "Remove " + std::to_string(deleted.size()) + " deleted item(s) from " + CATALOG_FILE;
                    pl["content"] = base64_encode(std::vector<uint8_t>(dumped.begin(), dumped.end()));
                    pl["sha"] = cinfo.get_string("sha");
                    pl["branch"] = BRANCH;
                    github_api_request("PUT", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME + "/contents/" + CATALOG_FILE, token, &pl);
                    post_log("[catalog 삭제 반영] catalog.json 업데이트 완료 ✓");
                }
            } catch (const std::exception& e) { ++errors; post_log(std::string("[catalog 삭제 반영 실패] ") + e.what()); }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, ++step);
        }

        std::string sum = "GitHub 삭제 완료: " + std::to_string(deleted.size()) + "개 삭제됨, 실패 " + std::to_string(errors) + "개\n(내 PC의 로컬 파일은 그대로 유지됩니다.)";
        post_msgbox(MB_ICONINFORMATION, "삭제 완료", sum);
        PostMessageW(g.hwnd, WM_APP_DELETE_DONE, 0, 0);
    }).detach();
}

void switch_main_tab(int idx) {
    g.active_tab = idx;
    int s0 = (idx == 0) ? SW_SHOW : SW_HIDE;
    int s1 = (idx == 1) ? SW_SHOW : SW_HIDE;
    for (HWND h : { g.btn_add_files, g.btn_add_folder, g.btn_remove_sel, g.btn_clear_all, g.lbl_wait_cnt, g.btn_drop_zone, g.lv_upload,
                    g.lbl_edit_hint, g.lbl_tid, g.edit_tid, g.lbl_ver, g.edit_ver, g.lbl_en, g.edit_en, g.lbl_ko, g.edit_ko,
                    g.lbl_ch, g.edit_ch, g.btn_lookup, g.btn_apply_edit, g.chk_upd_readme, g.lbl_commit, g.edit_commit, g.btn_upload }) {
        ShowWindow(h, s0);
    }
    for (HWND h : { g.lbl_rem_search, g.edit_rem_search, g.btn_rem_search, g.btn_rem_sync, g.lbl_rem_cnt, g.btn_rem_del, g.lbl_rem_notice, g.lv_remote }) {
        ShowWindow(h, s1);
    }
    InvalidateRect(g.btn_tab_upload, nullptr, FALSE);
    InvalidateRect(g.btn_tab_remote, nullptr, FALSE);
}

void layout_controls(int w, int h) {
    if (w < 640 || h < 500) return;
    // 1. 상단 헤더 (y = 10..44)
    MoveWindow(g.lbl_title, 62, 11, 360, 30, TRUE);
    MoveWindow(g.lbl_sub, 428, 17, std::max(140, w - 570), 20, TRUE);
    MoveWindow(g.btn_open_gh, w - 134, 12, 118, 32, TRUE);

    // 2. 인증 카드 (y = 50..96)
    MoveWindow(g.lbl_tok, 28, 63, 124, 22, TRUE);
    int tok_w = std::max(180, w - 156 - 62 - 196 - 130 - 36);
    MoveWindow(g.edit_tok, 156, 60, tok_w, 26, TRUE);
    MoveWindow(g.chk_show_tok, 164 + tok_w, 62, 54, 22, TRUE);
    MoveWindow(g.btn_verify_tok, 224 + tok_w, 58, 188, 30, TRUE);
    MoveWindow(g.btn_tok_help, w - 142, 58, 114, 30, TRUE);

    MoveWindow(g.lbl_auth_saved, 28, 63, std::max(200, w - 340), 22, TRUE);
    MoveWindow(g.btn_sync_saved, w - 280, 58, 148, 30, TRUE);
    MoveWindow(g.btn_change_tok, w - 124, 58, 96, 30, TRUE);

    // 3. 자동 감시 카드 (y = 104..176)
    MoveWindow(g.lbl_watch, 28, 117, 124, 22, TRUE);
    int wdir_w = std::max(180, w - 156 - 92 - 178 - 148 - 44);
    MoveWindow(g.edit_watch_dir, 156, 114, wdir_w, 26, TRUE);
    MoveWindow(g.btn_watch_browse, 164 + wdir_w, 112, 84, 30, TRUE);
    MoveWindow(g.btn_watch_now, 254 + wdir_w, 112, 170, 30, TRUE);
    MoveWindow(g.btn_watch_toggle, w - 168, 112, 140, 30, TRUE);
    MoveWindow(g.lbl_watch_badge, 28, 148, 140, 22, TRUE);
    MoveWindow(g.lbl_watch_status, 176, 149, std::max(200, w - 204), 20, TRUE);

    // 4. 하단 진행률 & 로그 (고정)
    int log_h = 78;
    int log_y = h - log_h - 12;
    int prog_h = 12;
    int prog_y = log_y - prog_h - 6;
    MoveWindow(g.progress, 16, prog_y, w - 32, prog_h, TRUE);
    MoveWindow(g.edit_log, 16, log_y, w - 32, log_h, TRUE);

    // 5. 라운드 필 탭 바 (y = 186..220)
    int tab_y = 186;
    MoveWindow(g.btn_tab_upload, 16, tab_y, 176, 32, TRUE);
    MoveWindow(g.btn_tab_remote, 200, tab_y, 246, 32, TRUE);

    // 메인 콘텐츠 카드 영역: y = 226 .. prog_y - 8
    int card_y = tab_y + 40;
    int card_h = std::max(240, prog_y - card_y - 8);
    int ix = 28;
    int iw = w - 56;

    // === Tab 0 (업로드) ===
    int tb_y = card_y + 10;
    MoveWindow(g.btn_add_files, ix, tb_y, 236, 30, TRUE);
    MoveWindow(g.btn_add_folder, ix + 244, tb_y, 126, 30, TRUE);
    MoveWindow(g.btn_remove_sel, ix + 378, tb_y, 108, 30, TRUE);
    MoveWindow(g.btn_clear_all, ix + 494, tb_y, 92, 30, TRUE);
    MoveWindow(g.lbl_wait_cnt, w - 160, tb_y + 5, 130, 20, TRUE);

    MoveWindow(g.btn_drop_zone, ix, tb_y + 38, iw, 36, TRUE);

    // 하단 액션 바 & 2줄 편집 패널 (여유로운 공간 배분으로 글씨 밀림 방지)
    int act_y = card_y + card_h - 44;
    int edit_h = 94;
    int edit_y = act_y - edit_h - 8;
    int lv_y = tb_y + 82;
    int lv_h = std::max(90, edit_y - lv_y - 8);
    MoveWindow(g.lv_upload, ix, lv_y, iw, lv_h, TRUE);

    // ListView 컬럼 폭 자동 맞춤
    {
        int uw[7] = { 210, 200, 105, 100, 68, 220, 160 };
        int fixed = 0;
        for (int i = 0; i < 6; ++i) fixed += uw[i];
        int rem = std::max(140, iw - fixed - 24);
        uw[6] = rem;
        for (int i = 0; i < 7; ++i) ListView_SetColumnWidth(g.lv_upload, i, uw[i]);
    }

    // 2줄 편집 패널 (절대 겹치지 않는 여유 그리드)
    MoveWindow(g.lbl_edit_hint, ix + 10, edit_y + 6, iw - 20, 18, TRUE);
    int r1y = edit_y + 28;
    MoveWindow(g.lbl_tid, ix + 10, r1y + 4, 62, 20, TRUE);
    MoveWindow(g.edit_tid, ix + 74, r1y, 120, 26, TRUE);
    MoveWindow(g.lbl_ver, ix + 206, r1y + 4, 58, 20, TRUE);
    MoveWindow(g.edit_ver, ix + 266, r1y, 110, 26, TRUE);
    MoveWindow(g.lbl_ch, ix + 388, r1y + 4, 54, 20, TRUE);
    MoveWindow(g.edit_ch, ix + 444, r1y, 70, 26, TRUE);
    MoveWindow(g.btn_lookup, w - 224, r1y - 1, 106, 28, TRUE);
    MoveWindow(g.btn_apply_edit, w - 110, r1y - 1, 74, 28, TRUE);

    int r2y = edit_y + 60;
    int half_w = std::max(140, (iw - 200) / 2);
    MoveWindow(g.lbl_en, ix + 10, r2y + 4, 78, 20, TRUE);
    MoveWindow(g.edit_en, ix + 90, r2y, half_w, 26, TRUE);
    int ko_lx = ix + 106 + half_w;
    MoveWindow(g.lbl_ko, ko_lx, r2y + 4, 82, 20, TRUE);
    MoveWindow(g.edit_ko, ko_lx + 84, r2y, std::max(140, (ix + iw - 10) - (ko_lx + 84)), 26, TRUE);

    // 하단 업로드 액션 줄
    MoveWindow(g.chk_upd_readme, ix + 4, act_y + 8, 370, 22, TRUE);
    MoveWindow(g.lbl_commit, ix + 384, act_y + 9, 116, 20, TRUE);
    MoveWindow(g.edit_commit, ix + 502, act_y + 6, std::max(120, (w - 224) - (ix + 502)), 26, TRUE);
    MoveWindow(g.btn_upload, w - 212, act_y + 2, 184, 34, TRUE);

    // === Tab 1 (조회 / 삭제) ===
    MoveWindow(g.lbl_rem_search, ix, tb_y + 5, 240, 20, TRUE);
    MoveWindow(g.edit_rem_search, ix + 244, tb_y + 2, 230, 26, TRUE);
    MoveWindow(g.btn_rem_search, ix + 482, tb_y, 80, 30, TRUE);
    MoveWindow(g.btn_rem_sync, ix + 568, tb_y, 88, 30, TRUE);
    MoveWindow(g.lbl_rem_cnt, ix + 664, tb_y + 5, std::max(100, (w - 252) - (ix + 664)), 20, TRUE);
    MoveWindow(g.btn_rem_del, w - 244, tb_y, 216, 30, TRUE);
    MoveWindow(g.lbl_rem_notice, ix, tb_y + 38, iw, 22, TRUE);
    MoveWindow(g.lv_remote, ix, tb_y + 66, iw, std::max(120, (card_y + card_h - 12) - (tb_y + 66)), TRUE);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g.hwnd = hwnd;
            enable_dark_titlebar(hwnd);
            DragAcceptFiles(hwnd, TRUE);

            g.f_title = make_ui_font(16, true);
            g.f_ui = make_ui_font(10, false);
            g.f_ui_bold = make_ui_font(10, true);
            g.f_small = make_ui_font(9, false);
            g.f_small_bold = make_ui_font(9, true);
            g.f_mono = make_ui_font(10, false, false, L"Consolas");
            g.f_log = make_ui_font(9, false, false, L"Consolas");

            g.br_main = CreateSolidBrush(COL_BG_MAIN);
            g.br_card = CreateSolidBrush(COL_BG_CARD);
            g.br_log = CreateSolidBrush(COL_LOG_BG);

            std::string title_s = std::string("GDJ PS5 Trainer GitHub 업로더 v") + CPP_APP_VERSION;
            g.lbl_title = CreateWindowW(L"STATIC", utf8_to_wide(title_s).c_str(), WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_title, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_title), TRUE);

            std::string sub_s = std::string("대상 저장소: ") + REPO_OWNER + "/" + REPO_NAME + " (" + BRANCH + ")";
            g.lbl_sub = CreateWindowW(L"STATIC", utf8_to_wide(sub_s).c_str(), WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_sub, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.btn_open_gh = CreateWindowW(L"BUTTON", L"🌐 GitHub 열기", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_OPEN_GH), g.hInst, nullptr);

            // Auth Card
            g.lbl_tok = CreateWindowW(L"STATIC", L"GitHub 토큰 (PAT):", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_tok, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.edit_tok = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL | ES_PASSWORD, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_TOKEN), g.hInst, nullptr);
            SendMessageW(g.edit_tok, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_mono), TRUE);
            g.chk_show_tok = CreateWindowW(L"BUTTON", L"표시", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_CHK_SHOW_TOKEN), g.hInst, nullptr);
            SendMessageW(g.chk_show_tok, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.btn_verify_tok = CreateWindowW(L"BUTTON", L"✅ 토큰 확인 및 자동 저장", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_VERIFY_TOKEN), g.hInst, nullptr);
            g.btn_tok_help = CreateWindowW(L"BUTTON", L"토큰 발급 방법", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_TOKEN_HELP), g.hInst, nullptr);

            g.lbl_auth_saved = CreateWindowW(L"STATIC", L"✅ GitHub 토큰 저장 완료", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_auth_saved, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);
            g.btn_sync_saved = CreateWindowW(L"BUTTON", L"🔄 기존 목록 동기화", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_SYNC_SAVED), g.hInst, nullptr);
            g.btn_change_tok = CreateWindowW(L"BUTTON", L"토큰 변경", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_CHANGE_TOKEN), g.hInst, nullptr);

            // Watch Card
            g.lbl_watch = CreateWindowW(L"STATIC", L"📂 자동 감시 폴더:", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_watch, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);
            g.edit_watch_dir = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_WATCH_DIR), g.hInst, nullptr);
            SendMessageW(g.edit_watch_dir, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.btn_watch_browse = CreateWindowW(L"BUTTON", L"폴더 지정", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_WATCH_BROWSE), g.hInst, nullptr);
            g.btn_watch_now = CreateWindowW(L"BUTTON", L"🔄 지금 비교·자동 업로드", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_WATCH_NOW), g.hInst, nullptr);
            g.btn_watch_toggle = CreateWindowW(L"BUTTON", L"▶ 자동 감시 시작", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_WATCH_TOGGLE), g.hInst, nullptr);

            g.lbl_watch_badge = CreateWindowW(L"STATIC", L"⚪ 자동 감시 OFF", WS_CHILD | WS_VISIBLE | SS_CENTER, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_watch_badge, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_small_bold), TRUE);
            g.lbl_watch_status = CreateWindowW(L"STATIC", L"자동 감시가 꺼져 있습니다. 폴더 지정 후 [▶ 자동 감시 시작]을 눌러주세요. (위치 자동 저장)", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_watch_status, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_small), TRUE);

            // 라운드 필 탭 버튼 (기본 Win32 탭 대신 다운로더 스타일 모던 탭)
            g.btn_tab_upload = CreateWindowW(L"BUTTON", L"📤 트레이너 업로드", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_TAB_BTN_UPLOAD), g.hInst, nullptr);
            g.btn_tab_remote = CreateWindowW(L"BUTTON", L"🗂 GitHub 등록 목록 조회 / 삭제", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_TAB_BTN_REMOTE), g.hInst, nullptr);

            // Tab 0
            g.btn_add_files = CreateWindowW(L"BUTTON", L"📄 트레이너 파일 추가 (.mc4/.shn)", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ADD_FILES), g.hInst, nullptr);
            g.btn_add_folder = CreateWindowW(L"BUTTON", L"📁 폴더 전체 추가", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_ADD_FOLDER), g.hInst, nullptr);
            g.btn_remove_sel = CreateWindowW(L"BUTTON", L"선택 제거", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REMOVE_SEL), g.hInst, nullptr);
            g.btn_clear_all = CreateWindowW(L"BUTTON", L"목록 비우기", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_CLEAR_ALL), g.hInst, nullptr);
            g.lbl_wait_cnt = CreateWindowW(L"STATIC", L"대기 파일: 0개", WS_CHILD | WS_VISIBLE | SS_RIGHT, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_wait_cnt, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);

            g.btn_drop_zone = CreateWindowW(L"BUTTON", L"📥 .mc4 / .shn / .json / .xml 파일을 여기에 끌어다 놓으세요 (자동 분석 · 누락 파일 자동 제외)",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_DROP_ZONE), g.hInst, nullptr);

            g.lv_upload = CreateWindowExW(0, WC_LISTVIEWW, L"",
                WS_CHILD | WS_VISIBLE | WS_BORDER | LVS_REPORT | LVS_SHOWSELALWAYS, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_LV_UPLOAD), g.hInst, nullptr);
            SendMessageW(g.lv_upload, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            ListView_SetExtendedListViewStyle(g.lv_upload, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(g.lv_upload, COL_BG_MAIN);
            ListView_SetTextBkColor(g.lv_upload, COL_BG_MAIN);
            ListView_SetTextColor(g.lv_upload, COL_TEXT_PRIMARY);
            {
                const wchar_t* hdrs[7] = { L"Game (EN)", L"게임 (한글)", L"Title ID", L"Version", L"Cheats", L"File", L"상태" };
                int wids[7] = { 230, 210, 110, 105, 70, 240, 180 };
                for (int i = 0; i < 7; ++i) {
                    LVCOLUMNW lvc{ LVCF_TEXT | LVCF_WIDTH, 0, wids[i], const_cast<wchar_t*>(hdrs[i]) };
                    ListView_InsertColumn(g.lv_upload, i, &lvc);
                }
            }

            g.lbl_edit_hint = CreateWindowW(L"STATIC", L"자동 추출 / 품번 검색 결과 확인 및 수동 입력 (검색되지 않으면 아래 칸에 직접 입력 후 [적용] 또는 바로 업로드)", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_edit_hint, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_small_bold), TRUE);

            auto mk_lbl = [&](const wchar_t* t) {
                HWND h = CreateWindowW(L"STATIC", t, WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
                SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
                return h;
            };
            auto mk_edt = [&](int id) {
                HWND h = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), g.hInst, nullptr);
                SendMessageW(h, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
                return h;
            };
            g.lbl_tid = mk_lbl(L"Title ID:"); g.edit_tid = mk_edt(IDC_EDIT_TID);
            g.lbl_ver = mk_lbl(L"Version:"); g.edit_ver = mk_edt(IDC_EDIT_VER);
            g.lbl_en  = mk_lbl(L"Game (EN):"); g.edit_en = mk_edt(IDC_EDIT_EN);
            g.lbl_ko  = mk_lbl(L"게임 (한글):"); g.edit_ko = mk_edt(IDC_EDIT_KO);
            g.lbl_ch  = mk_lbl(L"Cheats:"); g.edit_ch = mk_edt(IDC_EDIT_CHEATS);
            g.btn_lookup = CreateWindowW(L"BUTTON", L"🔍 품번 검색", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_LOOKUP), g.hInst, nullptr);
            g.btn_apply_edit = CreateWindowW(L"BUTTON", L"적용", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_APPLY_EDIT), g.hInst, nullptr);

            g.chk_upd_readme = CreateWindowW(L"BUTTON", L"README.md 표 동일 형식 자동 추가 + 다운로더 NEW 자동 등록", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_CHK_UPD_README), g.hInst, nullptr);
            SendMessageW(g.chk_upd_readme, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            SendMessageW(g.chk_upd_readme, BM_SETCHECK, BST_CHECKED, 0);
            g.lbl_commit = mk_lbl(L"커밋 메시지(선택):");
            g.edit_commit = mk_edt(IDC_EDIT_COMMIT_MSG);
            g.btn_upload = CreateWindowW(L"BUTTON", L"🚀 GitHub에 업로드 시작", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_UPLOAD), g.hInst, nullptr);

            // Tab 1
            g.lbl_rem_search = CreateWindowW(L"STATIC", L"🔍 트레이너 조회 (게임명 / PPSA / 파일명):", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_rem_search, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.edit_rem_search = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_REMOTE_SEARCH), g.hInst, nullptr);
            SendMessageW(g.edit_rem_search, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.btn_rem_search = CreateWindowW(L"BUTTON", L"🔍 조회", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REMOTE_SEARCH), g.hInst, nullptr);
            g.btn_rem_sync = CreateWindowW(L"BUTTON", L"🔄 동기화", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REMOTE_SYNC), g.hInst, nullptr);
            g.lbl_rem_cnt = CreateWindowW(L"STATIC", L"검색어 입력 후 [조회]를 눌러주세요", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_rem_cnt, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.btn_rem_del = CreateWindowW(L"BUTTON", L"🗑 선택한 항목 GitHub에서만 삭제", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REMOTE_DEL), g.hInst, nullptr);
            g.lbl_rem_notice = CreateWindowW(L"STATIC", L"※ 검색한 트레이너만 조회됩니다. 삭제 시 내 PC의 로컬 파일은 절대 삭제되지 않으며, GitHub 저장소에서만 삭제됩니다.", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_rem_notice, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_small), TRUE);

            g.lv_remote = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                WS_CHILD | LVS_REPORT | LVS_SHOWSELALWAYS, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_LV_REMOTE), g.hInst, nullptr);
            SendMessageW(g.lv_remote, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            ListView_SetExtendedListViewStyle(g.lv_remote, LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);
            ListView_SetBkColor(g.lv_remote, COL_BG_MAIN);
            ListView_SetTextBkColor(g.lv_remote, COL_BG_MAIN);
            ListView_SetTextColor(g.lv_remote, COL_TEXT_PRIMARY);
            {
                const wchar_t* hdrs[6] = { L"Game (EN)", L"게임 (한글)", L"Title ID", L"Version", L"Cheats", L"File" };
                int wids[6] = { 270, 250, 120, 115, 85, 280 };
                for (int i = 0; i < 6; ++i) {
                    LVCOLUMNW lvc{ LVCF_TEXT | LVCF_WIDTH, 0, wids[i], const_cast<wchar_t*>(hdrs[i]) };
                    ListView_InsertColumn(g.lv_remote, i, &lvc);
                }
            }

            // Bottom
            g.progress = CreateWindowW(PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_PROGRESS), g.hInst, nullptr);
            g.edit_log = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_LOG), g.hInst, nullptr);
            SendMessageW(g.edit_log, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_log), TRUE);

            switch_main_tab(0);
            load_config();
            post_log("[드래그 앤 드롭] Windows 기본 드래그 앤 드롭 활성화 완료.");
            sync_readme_cache(true);
            return 0;
        }
        case WM_DROPFILES: {
            HDROP hDrop = reinterpret_cast<HDROP>(wp);
            UINT cnt = DragQueryFileW(hDrop, 0xFFFFFFFF, nullptr, 0);
            std::vector<std::string> paths;
            for (UINT i = 0; i < cnt; ++i) {
                UINT len = DragQueryFileW(hDrop, i, nullptr, 0);
                std::wstring buf(len + 1, L'\0');
                DragQueryFileW(hDrop, i, buf.data(), len + 1);
                buf.resize(len);
                paths.push_back(wide_to_utf8(buf));
            }
            DragFinish(hDrop);
            if (!paths.empty()) handle_dropped_paths(paths);
            return 0;
        }
        case WM_TIMER: {
            if (wp == IDT_DROP_RESET) {
                KillTimer(hwnd, IDT_DROP_RESET);
                g.drop_zone_green = false;
                set_window_text_utf8(g.btn_drop_zone, "📥 .mc4 / .shn / .json / .xml 파일을 드래그 앤 드롭하세요 — 게임명 · Title ID · 버전 · 치트 개수가 자동 추출됩니다");
                InvalidateRect(g.btn_drop_zone, nullptr, TRUE);
            } else if (wp == IDT_WATCH_TICK) {
                if (!g.is_watching || g.is_uploading) return 0;
                if (g.watch_countdown <= 0) {
                    KillTimer(hwnd, IDT_WATCH_TICK);
                    run_watch_sync(false);
                } else {
                    std::string base_msg = g.watch_last_summary.empty() ? "자동 감시 대기 중" : g.watch_last_summary;
                    set_window_text_utf8(g.lbl_watch_status, base_msg + " · 다음 자동 감지 " + std::to_string(g.watch_countdown) + "초 후");
                    g.watch_status_fg = COL_OK_GREEN;
                    InvalidateRect(g.lbl_watch_status, nullptr, TRUE);
                    --g.watch_countdown;
                }
            }
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 960;
            mmi->ptMinTrackSize.y = 680;
            return 0;
        }
        case WM_SIZE:
            layout_controls(LOWORD(lp), HIWORD(lp));
            return 0;
        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g.br_main);
            draw_ps5_led_bar(hdc, rc.right, 0, 3);
            {
                Gdiplus::Graphics gp(hdc);
                fill_round_rect(gp, 16.0f, 11.0f, 36.0f, 32.0f, 9.0f, to_gp_color(COL_ACCENT));
                fill_round_rect(gp, 16.0f, 50.0f, static_cast<float>(rc.right - 32), 46.0f, 12.0f,
                    to_gp_color(COL_BG_CARD), to_gp_color(COL_BORDER), 1.0f);
                fill_round_rect(gp, 16.0f, 104.0f, static_cast<float>(rc.right - 32), 72.0f, 12.0f,
                    to_gp_color(COL_BG_CARD), to_gp_color(COL_BORDER), 1.0f);
                // 메인 탭 콘텐츠 라운드 카드
                int prog_y = rc.bottom - 78 - 12 - 12 - 6;
                int card_y = 226;
                int card_h = std::max(240, prog_y - card_y - 8);
                fill_round_rect(gp, 16.0f, static_cast<float>(card_y), static_cast<float>(rc.right - 32), static_cast<float>(card_h), 12.0f,
                    to_gp_color(COL_BG_CARD), to_gp_color(COL_BORDER), 1.0f);
            }
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255, 255, 255));
            SelectObject(hdc, g.f_small_bold);
            RECT logo_rc = { 16, 11, 52, 43 };
            DrawTextW(hdc, L"UP", -1, &logo_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return 1;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            if (ctrl == g.lbl_title) { SetBkColor(hdc, COL_BG_MAIN); SetTextColor(hdc, COL_TITLE_BLUE); return reinterpret_cast<LRESULT>(g.br_main); }
            if (ctrl == g.lbl_sub) { SetBkColor(hdc, COL_BG_MAIN); SetTextColor(hdc, COL_TEXT_MUTED); return reinterpret_cast<LRESULT>(g.br_main); }
            if (ctrl == g.lbl_wait_cnt || ctrl == g.lbl_rem_cnt) { SetBkColor(hdc, COL_BG_CARD); SetTextColor(hdc, COL_TEXT_MUTED); return reinterpret_cast<LRESULT>(g.br_card); }
            if (ctrl == g.lbl_rem_search) { SetBkColor(hdc, COL_BG_CARD); SetTextColor(hdc, COL_TEXT_PRIMARY); return reinterpret_cast<LRESULT>(g.br_card); }
            if (ctrl == g.lbl_rem_notice) { SetBkColor(hdc, COL_BG_CARD); SetTextColor(hdc, COL_WARN_YELLOW); return reinterpret_cast<LRESULT>(g.br_card); }
            if (ctrl == g.lbl_auth_saved) { SetBkColor(hdc, COL_BG_CARD); SetTextColor(hdc, COL_OK_GREEN); return reinterpret_cast<LRESULT>(g.br_card); }
            if (ctrl == g.lbl_watch_status) { SetBkColor(hdc, COL_BG_CARD); SetTextColor(hdc, g.watch_status_fg); return reinterpret_cast<LRESULT>(g.br_card); }
            if (ctrl == g.edit_log) { SetBkColor(hdc, COL_LOG_BG); SetTextColor(hdc, COL_LOG_FG); return reinterpret_cast<LRESULT>(g.br_log); }
            SetBkColor(hdc, COL_BG_CARD);
            SetTextColor(hdc, COL_TEXT_PRIMARY);
            return reinterpret_cast<LRESULT>(g.br_card);
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkColor(hdc, COL_BG_MAIN);
            SetTextColor(hdc, COL_TEXT_PRIMARY);
            return reinterpret_cast<LRESULT>(g.br_main);
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            int id = dis->CtlID;
            if (id == IDC_TAB_BTN_UPLOAD || id == IDC_TAB_BTN_REMOTE) {
                bool sel = (id == IDC_TAB_BTN_UPLOAD && g.active_tab == 0) || (id == IDC_TAB_BTN_REMOTE && g.active_tab == 1);
                draw_dark_button(dis, {
                    sel ? COL_ACCENT : COL_BG_CARD, COL_ACCENT_HOV, COL_BORDER,
                    sel ? RGB(255,255,255) : COL_TEXT_MUTED,
                    sel ? COL_ACCENT : COL_BORDER, g.f_ui_bold, sel, COL_ACCENT_HOV, 9.0f, false, COL_BG_MAIN
                });
                return TRUE;
            }
            if (id == IDC_BTN_DROP_ZONE) {
                draw_dark_button(dis, {
                    g.drop_zone_green ? COL_BG_DROP_OK : COL_BG_DROP,
                    g.drop_zone_green ? COL_BG_DROP_OK : COL_BG_DROP,
                    COL_BORDER,
                    COL_TITLE_BLUE,
                    g.drop_zone_green ? COL_OK_GREEN : COL_ACCENT,
                    g.f_ui_bold,
                    false, COL_ACCENT_HOV, 10.0f, true, COL_BG_CARD
                });
                return TRUE;
            }
            if (id == IDC_BTN_REMOTE_DEL) {
                draw_dark_button(dis, { COL_DANGER, COL_DANGER_HOV, COL_BORDER, RGB(255,255,255), COL_DANGER, g.f_ui_bold, false, COL_DANGER_HOV, 8.0f, false, COL_BG_CARD });
                return TRUE;
            }
            if (id == IDC_BTN_VERIFY_TOKEN || id == IDC_BTN_WATCH_TOGGLE || id == IDC_BTN_ADD_FILES ||
                id == IDC_BTN_APPLY_EDIT || id == IDC_BTN_UPLOAD || id == IDC_BTN_REMOTE_SEARCH) {
                draw_dark_button(dis, { COL_ACCENT, COL_ACCENT_HOV, COL_BORDER, RGB(255,255,255), COL_ACCENT, g.f_ui_bold, true, COL_ACCENT_HOV, 8.0f, false, COL_BG_CARD });
                return TRUE;
            }
            COLORREF pbg = (id == IDC_BTN_OPEN_GH) ? COL_BG_MAIN : COL_BG_CARD;
            draw_dark_button(dis, { COL_SEC_BTN, COL_BORDER, COL_BORDER, COL_TEXT_PRIMARY, COL_BORDER, g.f_ui, false, COL_ACCENT_HOV, 8.0f, false, pbg });
            return TRUE;
        }
        case WM_NOTIFY: {
            auto* nm = reinterpret_cast<NMHDR*>(lp);
            if (nm->idFrom == IDC_LV_UPLOAD && nm->code == LVN_ITEMCHANGED) {
                auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((nmlv->uNewState & LVIS_SELECTED) && !(nmlv->uOldState & LVIS_SELECTED)) load_selected_to_edit();
            } else if (nm->idFrom == IDC_LV_UPLOAD && nm->code == NM_CUSTOMDRAW) {
                auto* lvcd = reinterpret_cast<NMLVCUSTOMDRAW*>(lp);
                if (lvcd->nmcd.dwDrawStage == CDDS_PREPAINT) return CDRF_NOTIFYITEMDRAW;
                if (lvcd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
                    int idx = static_cast<int>(lvcd->nmcd.dwItemSpec);
                    if (idx >= 0 && idx < static_cast<int>(g.items.size())) {
                        const auto& it = g.items[idx];
                        if (it.status.rfind("제외", 0) == 0) {
                            lvcd->clrTextBk = COL_SKIP_BG;
                            lvcd->clrText = COL_SKIP_FG;
                        } else if (it.is_dup) {
                            lvcd->clrTextBk = COL_DUP_BG;
                            lvcd->clrText = COL_DUP_FG;
                        }
                    }
                    return CDRF_NEWFONT;
                }
            }
            break;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == IDC_TAB_BTN_UPLOAD) {
                switch_main_tab(0);
            } else if (id == IDC_TAB_BTN_REMOTE) {
                switch_main_tab(1);
            } else if (id == IDC_BTN_OPEN_GH) {
                ShellExecuteW(nullptr, L"open", utf8_to_wide(repo_html_url()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == IDC_CHK_SHOW_TOKEN) {
                bool show = (SendMessageW(g.chk_show_tok, BM_GETCHECK, 0, 0) == BST_CHECKED);
                SendMessageW(g.edit_tok, EM_SETPASSWORDCHAR, show ? 0 : L'*', 0);
                InvalidateRect(g.edit_tok, nullptr, TRUE);
            } else if (id == IDC_BTN_TOKEN_HELP) {
                MessageBoxW(hwnd,
                    L"1. GitHub 로그인 후 우측 상단 프로필 → Settings 클릭\n"
                    L"2. 좌측 맨 아래 Developer settings → Personal access tokens\n"
                    L"3. Tokens (classic) → Generate new token (classic) 클릭\n"
                    L"4. 권한에서 'repo' 체크 후 생성된 토큰(ghp_...)을 복사\n"
                    L"5. 위 입력창에 붙여넣고 [토큰 확인 및 자동 저장]을 한 번만 누르면\n"
                    L"   변경하기 전까지 저장되어 다시 입력할 필요가 없습니다.",
                    L"GitHub 토큰(PAT) 발급 방법", MB_ICONINFORMATION);
            } else if (id == IDC_BTN_VERIFY_TOKEN) {
                std::string tok = trim_copy(get_window_text_utf8(g.edit_tok));
                if (tok.empty()) {
                    MessageBoxW(hwnd, L"먼저 GitHub Personal Access Token을 입력해 주세요.", L"토큰 필요", MB_ICONWARNING);
                    return 0;
                }
                std::thread([tok]() {
                    try {
                        post_log("[인증] GitHub 토큰 권한을 확인하는 중...");
                        JsonValue uinfo = github_api_request("GET", "/user", tok);
                        std::string login = uinfo.get_string("login");
                        JsonValue rinfo = github_api_request("GET", std::string("/repos/") + REPO_OWNER + "/" + REPO_NAME, tok);
                        bool can_push = rinfo.get("permissions").get_bool("push", false);
                        if (!can_push) {
                            post_log("[오류] 저장소 쓰기(push) 권한이 없는 토큰입니다.");
                            post_msgbox(MB_ICONWARNING, "권한 부족", "저장소에 쓰기(push) 권한이 없는 토큰입니다. repo 권한으로 발급해 주세요.");
                            return;
                        }
                        if (g.hwnd) PostMessageW(g.hwnd, WM_APP_AUTH_DONE, 1, reinterpret_cast<LPARAM>(new std::string(login)));
                    } catch (const std::exception& e) {
                        post_log(std::string("[인증 실패] ") + e.what());
                        post_msgbox(MB_ICONERROR, "토큰 확인 실패", e.what());
                    }
                }).detach();
            } else if (id == IDC_BTN_CHANGE_TOKEN) {
                switch_auth_ui(false);
                SetFocus(g.edit_tok);
            } else if (id == IDC_BTN_SYNC_SAVED || id == IDC_BTN_REMOTE_SYNC) {
                sync_readme_cache(false);
            } else if (id == IDC_BTN_WATCH_BROWSE) {
                std::string cur = trim_copy(get_window_text_utf8(g.edit_watch_dir));
                std::string chosen = browse_folder_dialog(hwnd, L"자동 감시할 트레이너 폴더 선택", cur);
                if (!chosen.empty()) {
                    set_window_text_utf8(g.edit_watch_dir, chosen);
                    save_config();
                    post_log("[감시 폴더] 위치가 저장되었습니다: " + chosen);
                    set_window_text_utf8(g.lbl_watch_status, "저장된 감시 폴더: " + chosen + "  (준비 완료)");
                    g.watch_status_fg = COL_TITLE_BLUE;
                    InvalidateRect(g.lbl_watch_status, nullptr, TRUE);
                }
            } else if (id == IDC_BTN_WATCH_NOW) {
                std::string wd = trim_copy(get_window_text_utf8(g.edit_watch_dir));
                std::error_code ec;
                if (wd.empty() || !fs::is_directory(utf8_to_wide(wd), ec)) {
                    MessageBoxW(hwnd, L"먼저 [폴더 지정]으로 트레이너 폴더를 선택해 주세요.", L"감시 폴더 필요", MB_ICONWARNING);
                    return 0;
                }
                if (trim_copy(get_window_text_utf8(g.edit_tok)).empty()) {
                    MessageBoxW(hwnd, L"GitHub 토큰(PAT)을 먼저 확인·저장해 주세요.", L"토큰 필요", MB_ICONWARNING);
                    return 0;
                }
                save_config();
                run_watch_sync(true);
            } else if (id == IDC_BTN_WATCH_TOGGLE) {
                if (g.is_watching) {
                    g.is_watching = false;
                    KillTimer(hwnd, IDT_WATCH_TICK);
                    save_config();
                    set_window_text_utf8(g.btn_watch_toggle, "▶ 자동 감시 시작");
                    set_watch_visual("off", "자동 감시가 중지되었습니다. (감시 폴더 위치는 저장되어 있습니다)", COL_TEXT_MUTED);
                    post_log("[자동 감시 중지]");
                } else {
                    std::string wd = trim_copy(get_window_text_utf8(g.edit_watch_dir));
                    std::error_code ec;
                    if (wd.empty() || !fs::is_directory(utf8_to_wide(wd), ec)) {
                        MessageBoxW(hwnd, L"먼저 [폴더 지정]으로 유효한 트레이너 폴더를 선택해 주세요.", L"감시 폴더 필요", MB_ICONWARNING);
                        return 0;
                    }
                    if (trim_copy(get_window_text_utf8(g.edit_tok)).empty()) {
                        MessageBoxW(hwnd, L"자동 업로드를 위해 GitHub 토큰(PAT)을 먼저 확인·저장해 주세요.", L"토큰 필요", MB_ICONWARNING);
                        return 0;
                    }
                    g.is_watching = true;
                    g.watch_logged_skips.clear();
                    save_config();
                    set_window_text_utf8(g.btn_watch_toggle, "⏹ 자동 감시 중지");
                    post_log("[자동 감시 시작] 폴더: " + wd);
                    run_watch_sync(false);
                }
            } else if (id == IDC_BTN_ADD_FILES || id == IDC_BTN_DROP_ZONE) {
                auto paths = open_files_dialog(hwnd, L"업로드할 트레이너 파일 선택",
                    L"PS4/PS5 트레이너 파일 (*.mc4;*.shn;*.json;*.xml)\0*.mc4;*.shn;*.json;*.xml\0모든 파일 (*.*)\0*.*\0");
                if (!paths.empty()) append_paths(paths);
            } else if (id == IDC_BTN_ADD_FOLDER) {
                std::string folder = browse_folder_dialog(hwnd, L"트레이너 파일이 있는 폴더 선택", "");
                if (!folder.empty()) {
                    std::vector<std::string> paths;
                    std::error_code ec;
                    for (const auto& ent : fs::directory_iterator(utf8_to_wide(folder), ec)) {
                        if (ent.is_regular_file(ec)) {
                            std::string fp = wide_to_utf8(ent.path().wstring());
                            if (is_supported_trainer_file(fp)) paths.push_back(fp);
                        }
                    }
                    std::sort(paths.begin(), paths.end());
                    if (paths.empty()) MessageBoxW(hwnd, L"선택한 폴더에 트레이너 파일(.mc4/.shn/.json/.xml)이 없습니다.", L"파일 없음", MB_ICONINFORMATION);
                    else append_paths(paths);
                }
            } else if (id == IDC_BTN_REMOVE_SEL) {
                std::set<int> sel_idx;
                int s = -1;
                while ((s = ListView_GetNextItem(g.lv_upload, s, LVNI_SELECTED)) != -1) sel_idx.insert(s);
                for (auto it = sel_idx.rbegin(); it != sel_idx.rend(); ++it) {
                    if (*it >= 0 && *it < static_cast<int>(g.items.size())) g.items.erase(g.items.begin() + *it);
                }
                rebuild_upload_listview();
            } else if (id == IDC_BTN_CLEAR_ALL) {
                g.items.clear();
                rebuild_upload_listview();
            } else if (id == IDC_BTN_APPLY_EDIT) {
                apply_edit_to_selected();
            } else if (id == IDC_BTN_LOOKUP) {
                int sel = ListView_GetNextItem(g.lv_upload, -1, LVNI_SELECTED);
                if (sel < 0 || sel >= static_cast<int>(g.items.size())) {
                    MessageBoxW(hwnd, L"품번으로 검색할 항목을 먼저 표에서 선택해 주세요.", L"선택 필요", MB_ICONINFORMATION);
                    return 0;
                }
                apply_edit_to_selected();
                auto& it = g.items[sel];
                if (!it.is_dup) { it.status = "품번 검색 중..."; refresh_upload_row(sel); }
                int iid = it.id;
                std::string tid = it.title_id, en = it.game_en, ko = it.game_ko;
                std::thread([iid, tid, en, ko]() mutable {
                    lookup_game_by_title_id(tid, en, ko);
                    if (g.hwnd) PostMessageW(g.hwnd, WM_APP_LOOKUP_DONE, 0, reinterpret_cast<LPARAM>(new LookupResultMsg{ iid, en, ko, true }));
                }).detach();
            } else if (id == IDC_BTN_UPLOAD) {
                start_upload();
            } else if (id == IDC_BTN_REMOTE_SEARCH) {
                if (trim_copy(get_window_text_utf8(g.edit_rem_search)).empty()) {
                    ListView_DeleteAllItems(g.lv_remote);
                    MessageBoxW(hwnd, L"조회할 게임명, PPSA 품번 또는 파일명을 입력한 뒤 [조회]를 눌러주세요.", L"검색어 필요", MB_ICONINFORMATION);
                    SetFocus(g.edit_rem_search);
                    return 0;
                }
                refresh_remote_listview();
            } else if (id == IDC_BTN_REMOTE_DEL) {
                delete_selected_remote();
            } else if (id == IDC_EDIT_WATCH_DIR && code == EN_KILLFOCUS) {
                save_config();
            }
            return 0;
        }
        case WM_APP_AUTH_DONE: {
            auto* login = reinterpret_cast<std::string*>(lp);
            if (login) {
                g.verified_user = *login;
                delete login;
                switch_auth_ui(true);
                save_config();
                post_log("[인증 완료] " + g.verified_user + " 계정으로 확인 및 저장되었습니다.");
                sync_readme_cache(true);
                MessageBoxW(hwnd, utf8_to_wide(g.verified_user + " 계정으로 인증되어 저장되었습니다.\n변경하기 전까지는 다음부터 토큰을 다시 입력하지 않아도 됩니다.").c_str(), L"토큰 확인 및 저장 완료", MB_ICONINFORMATION);
            }
            return 0;
        }
        case WM_APP_README_SYNCED: {
            auto* msg = reinterpret_cast<ReadmeSyncMsg*>(lp);
            if (msg) {
                if (msg->ok) {
                    g.remote_rows = std::move(msg->rows);
                    g.readme_cache_by_title.clear();
                    g.existing_files_map.clear();
                    for (const auto& r : g.remote_rows) {
                        if (!r.title_id.empty()) g.readme_cache_by_title[to_upper_copy(r.title_id)] = { r.game_en, r.game_ko };
                        if (!r.filename.empty()) g.existing_files_map[to_lower_copy(r.filename)] = r;
                    }
                    post_log("[동기화] GitHub 기존 트레이너 " + std::to_string(g.remote_rows.size()) + "개 목록 로드 완료 (중복 검사·조회 준비됨)");
                    refresh_remote_listview();
                    if (!msg->silent) {
                        MessageBoxW(hwnd, utf8_to_wide("GitHub 트레이너 " + std::to_string(g.remote_rows.size()) + "개 목록을 동기화했습니다.").c_str(), L"동기화 완료", MB_ICONINFORMATION);
                    }
                } else if (!msg->silent) {
                    post_log("[동기화 실패] " + msg->err);
                    MessageBoxW(hwnd, utf8_to_wide(msg->err).c_str(), L"동기화 실패", MB_ICONERROR);
                }
                delete msg;
            }
            return 0;
        }
        case WM_APP_LOOKUP_DONE: {
            auto* m = reinterpret_cast<LookupResultMsg*>(lp);
            if (m) {
                for (int i = 0; i < static_cast<int>(g.items.size()); ++i) {
                    if (g.items[i].id == m->item_id) {
                        auto& cur = g.items[i];
                        if (cur.game_en.empty() && !m->game_en.empty()) cur.game_en = m->game_en;
                        if (cur.game_ko.empty() && !m->game_ko.empty()) cur.game_ko = m->game_ko;
                        auto reasons = validate_trainer_entry(cur.title_id, cur.game_en, cur.game_ko, cur.cheats);
                        if (!reasons.empty()) cur.status = "제외 예정 (" + reasons[0] + ")";
                        else if (cur.is_dup) cur.status = "중복 (덮어쓰기 가능)";
                        else cur.status = (!cur.game_en.empty() && !cur.game_ko.empty()) ? "준비 완료" : "일부 수동 입력 가능";
                        refresh_upload_row(i);
                        if (ListView_GetNextItem(g.lv_upload, -1, LVNI_SELECTED) == i) load_selected_to_edit();
                        if (!cur.game_en.empty() || !cur.game_ko.empty()) {
                            post_log("[품번 검색] " + (!cur.title_id.empty() ? cur.title_id : cur.filename) + " -> EN: " + (cur.game_en.empty() ? "-" : cur.game_en) + " / KO: " + (cur.game_ko.empty() ? "-" : cur.game_ko));
                        } else if (m->manual_trigger) {
                            MessageBoxW(hwnd, L"게임명을 온라인에서 찾지 못했습니다.\n하단 Game (EN) / 게임 (한글) 칸에 직접 입력 후 [적용]을 눌러주세요.", L"품번 검색 결과 없음", MB_ICONINFORMATION);
                        }
                        break;
                    }
                }
                delete m;
            }
            return 0;
        }
        case WM_APP_UPLOAD_DONE: {
            g.is_uploading = false;
            EnableWindow(g.btn_upload, TRUE);
            sync_readme_cache(true);
            return 0;
        }
        case WM_APP_DELETE_DONE: {
            g.is_uploading = false;
            EnableWindow(g.btn_upload, TRUE);
            EnableWindow(g.btn_watch_now, TRUE);
            EnableWindow(g.btn_rem_del, TRUE);
            sync_readme_cache(true);
            return 0;
        }
        case WM_APP_WATCH_VISUAL: {
            auto* v = reinterpret_cast<WatchVisualMsg*>(lp);
            if (v) {
                g.watch_badge_state = v->state;
                if (v->state == "off") set_window_text_utf8(g.lbl_watch_badge, "⚪ 자동 감시 OFF");
                else if (v->state == "scanning") set_window_text_utf8(g.lbl_watch_badge, "🔄 감지·비교 중...");
                else if (v->state == "uploading") set_window_text_utf8(g.lbl_watch_badge, "⬆ 자동 업로드 중...");
                else set_window_text_utf8(g.lbl_watch_badge, "🟢 자동 감시 ON");
                if (!v->text.empty()) {
                    set_window_text_utf8(g.lbl_watch_status, v->text);
                    g.watch_status_fg = v->fg;
                }
                InvalidateRect(g.lbl_watch_status, nullptr, TRUE);
                delete v;
            }
            return 0;
        }
        case WM_APP_WATCH_DONE: {
            auto* sum = reinterpret_cast<std::string*>(lp);
            if (sum) {
                g.watch_last_summary = *sum;
                delete sum;
            }
            g.is_uploading = false;
            EnableWindow(g.btn_upload, TRUE);
            EnableWindow(g.btn_watch_now, TRUE);
            sync_readme_cache(true);
            if (g.is_watching) {
                g.watch_countdown = WATCH_INTERVAL_SEC;
                set_watch_visual("on", g.watch_last_summary, COL_OK_GREEN);
                SetTimer(hwnd, IDT_WATCH_TICK, 1000, nullptr);
            } else {
                set_watch_visual("off", g.watch_last_summary.empty() ? "자동 감시 OFF · 폴더 비교 완료" : g.watch_last_summary, COL_TEXT_MUTED);
            }
            return 0;
        }
        case WM_APP_LOG: {
            auto* s = reinterpret_cast<std::string*>(lp);
            if (s) {
                int len = GetWindowTextLengthW(g.edit_log);
                SendMessageW(g.edit_log, EM_SETSEL, len, len);
                SendMessageW(g.edit_log, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(utf8_to_wide(*s + "\r\n").c_str()));
                delete s;
            }
            return 0;
        }
        case WM_APP_PROGRESS_RANGE:
            SendMessageW(g.progress, PBM_SETRANGE32, 0, lp);
            return 0;
        case WM_APP_PROGRESS_POS:
            SendMessageW(g.progress, PBM_SETPOS, lp, 0);
            return 0;
        case WM_APP_MSGBOX: {
            auto* d = reinterpret_cast<MsgBoxData*>(lp);
            if (d) { MessageBoxW(hwnd, d->text.c_str(), d->title.c_str(), d->type); delete d; }
            return 0;
        }
        case WM_CLOSE:
            KillTimer(hwnd, IDT_WATCH_TICK);
            save_config();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_TAB_CLASSES | ICC_LISTVIEW_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    ULONG_PTR gdiplus_token = 0;
    Gdiplus::GdiplusStartupInput gdi_in;
    Gdiplus::GdiplusStartup(&gdiplus_token, &gdi_in, nullptr);

    g.hInst = hInst;
    g.base_dir = get_exe_dir_utf8();
    g.config_file = g.base_dir + "\\uploader_config.json";

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"GDJUploaderMainWnd";
    RegisterClassExW(&wc);

    std::wstring wtitle = utf8_to_wide(std::string("GDJ PS5 Trainer Uploader v") + CPP_APP_VERSION);
    HWND hwnd = CreateWindowExW(0, L"GDJUploaderMainWnd", wtitle.c_str(),
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1280, 880,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(hwnd, g.loaded_zoomed ? SW_SHOWMAXIMIZED : nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    Gdiplus::GdiplusShutdown(gdiplus_token);
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
