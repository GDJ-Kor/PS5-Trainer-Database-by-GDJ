// GDJ PS5 Trainer Downloader V2.0 (Native C++20 / Win32 / GDI+ / WinHTTP / Winsock2)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <windows.h>
#include <commctrl.h>
#include <gdiplus.h>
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
#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <mutex>
#include <queue>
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
constexpr COLORREF COL_BG_HEADER    = RGB(15, 22, 35);    // #0f1623
constexpr COLORREF COL_BG_ROW       = RGB(15, 22, 35);    // #0f1623
constexpr COLORREF COL_BG_ROW_ALT   = RGB(21, 30, 46);    // #151e2e
constexpr COLORREF COL_BG_ROW_NEW   = RGB(18, 34, 62);    // #12223e
constexpr COLORREF COL_BORDER       = RGB(36, 52, 82);    // #243452
constexpr COLORREF COL_TEXT_PRIMARY = RGB(238, 244, 255); // #eef4ff
constexpr COLORREF COL_TEXT_MUTED   = RGB(139, 155, 180); // #8b9bb4
constexpr COLORREF COL_LINK_BLUE    = RGB(0, 212, 255);   // #00d4ff
constexpr COLORREF COL_ACCENT_BLUE  = RGB(47, 129, 247);  // #2f81f7
constexpr COLORREF COL_ACCENT_HOV   = RGB(0, 212, 255);   // #00d4ff
constexpr COLORREF COL_SEC_BTN      = RGB(21, 30, 46);    // #151e2e
constexpr COLORREF COL_NEW_BG       = RGB(255, 59, 92);   // #ff3b5c
constexpr COLORREF COL_CHEAT_BG     = RGB(20, 42, 74);    // #142a4a
constexpr COLORREF COL_CHEAT_FG     = RGB(0, 212, 255);   // #00d4ff
constexpr COLORREF COL_LOG_BG       = RGB(5, 8, 14);      // #05080e
constexpr COLORREF COL_LOG_FG       = RGB(159, 179, 200); // #9fb3c8
constexpr COLORREF COL_BANNER_BG    = RGB(18, 36, 68);    // #122444

constexpr int ROW_HEIGHT = 70;
constexpr int HDR_HEIGHT = 40;
constexpr int BASE_COL_WIDTHS[8] = { 48, 66, 275, 255, 122, 120, 102, 290 };

enum CtrlId {
    IDC_BTN_REPO = 1001,
    IDC_BTN_UPDATE,
    IDC_BTN_REFRESH,
    IDC_EDIT_SEARCH,
    IDC_CHK_ONLY_NEW,
    IDC_BTN_SEL_ALL,
    IDC_BTN_DESEL_ALL,
    IDC_TAB_BOTTOM,
    IDC_EDIT_SAVE_DIR,
    IDC_BTN_BROWSE,
    IDC_BTN_OPEN_DIR,
    IDC_BTN_DL_PC,
    IDC_EDIT_FTP_IP,
    IDC_EDIT_FTP_PORT,
    IDC_EDIT_FTP_PATH,
    IDC_BTN_FTP_TEST,
    IDC_BTN_FTP_SEND,
    IDC_PROGRESS,
    IDC_EDIT_LOG,
    IDC_BANNER_BTN,
    IDC_GRID_CANVAS,
};

enum CustomMsg {
    WM_APP_CATALOG_DONE = WM_APP + 10,
    WM_APP_ICON_READY,
    WM_APP_LOG,
    WM_APP_PROGRESS_RANGE,
    WM_APP_PROGRESS_POS,
    WM_APP_BUSY,
    WM_APP_MSGBOX,
    WM_APP_UPDATE_INFO,
    WM_APP_CHEAT_TITLES,
    WM_APP_UPDATE_BADGE,
    WM_APP_ITEM_ENRICHED,
};

struct MsgBoxData {
    UINT type;
    std::wstring title;
    std::wstring text;
};

struct IconReadyData {
    std::string cache_key;
    HBITMAP hbm;
    int gen;
};

struct CheatTitlesMsg {
    HWND popup_hwnd;
    std::string filename;
    std::vector<std::string> titles;
};

struct EnrichResultMsg {
    int gen;
    TrainerCatalogItem item;
};

// 간단한 6-스레드 아이콘 로더 풀
class IconThreadPool {
public:
    explicit IconThreadPool(size_t n) {
        for (size_t i = 0; i < n; ++i) {
            workers_.emplace_back([this]() {
                while (true) {
                    std::function<void()> task;
                    {
                        std::unique_lock<std::mutex> lk(mu_);
                        cv_.wait(lk, [this] { return stop_ || !tasks_.empty(); });
                        if (stop_ && tasks_.empty()) return;
                        task = std::move(tasks_.front());
                        tasks_.pop();
                    }
                    task();
                }
            });
        }
    }
    ~IconThreadPool() {
        {
            std::lock_guard<std::mutex> lk(mu_);
            stop_ = true;
        }
        cv_.notify_all();
        for (auto& t : workers_) {
            if (t.joinable()) t.join();
        }
    }
    void submit(std::function<void()> fn) {
        {
            std::lock_guard<std::mutex> lk(mu_);
            if (stop_) return;
            tasks_.push(std::move(fn));
        }
        cv_.notify_one();
    }
private:
    std::mutex mu_;
    std::condition_variable cv_;
    std::queue<std::function<void()>> tasks_;
    std::vector<std::thread> workers_;
    bool stop_ = false;
};

struct AppState {
    HINSTANCE hInst = nullptr;
    HWND hwnd = nullptr;
    HWND lbl_title = nullptr;
    HWND lbl_stats = nullptr;
    HWND btn_repo = nullptr;
    HWND btn_update = nullptr;
    HWND btn_refresh = nullptr;

    HWND lbl_search = nullptr;
    HWND edit_search = nullptr;
    HWND chk_only_new = nullptr;
    HWND btn_sel_all = nullptr;
    HWND btn_desel_all = nullptr;
    HWND lbl_sel_count = nullptr;

    HWND grid_hwnd = nullptr;
    HWND tab_ctrl = nullptr;

    // Tab 0: PC 저장
    HWND lbl_save_dir = nullptr;
    HWND edit_save_dir = nullptr;
    HWND btn_browse = nullptr;
    HWND btn_open_dir = nullptr;
    HWND btn_dl_pc = nullptr;

    // Tab 1: PS5 FTP
    HWND lbl_ftp_ip = nullptr;
    HWND edit_ftp_ip = nullptr;
    HWND lbl_ftp_port = nullptr;
    HWND edit_ftp_port = nullptr;
    HWND lbl_ftp_path = nullptr;
    HWND edit_ftp_path = nullptr;
    HWND btn_ftp_test = nullptr;
    HWND btn_ftp_send = nullptr;

    HWND progress = nullptr;
    HWND edit_log = nullptr;
    HWND banner_hwnd = nullptr;

    HFONT f_title = nullptr;
    HFONT f_ui = nullptr;
    HFONT f_ui_bold = nullptr;
    HFONT f_small_bold = nullptr;
    HFONT f_mono = nullptr;
    HFONT f_mono_ul = nullptr;
    HFONT f_log = nullptr;

    HBRUSH br_main = nullptr;
    HBRUSH br_header = nullptr;
    HBRUSH br_log = nullptr;
    HBRUSH br_banner = nullptr;

    std::string base_dir;
    std::string config_file;
    std::string meta_cache_file;
    std::string icon_cache_dir;

    std::vector<TrainerCatalogItem> catalog;
    std::vector<size_t> filtered_indices;
    std::set<std::string> selected_files;
    std::vector<std::string> known_files;
    std::map<std::string, std::vector<std::string>> cheat_titles_cache;
    std::map<std::string, HBITMAP> icon_cache;
    std::set<std::string> icon_requested;

    int scroll_y = 0;
    int col_widths[8] = { 48, 66, 275, 255, 122, 120, 102, 290 };
    std::atomic<int> render_gen{ 0 };
    std::atomic<bool> is_busy{ false };
    std::unique_ptr<IconThreadPool> icon_pool;

    RECT last_normal_rc{ 0, 0, 1360, 880 };
    bool has_normal_rc = false;
    bool loaded_zoomed = false;
};

AppState g;

void post_log(const std::string& msg) {
    if (!g.hwnd) return;
    auto* p = new std::string(msg);
    PostMessageW(g.hwnd, WM_APP_LOG, 0, reinterpret_cast<LPARAM>(p));
}

void post_msgbox(UINT type, const std::string& title, const std::string& text) {
    if (!g.hwnd) return;
    auto* d = new MsgBoxData{ type, utf8_to_wide(title), utf8_to_wide(text) };
    PostMessageW(g.hwnd, WM_APP_MSGBOX, 0, reinterpret_cast<LPARAM>(d));
}

void set_busy(bool busy) {
    g.is_busy = busy;
    if (g.hwnd) PostMessageW(g.hwnd, WM_APP_BUSY, busy ? 1 : 0, 0);
}

void update_sel_count_label() {
    set_window_text_utf8(g.lbl_sel_count, "선택됨: " + std::to_string(g.selected_files.size()) + "개");
}

void save_config() {
    if (!g.hwnd) return;
    WINDOWPLACEMENT wp{};
    wp.length = sizeof(wp);
    GetWindowPlacement(g.hwnd, &wp);
    bool zoomed = (wp.showCmd == SW_SHOWMAXIMIZED);
    RECT rc = wp.rcNormalPosition;
    int w = rc.right - rc.left;
    int h = rc.bottom - rc.top;
    char geom_buf[64]{};
    std::snprintf(geom_buf, sizeof(geom_buf), "%dx%d+%d+%d", w, h, rc.left, rc.top);

    JsonValue cfg = JsonValue::object();
    cfg["save_dir"] = trim_copy(get_window_text_utf8(g.edit_save_dir));
    cfg["ftp_ip"] = trim_copy(get_window_text_utf8(g.edit_ftp_ip));
    cfg["ftp_port"] = trim_copy(get_window_text_utf8(g.edit_ftp_port));
    cfg["ftp_path"] = trim_copy(get_window_text_utf8(g.edit_ftp_path));
    JsonArray kf;
    for (const auto& s : g.known_files) kf.push_back(s);
    cfg["known_files"] = JsonValue(std::move(kf));
    cfg["window_geometry"] = std::string(geom_buf);
    cfg["window_zoomed"] = zoomed;

    std::ofstream ofs(utf8_to_wide(g.config_file).c_str(), std::ios::binary);
    if (ofs) {
        std::string out = cfg.dump(2);
        ofs.write(out.data(), static_cast<std::streamsize>(out.size()));
    }
}

void load_config() {
    std::ifstream ifs(utf8_to_wide(g.config_file).c_str(), std::ios::binary);
    if (!ifs) return;
    std::string raw((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
    JsonValue cfg;
    if (!JsonValue::parse(raw, cfg) || !cfg.is_object()) return;

    if (!cfg.get_string("save_dir").empty()) set_window_text_utf8(g.edit_save_dir, cfg.get_string("save_dir"));
    if (!cfg.get_string("ftp_ip").empty()) set_window_text_utf8(g.edit_ftp_ip, cfg.get_string("ftp_ip"));
    if (!cfg.get_string("ftp_port").empty()) set_window_text_utf8(g.edit_ftp_port, cfg.get_string("ftp_port"));
    if (!cfg.get_string("ftp_path").empty()) set_window_text_utf8(g.edit_ftp_path, cfg.get_string("ftp_path"));

    if (cfg.get("known_files").is_array()) {
        g.known_files.clear();
        for (const auto& v : cfg.get("known_files").as_array()) {
            std::string s = v.as_string();
            if (!s.empty()) g.known_files.push_back(s);
        }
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
}

void update_grid_scrollbar() {
    if (!g.grid_hwnd) return;
    RECT rc{};
    GetClientRect(g.grid_hwnd, &rc);
    int view_h = std::max(1, static_cast<int>(rc.bottom - HDR_HEIGHT));
    int total_h = static_cast<int>(g.filtered_indices.size()) * ROW_HEIGHT;
    int max_scroll = std::max(0, total_h - view_h);
    if (g.scroll_y > max_scroll) g.scroll_y = max_scroll;
    if (g.scroll_y < 0) g.scroll_y = 0;

    SCROLLINFO si{};
    si.cbSize = sizeof(si);
    si.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    si.nMin = 0;
    si.nMax = std::max(0, total_h - 1);
    si.nPage = static_cast<UINT>(view_h);
    si.nPos = g.scroll_y;
    SetScrollInfo(g.grid_hwnd, SB_VERT, &si, TRUE);
    InvalidateRect(g.grid_hwnd, nullptr, FALSE);
}

void apply_filter() {
    std::string q = to_lower_copy(trim_copy(get_window_text_utf8(g.edit_search)));
    bool only_new = (SendMessageW(g.chk_only_new, BM_GETCHECK, 0, 0) == BST_CHECKED);

    ++g.render_gen;
    g.filtered_indices.clear();
    for (size_t i = 0; i < g.catalog.size(); ++i) {
        const auto& it = g.catalog[i];
        if (only_new && !it.is_new) continue;
        if (!q.empty()) {
            std::string hay = to_lower_copy(it.game_ko + " " + it.game_en + " " + it.title_id + " " + it.version + " " + it.filename);
            if (hay.find(q) == std::string::npos) continue;
        }
        g.filtered_indices.push_back(i);
    }
    g.scroll_y = 0;
    update_grid_scrollbar();
    update_sel_count_label();
}

void request_icon_async(const TrainerCatalogItem& item) {
    std::string cache_key = to_upper_copy(!item.title_id.empty() ? item.title_id : item.filename);
    if (g.icon_cache.count(cache_key) || g.icon_requested.count(cache_key)) return;
    g.icon_requested.insert(cache_key);
    int gen = g.render_gen.load();
    std::string tid = item.title_id;
    std::string gen_en = item.game_en;
    std::string cdir = g.icon_cache_dir;
    std::string bdir = g.base_dir + "\\icon_cache";

    g.icon_pool->submit([cache_key, tid, gen_en, cdir, bdir, gen]() {
        auto bytes = fetch_official_icon_bytes(tid, gen_en, { cdir, bdir });
        HBITMAP hbm = decode_image_to_hbitmap(bytes, 48, 48);
        auto* d = new IconReadyData{ cache_key, hbm, gen };
        if (g.hwnd) PostMessageW(g.hwnd, WM_APP_ICON_READY, 0, reinterpret_cast<LPARAM>(d));
        else if (hbm) DeleteObject(hbm);
    });
}

void refresh_catalog() {
    set_window_text_utf8(g.lbl_stats, "GitHub에서 최신 목록 불러오는 중...");
    g.cheat_titles_cache.clear();
    auto known_copy = g.known_files;
    std::string mcache = g.meta_cache_file;
    std::thread([known_copy, mcache]() {
        try {
            auto items = fetch_trainer_catalog(known_copy, mcache);
            auto* res = new std::vector<TrainerCatalogItem>(std::move(items));
            if (g.hwnd) PostMessageW(g.hwnd, WM_APP_CATALOG_DONE, 1, reinterpret_cast<LPARAM>(res));
            else delete res;
        } catch (const std::exception& e) {
            auto* err = new std::string(e.what());
            if (g.hwnd) PostMessageW(g.hwnd, WM_APP_CATALOG_DONE, 0, reinterpret_cast<LPARAM>(err));
            else delete err;
        }
    }).detach();
}

void save_metadata_cache() {
    JsonValue root = JsonValue::object();
    for (const auto& it : g.catalog) {
        if ((it.game_en.empty() || it.game_en == "-") &&
            (it.game_ko.empty() || it.game_ko == "-") &&
            (it.cheats.empty() || it.cheats == "-")) {
            continue;
        }
        JsonValue m = JsonValue::object();
        m["game_en"] = it.game_en;
        m["game_ko"] = it.game_ko;
        m["cheats"] = it.cheats;
        if (!it.cheat_titles.empty()) {
            JsonArray arr;
            for (const auto& t : it.cheat_titles) arr.push_back(t);
            m["cheat_titles"] = JsonValue(std::move(arr));
        }
        root[to_lower_copy(it.filename)] = std::move(m);
    }
    std::ofstream ofs(utf8_to_wide(g.meta_cache_file).c_str(), std::ios::binary);
    if (ofs) {
        std::string s = root.dump(-1);
        ofs.write(s.data(), static_cast<std::streamsize>(s.size()));
    }
}

void start_missing_metadata_enrichment() {
    int gen = g.render_gen.load();
    int queued = 0;
    for (const auto& it : g.catalog) {
        bool miss = (it.game_en.empty() || it.game_en == "-") ||
                    (it.game_ko.empty() || it.game_ko == "-") ||
                    (it.cheats.empty() || it.cheats == "-");
        if (!miss) continue;
        ++queued;
        TrainerCatalogItem copy = it;
        g.icon_pool->submit([copy, gen]() mutable {
            if (gen != g.render_gen.load()) return;
            if (enrich_trainer_item_from_remote(copy) && g.hwnd) {
                PostMessageW(g.hwnd, WM_APP_ITEM_ENRICHED, 0, reinterpret_cast<LPARAM>(new EnrichResultMsg{ gen, std::move(copy) }));
            }
        });
    }
    if (queued > 0) {
        post_log("[자동 보완] README/카탈로그에 누락된 " + std::to_string(queued) + "개 항목의 게임명·치트 수를 자동 추출 중...");
    }
}

void quick_download_single(const std::string& fname, const std::string& remote_path = "") {
    if (g.is_busy) return;
    std::string save_dir = trim_copy(get_window_text_utf8(g.edit_save_dir));
    if (save_dir.empty()) save_dir = g.base_dir + "\\downloads";
    std::error_code ec;
    fs::create_directories(utf8_to_wide(save_dir), ec);
    save_config();

    set_busy(true);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, 1);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);

    std::string rpath = get_remote_path_for_item(fname, remote_path);
    std::thread([fname, rpath, save_dir]() {
        try {
            std::string url = raw_base_url() + "/" + url_encode_path(rpath);
            auto data = fetch_url_bytes(url, 20);
            std::string out_path = save_dir + "\\" + fname;
            std::ofstream ofs(utf8_to_wide(out_path).c_str(), std::ios::binary);
            if (!ofs) throw std::runtime_error("파일 쓰기 실패: " + out_path);
            ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
            ofs.close();

            post_log("[바로 다운로드] " + fname + " -> " + out_path + " (" + std::to_string(data.size()) + " bytes)");
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 1);
            post_msgbox(MB_ICONINFORMATION, "다운로드 완료", fname + "\n저장 위치: " + out_path);
        } catch (const std::exception& e) {
            post_log("[다운로드 실패] " + fname + ": " + e.what());
            post_msgbox(MB_ICONERROR, "다운로드 실패", e.what());
        }
        set_busy(false);
    }).detach();
}

void download_selected_to_pc() {
    if (g.is_busy) return;
    if (g.selected_files.empty()) {
        MessageBoxW(g.hwnd, L"다운로드할 트레이너를 먼저 체크하거나, 파일명 링크를 직접 클릭해 주세요.", L"선택 없음", MB_ICONWARNING);
        return;
    }
    std::string save_dir = trim_copy(get_window_text_utf8(g.edit_save_dir));
    if (save_dir.empty()) {
        MessageBoxW(g.hwnd, L"저장 폴더를 지정해 주세요.", L"경로 필요", MB_ICONWARNING);
        return;
    }
    save_config();
    std::error_code ec;
    fs::create_directories(utf8_to_wide(save_dir), ec);

    std::vector<std::pair<std::string, std::string>> targets;
    for (const auto& fn : g.selected_files) {
        std::string rpath;
        for (const auto& it : g.catalog) {
            if (it.filename == fn) { rpath = it.remote_path; break; }
        }
        targets.emplace_back(fn, rpath);
    }

    set_busy(true);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, static_cast<LPARAM>(targets.size()));
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);

    std::thread([targets, save_dir]() {
        int ok = 0, fail = 0;
        for (size_t i = 0; i < targets.size(); ++i) {
            const auto& [fn, rp] = targets[i];
            std::string url = raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(fn, rp));
            try {
                auto data = fetch_url_bytes(url, 20);
                std::string out_path = save_dir + "\\" + fn;
                std::ofstream ofs(utf8_to_wide(out_path).c_str(), std::ios::binary);
                if (!ofs) throw std::runtime_error("파일 생성 실패");
                ofs.write(reinterpret_cast<const char*>(data.data()), static_cast<std::streamsize>(data.size()));
                ++ok;
                post_log("[PC 저장] " + fn + " (" + std::to_string(data.size()) + " bytes)");
            } catch (const std::exception& e) {
                ++fail;
                post_log("[실패] " + fn + ": " + e.what());
            }
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, static_cast<LPARAM>(i + 1));
        }
        std::string msg = "PC 저장 완료: 성공 " + std::to_string(ok) + "개, 실패 " + std::to_string(fail) + "개\n저장 위치: " + save_dir;
        post_log("=== PC 저장 완료: 성공 " + std::to_string(ok) + "개, 실패 " + std::to_string(fail) + "개 ===");
        post_msgbox(MB_ICONINFORMATION, "다운로드 완료", msg);
        set_busy(false);
    }).detach();
}

void test_ftp() {
    std::string ip = trim_copy(get_window_text_utf8(g.edit_ftp_ip));
    std::string port_s = trim_copy(get_window_text_utf8(g.edit_ftp_port));
    int port = 0;
    try { port = std::stoi(port_s); } catch (...) { port = 0; }
    if (port <= 0 || port > 65535) {
        MessageBoxW(g.hwnd, L"FTP 포트는 숫자로 입력해 주세요. (예: 2121)", L"포트 오류", MB_ICONERROR);
        return;
    }
    save_config();
    std::thread([ip, port]() {
        std::string welcome, err;
        if (ftp_test_connection(ip, port, welcome, err)) {
            post_log("[FTP 연결 성공] " + ip + ":" + std::to_string(port) + " - " + welcome);
            post_msgbox(MB_ICONINFORMATION, "FTP 연결 성공", ip + ":" + std::to_string(port) + " 연결되었습니다.");
        } else {
            post_log("[FTP 연결 실패] " + err);
            post_msgbox(MB_ICONERROR, "FTP 연결 실패", err);
        }
    }).detach();
}

void send_via_ftp() {
    if (g.is_busy) return;
    if (g.selected_files.empty()) {
        MessageBoxW(g.hwnd, L"전송할 트레이너를 먼저 체크해 주세요.", L"선택 없음", MB_ICONWARNING);
        return;
    }
    std::string ip = trim_copy(get_window_text_utf8(g.edit_ftp_ip));
    std::string remote_dir = trim_copy(get_window_text_utf8(g.edit_ftp_path));
    if (remote_dir.empty()) remote_dir = "/data/etaHEN/cheats/mc4/";
    int port = 0;
    try { port = std::stoi(trim_copy(get_window_text_utf8(g.edit_ftp_port))); } catch (...) { port = 0; }
    if (port <= 0 || port > 65535) {
        MessageBoxW(g.hwnd, L"FTP 포트는 숫자로 입력해 주세요.", L"포트 오류", MB_ICONERROR);
        return;
    }
    save_config();

    std::vector<std::pair<std::string, std::string>> targets;
    for (const auto& fn : g.selected_files) {
        std::string rpath;
        for (const auto& it : g.catalog) {
            if (it.filename == fn) { rpath = it.remote_path; break; }
        }
        targets.emplace_back(fn, rpath);
    }

    set_busy(true);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, static_cast<LPARAM>(targets.size()));
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);

    std::thread([ip, port, remote_dir, targets]() {
        post_log("[FTP] " + ip + ":" + std::to_string(port) + " 접속 및 파일 준비 중...");
        std::vector<FtpUploadItem> items;
        int dl_fail = 0;
        for (const auto& [fn, rp] : targets) {
            try {
                std::string url = raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(fn, rp));
                FtpUploadItem it;
                it.filename = fn;
                it.data = fetch_url_bytes(url, 20);
                items.push_back(std::move(it));
            } catch (const std::exception& e) {
                ++dl_fail;
                post_log("[FTP 준비 실패] " + fn + ": " + e.what());
            }
        }
        int ok = 0, fail = dl_fail;
        std::string fatal_err;
        if (!items.empty()) {
            bool connected = ftp_upload_batch(ip, port, remote_dir, items, [&](size_t idx, size_t, const std::string& fn, bool item_ok, const std::string& msg) {
                if (item_ok) {
                    ++ok;
                    post_log("[FTP 전송] " + remote_dir + "/" + fn + " 완료");
                } else {
                    ++fail;
                    post_log("[FTP 실패] " + fn + ": " + msg);
                }
                PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, static_cast<LPARAM>(idx));
            }, fatal_err);
            if (!connected) {
                post_log("[FTP 오류] " + fatal_err);
                post_msgbox(MB_ICONERROR, "FTP 오류", fatal_err);
                set_busy(false);
                return;
            }
        }
        std::string summary = "PS5 FTP 전송 완료: 성공 " + std::to_string(ok) + "개, 실패 " + std::to_string(fail) + "개";
        post_log("=== " + summary + " ===");
        post_msgbox(MB_ICONINFORMATION, "FTP 전송 완료", summary);
        set_busy(false);
    }).detach();
}

void save_embedded_payload() {
    if (g.is_busy) return;
    std::string save_dir = trim_copy(get_window_text_utf8(g.edit_save_dir));
    if (save_dir.empty()) save_dir = g.base_dir + "\\downloads";
    std::error_code ec;
    fs::create_directories(utf8_to_wide(save_dir), ec);
    save_config();

    std::string out_path = save_dir + "\\" + PAYLOAD_FILENAME;

    // 1) EXE 내부 리소스(RCDATA) 확인
    HRSRC hr = FindResourceW(g.hInst, MAKEINTRESOURCEW(IDR_PAYLOAD_ELF), RT_RCDATA);
    if (hr) {
        HGLOBAL hg = LoadResource(g.hInst, hr);
        DWORD sz = SizeofResource(g.hInst, hr);
        void* ptr = hg ? LockResource(hg) : nullptr;
        if (ptr && sz > 0) {
            std::ofstream ofs(utf8_to_wide(out_path).c_str(), std::ios::binary);
            if (ofs) {
                ofs.write(reinterpret_cast<const char*>(ptr), sz);
                ofs.close();
                SendMessageW(g.progress, PBM_SETRANGE32, 0, 100);
                SendMessageW(g.progress, PBM_SETPOS, 100, 0);
                post_log(std::string("[페이로드 저장 완료] ") + PAYLOAD_FILENAME + " -> " + out_path + " (" + std::to_string(sz) + " bytes)");
                post_msgbox(MB_ICONINFORMATION, "페이로드 저장 완료",
                    std::string("꿀딴지(GDJ) PS5_Trainer 페이로드가 저장되었습니다.\n\n파일: ") + PAYLOAD_FILENAME + " (" + std::to_string(sz) + " bytes)\n저장 위치: " + out_path);
                return;
            }
        }
    }

    // 2) 실행 폴더 / 상위 폴더의 GDJ_PS5_Trainer_V3.1.elf 확인
    for (const std::string& cand : { g.base_dir + "\\" + PAYLOAD_FILENAME, g.base_dir + "\\..\\" + PAYLOAD_FILENAME }) {
        if (fs::is_regular_file(utf8_to_wide(cand), ec)) {
            fs::copy_file(utf8_to_wide(cand), utf8_to_wide(out_path), fs::copy_options::overwrite_existing, ec);
            if (!ec) {
                auto sz = fs::file_size(utf8_to_wide(out_path), ec);
                SendMessageW(g.progress, PBM_SETRANGE32, 0, 100);
                SendMessageW(g.progress, PBM_SETPOS, 100, 0);
                post_log(std::string("[페이로드 저장 완료] ") + PAYLOAD_FILENAME + " -> " + out_path);
                post_msgbox(MB_ICONINFORMATION, "페이로드 저장 완료",
                    std::string("꿀딴지(GDJ) PS5_Trainer 페이로드가 저장되었습니다.\n\n파일: ") + PAYLOAD_FILENAME + " (" + std::to_string(sz) + " bytes)\n저장 위치: " + out_path);
                return;
            }
        }
    }

    // 3) GitHub Releases 직접 다운로드 폴백
    set_busy(true);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, 100);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);
    post_log(std::string("[페이로드] GitHub Releases에서 ") + PAYLOAD_FILENAME + " 다운로드 중...");

    std::thread([out_path]() {
        std::string url = resolve_remote_payload_url();
        std::string err;
        bool ok = http_download_file(url, out_path, "GDJ-PS5-Trainer-Downloader/2.0", [](uint64_t done, uint64_t total) {
            if (total > 0) {
                int pct = static_cast<int>(std::min<uint64_t>(100, (done * 100) / total));
                PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, pct);
            }
        }, err);
        if (ok) {
            std::error_code ec2;
            auto sz = fs::file_size(utf8_to_wide(out_path), ec2);
            PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 100);
            post_log(std::string("[페이로드 다운로드 완료] ") + PAYLOAD_FILENAME + " -> " + out_path);
            post_msgbox(MB_ICONINFORMATION, "페이로드 다운로드 완료",
                std::string("꿀딴지(GDJ) PS5_Trainer 페이로드가 다운로드되었습니다.\n\n파일: ") + PAYLOAD_FILENAME + " (" + std::to_string(sz) + " bytes)\n저장 위치: " + out_path);
        } else {
            post_log("[페이로드 다운로드 실패] " + err);
            post_msgbox(MB_ICONERROR, "페이로드 다운로드 실패", err);
        }
        set_busy(false);
    }).detach();
}

// === 치트 목록 팝업 윈도우 ===
struct CheatPopupState {
    TrainerCatalogItem item;
    HWND hwnd = nullptr;
    HWND lbl_sub = nullptr;
    HWND edit_list = nullptr;
    HWND btn_dl = nullptr;
    HWND btn_close = nullptr;
};

LRESULT CALLBACK CheatPopupProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* st = reinterpret_cast<CheatPopupState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = reinterpret_cast<CheatPopupState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            st->hwnd = hwnd;
            enable_dark_titlebar(hwnd);

            std::string disp = (!st->item.game_ko.empty() && st->item.game_ko != "-") ? st->item.game_ko : st->item.game_en;
            HWND lbl_t = CreateWindowW(L"STATIC", utf8_to_wide(disp).c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, 16, 12, 600, 28, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(lbl_t, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_title), TRUE);

            std::string sub = st->item.title_id + " · v" + st->item.version + " · " + st->item.filename;
            st->lbl_sub = CreateWindowW(L"STATIC", utf8_to_wide(sub).c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, 16, 44, 600, 22, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(st->lbl_sub, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_mono), TRUE);

            st->edit_list = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
                WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
                16, 76, 600, 410, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(st->edit_list, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);

            st->btn_dl = CreateWindowW(L"BUTTON", L"⬇ 이 파일 바로 다운로드", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 16, 498, 220, 36, hwnd, reinterpret_cast<HMENU>(1), g.hInst, nullptr);
            st->btn_close = CreateWindowW(L"BUTTON", L"닫기", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 516, 498, 100, 36, hwnd, reinterpret_cast<HMENU>(2), g.hInst, nullptr);

            auto it_cache = g.cheat_titles_cache.find(st->item.filename);
            if (it_cache != g.cheat_titles_cache.end() && !it_cache->second.empty()) {
                const auto& titles = it_cache->second;
                set_window_text_utf8(st->lbl_sub, st->item.title_id + " · v" + st->item.version + " · 총 " + std::to_string(titles.size()) + "개 치트");
                std::ostringstream oss;
                for (size_t i = 0; i < titles.size(); ++i) {
                    char num[16];
                    std::snprintf(num, sizeof(num), "%02zu. ", i + 1);
                    oss << num << titles[i] << "\r\n";
                }
                set_window_text_utf8(st->edit_list, oss.str());
            } else {
                set_window_text_utf8(st->edit_list, "GitHub에서 트레이너 파일을 불러와 치트 제목을 추출하는 중...");
                TrainerCatalogItem item_copy = st->item;
                HWND popup_h = hwnd;
                std::thread([item_copy, popup_h]() {
                    std::vector<std::string> titles;
                    try {
                        std::string url = raw_base_url() + "/" + url_encode_path(get_remote_path_for_item(item_copy.filename, item_copy.remote_path));
                        auto raw = fetch_url_bytes(url, 15);
                        auto parsed = parse_trainer_bytes(raw, item_copy.filename);
                        titles = std::move(parsed.cheat_titles);
                    } catch (const std::exception& e) {
                        titles.push_back(std::string("불러오기 오류: ") + e.what());
                    }
                    auto* cmsg = new CheatTitlesMsg{ popup_h, item_copy.filename, std::move(titles) };
                    if (g.hwnd) PostMessageW(g.hwnd, WM_APP_CHEAT_TITLES, 0, reinterpret_cast<LPARAM>(cmsg));
                    else delete cmsg;
                }).detach();
            }
            return 0;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            SetBkColor(hdc, COL_BG_HEADER);
            SetTextColor(hdc, (ctrl == st->lbl_sub) ? COL_TEXT_MUTED : COL_LINK_BLUE);
            return reinterpret_cast<LRESULT>(g.br_header);
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkColor(hdc, COL_LOG_BG);
            SetTextColor(hdc, COL_TEXT_PRIMARY);
            return reinterpret_cast<LRESULT>(g.br_log);
        }
        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g.br_main);
            RECT hdr = { 0, 0, rc.right, 68 };
            FillRect(hdc, &hdr, g.br_header);
            return 1;
        }
        case WM_DRAWITEM: {
            auto* dis = reinterpret_cast<DRAWITEMSTRUCT*>(lp);
            if (dis->CtlID == 1) {
                draw_dark_button(dis, { COL_ACCENT_BLUE, COL_ACCENT_HOV, COL_BORDER, RGB(255,255,255), COL_ACCENT_BLUE, g.f_ui_bold });
                return TRUE;
            }
            if (dis->CtlID == 2) {
                draw_dark_button(dis, { COL_SEC_BTN, COL_BORDER, COL_BORDER, COL_TEXT_PRIMARY, COL_BORDER, g.f_ui });
                return TRUE;
            }
            break;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            if (id == 1 && st) {
                quick_download_single(st->item.filename, st->item.remote_path);
            } else if (id == 2) {
                DestroyWindow(hwnd);
            }
            return 0;
        }
        case WM_APP_CHEAT_TITLES: {
            auto* cmsg = reinterpret_cast<CheatTitlesMsg*>(lp);
            if (st && cmsg) {
                if (cmsg->titles.empty()) {
                    set_window_text_utf8(st->edit_list, "치트 제목을 불러오지 못했습니다.");
                } else {
                    set_window_text_utf8(st->lbl_sub, st->item.title_id + " · v" + st->item.version + " · 총 " + std::to_string(cmsg->titles.size()) + "개 치트");
                    std::ostringstream oss;
                    for (size_t i = 0; i < cmsg->titles.size(); ++i) {
                        char num[16];
                        std::snprintf(num, sizeof(num), "%02zu. ", i + 1);
                        oss << num << cmsg->titles[i] << "\r\n";
                    }
                    set_window_text_utf8(st->edit_list, oss.str());
                }
            }
            delete cmsg;
            return 0;
        }
        case WM_SIZE: {
            if (st) {
                int w = LOWORD(lp), h = HIWORD(lp);
                MoveWindow(st->edit_list, 16, 76, std::max(200, w - 32), std::max(100, h - 140), TRUE);
                MoveWindow(st->btn_dl, 16, h - 48, 220, 36, TRUE);
                MoveWindow(st->btn_close, w - 116, h - 48, 100, 36, TRUE);
            }
            return 0;
        }
        case WM_NCDESTROY:
            delete st;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            break;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void show_cheat_titles_popup(const TrainerCatalogItem& item) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = CheatPopupProc;
        wc.hInstance = g.hInst;
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"GDJCheatPopupWnd";
        RegisterClassExW(&wc);
        reg = true;
    }
    std::string disp = (!item.game_ko.empty() && item.game_ko != "-") ? item.game_ko : item.game_en;
    std::wstring title = utf8_to_wide("치트 목록 — " + disp);
    auto* st = new CheatPopupState{ item };
    HWND pop = CreateWindowExW(0, L"GDJCheatPopupWnd", title.c_str(),
        WS_OVERLAPPEDWINDOW | WS_VISIBLE,
        CW_USEDEFAULT, CW_USEDEFAULT, 650, 590, g.hwnd, nullptr, g.hInst, st);
    if (!pop) delete st;
}

void check_for_updates(bool silent) {
    if (!silent) {
        post_log(std::string("[업데이트] GitHub에서 최신 버전 확인 중... (현재 v") + CPP_APP_VERSION + ")");
    }
    std::thread([silent]() {
        UpdateReleaseInfo info;
        if (!fetch_latest_win_downloader_update(info)) {
            if (!silent) {
                post_log("[업데이트] GitHub에 등록된 다운로더 릴리즈가 아직 없습니다.");
                post_msgbox(MB_ICONINFORMATION, "업데이트 확인",
                    std::string("현재 버전: v") + CPP_APP_VERSION + "\n아직 GitHub에 등록된 새 업데이트가 없습니다.");
            }
            return;
        }
        auto cur_t = parse_version_tuple(CPP_APP_VERSION);
        if (compare_version_tuples(info.ver_tuple, cur_t) > 0) {
            post_log("[업데이트 발견] 새 버전 v" + info.version + " (현재 v" + CPP_APP_VERSION + ")");
            auto* p = new UpdateReleaseInfo(std::move(info));
            if (g.hwnd) PostMessageW(g.hwnd, WM_APP_UPDATE_INFO, 0, reinterpret_cast<LPARAM>(p));
            else delete p;
        } else if (!silent) {
            post_log("[업데이트] 최신 버전입니다. (현재 v" + std::string(CPP_APP_VERSION) + " / GitHub v" + info.version + ")");
            post_msgbox(MB_ICONINFORMATION, "최신 버전", std::string("현재 최신 버전(v") + CPP_APP_VERSION + ")을 사용 중입니다.");
        }
    }).detach();
}

void apply_update(const UpdateReleaseInfo& info) {
    std::string notes = info.notes;
    if (notes.size() > 280) notes = notes.substr(0, 280) + "...";
    std::string msg = "새 버전(v" + info.version + ")이 GitHub에 업데이트되었습니다!\n(현재 버전: v" + CPP_APP_VERSION + ")\n";
    if (!notes.empty()) msg += "\n[변경 사항]\n" + notes + "\n";
    msg += "\n지금 자동으로 다운로드하여 업데이트하고 재시작할까요?";

    if (MessageBoxW(g.hwnd, utf8_to_wide(msg).c_str(), L"새 버전 업데이트 안내", MB_YESNO | MB_ICONQUESTION) != IDYES) {
        return;
    }
    if (info.download_url.empty()) {
        if (!info.release_url.empty()) {
            ShellExecuteW(nullptr, L"open", utf8_to_wide(info.release_url).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else {
            MessageBoxW(g.hwnd, L"릴리즈에 첨부된 EXE 파일을 찾지 못했습니다.", L"다운로드 링크 없음", MB_ICONWARNING);
        }
        return;
    }

    set_busy(true);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_RANGE, 0, 100);
    PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 0);
    post_log("[업데이트] v" + info.version + " 다운로드 시작...");

    std::string dl_url = info.download_url;
    std::string target_exe = get_exe_path_utf8();
    std::string new_file = target_exe + ".new";

    std::thread([dl_url, target_exe, new_file]() {
        std::string err;
        bool ok = http_download_file(dl_url, new_file, "GDJ-PS5-Trainer-Downloader/2.0", [](uint64_t done, uint64_t total) {
            if (total > 0) {
                int pct = static_cast<int>(std::min<uint64_t>(100, (done * 100) / total));
                PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, pct);
            }
        }, err);
        if (!ok) {
            post_log("[업데이트 실패] " + err);
            post_msgbox(MB_ICONERROR, "업데이트 실패", err);
            set_busy(false);
            return;
        }
        PostMessageW(g.hwnd, WM_APP_PROGRESS_POS, 0, 100);
        post_log("[업데이트] 다운로드 완료 — 재시작 적용 중...");

        wchar_t tmp_dir[MAX_PATH]{};
        GetTempPathW(MAX_PATH, tmp_dir);
        std::wstring bat_path = std::wstring(tmp_dir) + L"gdj_downloader_self_update.bat";
        std::string bat = "@echo off\r\nping 127.0.0.1 -n 3 >nul\r\nmove /y \"" + new_file + "\" \"" + target_exe + "\" >nul\r\nstart \"\" \"" + target_exe + "\"\r\ndel \"%~f0\"\r\n";
        std::ofstream bf(bat_path.c_str(), std::ios::binary);
        if (bf) {
            bf.write(bat.data(), static_cast<std::streamsize>(bat.size()));
            bf.close();
            SHELLEXECUTEINFOW sei{};
            sei.cbSize = sizeof(sei);
            sei.lpVerb = L"open";
            sei.lpFile = bat_path.c_str();
            sei.nShow = SW_HIDE;
            ShellExecuteExW(&sei);
            PostMessageW(g.hwnd, WM_CLOSE, 0, 0);
        }
        set_busy(false);
    }).detach();
}

// === 고성능 더블버퍼링 커스텀 가상 그리드 ===
int hit_test_col(int x) {
    int cur = 0;
    for (int i = 0; i < 8; ++i) {
        if (x >= cur && x < cur + g.col_widths[i]) return i;
        cur += g.col_widths[i];
    }
    return -1;
}

LRESULT CALLBACK GridWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = rc.right - rc.left;
            int h = rc.bottom - rc.top;

            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ old_bmp = SelectObject(mem, bmp);

            FillRect(mem, &rc, g.br_main);

            // 1. 헤더 그리기 (PS5 Obsidian 모던 스타일)
            const wchar_t* col_titles[8] = {
                L"선택", L"아이콘", L"Game (EN)", L"게임 (한글)", L"Title ID", L"Version", L"Cheats (클릭)", L"File (클릭 다운로드)"
            };
            RECT hdr_rc = { 0, 0, w, HDR_HEIGHT };
            HBRUSH hbr_hdr = CreateSolidBrush(COL_BG_ROW_ALT);
            FillRect(mem, &hdr_rc, hbr_hdr);
            DeleteObject(hbr_hdr);
            HPEN pen_border = CreatePen(PS_SOLID, 1, COL_BORDER);
            HGDIOBJ old_pen = SelectObject(mem, pen_border);
            HGDIOBJ old_br = SelectObject(mem, GetStockObject(NULL_BRUSH));
            SetBkMode(mem, TRANSPARENT);
            SetTextColor(mem, COL_TEXT_MUTED);
            SelectObject(mem, g.f_ui_bold);

            int cx = 0;
            for (int c = 0; c < 8; ++c) {
                RECT cell = { cx, 0, cx + g.col_widths[c], HDR_HEIGHT };
                DrawTextW(mem, col_titles[c], -1, &cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                cx += g.col_widths[c];
            }
            MoveToEx(mem, 0, HDR_HEIGHT - 1, nullptr);
            LineTo(mem, w, HDR_HEIGHT - 1);

            // 2. 가시 행만 고속 렌더링 (라운드 배지·체크박스·아이콘)
            HRGN clip = CreateRectRgn(0, HDR_HEIGHT, w, h);
            SelectClipRgn(mem, clip);

            int first_row = std::max(0, g.scroll_y / ROW_HEIGHT);
            int last_row = std::min(static_cast<int>(g.filtered_indices.size()), (g.scroll_y + h - HDR_HEIGHT) / ROW_HEIGHT + 2);

            for (int r = first_row; r < last_row; ++r) {
                const auto& item = g.catalog[g.filtered_indices[r]];
                int ry = HDR_HEIGHT + r * ROW_HEIGHT - g.scroll_y;
                COLORREF row_bg = item.is_new ? COL_BG_ROW_NEW : ((r % 2 == 0) ? COL_BG_ROW : COL_BG_ROW_ALT);
                HBRUSH br_row = CreateSolidBrush(row_bg);
                RECT row_rc = { 0, ry, w, ry + ROW_HEIGHT };
                FillRect(mem, &row_rc, br_row);
                MoveToEx(mem, 0, ry + ROW_HEIGHT - 1, nullptr);
                LineTo(mem, w, ry + ROW_HEIGHT - 1);

                Gdiplus::Graphics gp(mem);
                gp.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);

                int x = 0;
                for (int c = 0; c < 8; ++c) {
                    RECT cell = { x, ry, x + g.col_widths[c], ry + ROW_HEIGHT };

                    if (c == 0) {
                        bool checked = g.selected_files.count(item.filename) > 0;
                        int bx = cell.left + (g.col_widths[0] - 18) / 2;
                        int by = cell.top + (ROW_HEIGHT - 18) / 2;
                        fill_round_rect(gp, static_cast<float>(bx), static_cast<float>(by), 18.0f, 18.0f, 5.0f,
                            checked ? to_gp_color(COL_ACCENT_BLUE) : to_gp_color(COL_BG_MAIN),
                            checked ? to_gp_color(COL_ACCENT_HOV) : to_gp_color(COL_BORDER), 1.2f);
                        if (checked) {
                            Gdiplus::Pen wpen(Gdiplus::Color(255, 255, 255, 255), 2.0f);
                            gp.DrawLine(&wpen, bx + 4, by + 9, bx + 8, by + 13);
                            gp.DrawLine(&wpen, bx + 8, by + 13, bx + 14, by + 5);
                        }
                    } else if (c == 1) {
                        std::string ck = to_upper_copy(!item.title_id.empty() ? item.title_id : item.filename);
                        auto it_ic = g.icon_cache.find(ck);
                        int ix = cell.left + (g.col_widths[1] - 48) / 2;
                        int iy = cell.top + (ROW_HEIGHT - 48) / 2;
                        if (it_ic != g.icon_cache.end() && it_ic->second != nullptr) {
                            HDC ic_dc = CreateCompatibleDC(mem);
                            HGDIOBJ oic = SelectObject(ic_dc, it_ic->second);
                            BitBlt(mem, ix, iy, 48, 48, ic_dc, 0, 0, SRCCOPY);
                            SelectObject(ic_dc, oic);
                            DeleteDC(ic_dc);
                        } else {
                            request_icon_async(item);
                            bool is_ps5 = (item.title_id.rfind("PPSA", 0) == 0);
                            fill_round_rect(gp, static_cast<float>(ix), static_cast<float>(iy), 48.0f, 48.0f, 10.0f,
                                is_ps5 ? Gdiplus::Color(255, 37, 99, 235) : Gdiplus::Color(255, 5, 150, 105));
                            SelectObject(mem, g.f_small_bold);
                            SetTextColor(mem, RGB(255, 255, 255));
                            RECT brc = { ix, iy, ix + 48, iy + 48 };
                            DrawTextW(mem, is_ps5 ? L"PS5" : L"PS4", -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                        }
                    } else if (c == 2) {
                        int tx = cell.left + 10;
                        int ty = cell.top + 7;
                        if (item.is_new) {
                            fill_round_rect(gp, static_cast<float>(tx), static_cast<float>(ty), 42.0f, 18.0f, 6.0f, to_gp_color(COL_NEW_BG));
                            RECT nb = { tx, ty, tx + 42, ty + 18 };
                            SelectObject(mem, g.f_small_bold);
                            SetTextColor(mem, RGB(255, 255, 255));
                            DrawTextW(mem, L"NEW", -1, &nb, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                            ty += 22;
                        }
                        RECT trc = { tx, ty, cell.right - 10, cell.bottom - 4 };
                        SelectObject(mem, g.f_ui);
                        SetTextColor(mem, COL_TEXT_PRIMARY);
                        DrawTextW(mem, utf8_to_wide(item.game_en).c_str(), -1, &trc, DT_LEFT | DT_WORDBREAK | DT_END_ELLIPSIS);
                    } else if (c == 3) {
                        RECT trc = { cell.left + 10, cell.top + 6, cell.right - 10, cell.bottom - 6 };
                        SelectObject(mem, g.f_ui);
                        SetTextColor(mem, COL_TEXT_PRIMARY);
                        DrawTextW(mem, utf8_to_wide(item.game_ko).c_str(), -1, &trc, DT_LEFT | DT_VCENTER | DT_WORDBREAK | DT_END_ELLIPSIS);
                    } else if (c == 4) {
                        SelectObject(mem, g.f_mono);
                        SetTextColor(mem, COL_TEXT_PRIMARY);
                        DrawTextW(mem, utf8_to_wide(item.title_id).c_str(), -1, &cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    } else if (c == 5) {
                        SelectObject(mem, g.f_mono);
                        SetTextColor(mem, COL_TEXT_MUTED);
                        DrawTextW(mem, utf8_to_wide(item.version).c_str(), -1, &cell, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    } else if (c == 6) {
                        std::string ch_txt = trim_copy(item.cheats);
                        bool is_num = !ch_txt.empty() && std::all_of(ch_txt.begin(), ch_txt.end(), [](unsigned char ch) { return std::isdigit(ch); });
                        std::wstring label = utf8_to_wide(is_num ? (ch_txt + "개") : "보기");
                        RECT brc = { cell.left + 16, cell.top + 20, cell.right - 16, cell.bottom - 20 };
                        fill_round_rect(gp, static_cast<float>(brc.left), static_cast<float>(brc.top),
                            static_cast<float>(brc.right - brc.left), static_cast<float>(brc.bottom - brc.top), 14.0f,
                            to_gp_color(COL_CHEAT_BG), to_gp_color(COL_ACCENT_BLUE), 1.0f);
                        SelectObject(mem, g.f_ui_bold);
                        SetTextColor(mem, COL_CHEAT_FG);
                        DrawTextW(mem, label.c_str(), -1, &brc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
                    } else if (c == 7) {
                        RECT lrc = { cell.left + 8, cell.top, cell.right - 8, cell.bottom };
                        SelectObject(mem, g.f_mono_ul);
                        SetTextColor(mem, COL_LINK_BLUE);
                        DrawTextW(mem, utf8_to_wide(item.filename).c_str(), -1, &lrc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS);
                    }
                    x += g.col_widths[c];
                }
                DeleteObject(br_row);
            }

            SelectClipRgn(mem, nullptr);
            DeleteObject(clip);
            SelectObject(mem, old_br);
            SelectObject(mem, old_pen);
            DeleteObject(pen_border);

            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_bmp);
            DeleteObject(bmp);
            DeleteDC(mem);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            g.scroll_y -= (delta / 120) * (ROW_HEIGHT / 2);
            update_grid_scrollbar();
            return 0;
        }
        case WM_VSCROLL: {
            SCROLLINFO si{ sizeof(si), SIF_ALL };
            GetScrollInfo(hwnd, SB_VERT, &si);
            int pos = si.nPos;
            switch (LOWORD(wp)) {
                case SB_LINEUP:        pos -= ROW_HEIGHT / 2; break;
                case SB_LINEDOWN:      pos += ROW_HEIGHT / 2; break;
                case SB_PAGEUP:        pos -= static_cast<int>(si.nPage); break;
                case SB_PAGEDOWN:      pos += static_cast<int>(si.nPage); break;
                case SB_THUMBTRACK:    pos = si.nTrackPos; break;
                case SB_THUMBPOSITION: pos = si.nTrackPos; break;
            }
            g.scroll_y = pos;
            update_grid_scrollbar();
            return 0;
        }
        case WM_SETCURSOR: {
            POINT pt{};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (pt.y > HDR_HEIGHT) {
                int col = hit_test_col(pt.x);
                if (col == 0 || col == 2 || col == 3 || col == 6 || col == 7) {
                    SetCursor(LoadCursorW(nullptr, IDC_HAND));
                    return TRUE;
                }
            }
            SetCursor(LoadCursorW(nullptr, IDC_ARROW));
            return TRUE;
        }
        case WM_LBUTTONDOWN: {
            SetFocus(hwnd);
            int x = static_cast<short>(LOWORD(lp));
            int y = static_cast<short>(HIWORD(lp));
            if (y <= HDR_HEIGHT) return 0;
            int row = (y - HDR_HEIGHT + g.scroll_y) / ROW_HEIGHT;
            if (row < 0 || row >= static_cast<int>(g.filtered_indices.size())) return 0;
            int col = hit_test_col(x);
            const auto& item = g.catalog[g.filtered_indices[row]];
            if (col == 0) {
                if (g.selected_files.count(item.filename)) g.selected_files.erase(item.filename);
                else g.selected_files.insert(item.filename);
                update_sel_count_label();
                InvalidateRect(hwnd, nullptr, FALSE);
            } else if (col == 2 || col == 3 || col == 6) {
                show_cheat_titles_popup(item);
            } else if (col == 7) {
                quick_download_single(item.filename, item.remote_path);
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void switch_bottom_tab(int idx) {
    bool show_pc = (idx == 0);
    int s_pc = show_pc ? SW_SHOW : SW_HIDE;
    int s_ftp = show_pc ? SW_HIDE : SW_SHOW;
    for (HWND h : { g.lbl_save_dir, g.edit_save_dir, g.btn_browse, g.btn_open_dir, g.btn_dl_pc }) ShowWindow(h, s_pc);
    for (HWND h : { g.lbl_ftp_ip, g.edit_ftp_ip, g.lbl_ftp_port, g.edit_ftp_port, g.lbl_ftp_path, g.edit_ftp_path, g.btn_ftp_test, g.btn_ftp_send }) ShowWindow(h, s_ftp);
}

void layout_controls(int w, int h) {
    if (w < 400 || h < 300) return;
    // 상단 헤더
    MoveWindow(g.lbl_title, 60, 12, 355, 32, TRUE);
    MoveWindow(g.lbl_stats, 420, 18, std::max(120, w - 840), 22, TRUE);
    MoveWindow(g.btn_repo, w - 146, 12, 130, 32, TRUE);
    MoveWindow(g.btn_update, w - 282, 12, 130, 32, TRUE);
    MoveWindow(g.btn_refresh, w - 418, 12, 130, 32, TRUE);

    // 검색 카드
    int sy = 52;
    MoveWindow(g.lbl_search, 26, sy + 11, 95, 22, TRUE);
    MoveWindow(g.edit_search, 124, sy + 7, 290, 30, TRUE);
    MoveWindow(g.chk_only_new, 428, sy + 10, 105, 24, TRUE);
    MoveWindow(g.btn_sel_all, 542, sy + 7, 150, 30, TRUE);
    MoveWindow(g.btn_desel_all, 700, sy + 7, 92, 30, TRUE);
    MoveWindow(g.lbl_sel_count, w - 150, sy + 11, 125, 22, TRUE);

    // 하단 영역 역산
    int banner_h = 46;
    int banner_y = h - banner_h - 10;
    int log_h = 74;
    int log_y = banner_y - log_h - 8;
    int prog_h = 14;
    int prog_y = log_y - prog_h - 6;
    int tab_h = 84;
    int tab_y = prog_y - tab_h - 8;

    int grid_y = 104;
    int grid_h = std::max(140, tab_y - grid_y - 8);
    int grid_w = std::max(300, w - 32);

    // 화면 폭에 맞춰 마지막 File 컬럼 가변 확장
    int fixed_w = 0;
    for (int i = 0; i < 7; ++i) {
        g.col_widths[i] = BASE_COL_WIDTHS[i];
        fixed_w += g.col_widths[i];
    }
    int avail_last = grid_w - GetSystemMetrics(SM_CXVSCROLL) - fixed_w - 2;
    g.col_widths[7] = std::max(240, avail_last);

    MoveWindow(g.grid_hwnd, 16, grid_y, grid_w, grid_h, TRUE);
    update_grid_scrollbar();

    // 탭 컨트롤 및 내부 컨트롤
    MoveWindow(g.tab_ctrl, 16, tab_y, grid_w, tab_h, TRUE);
    int ty_in = tab_y + 38;
    MoveWindow(g.lbl_save_dir, 28, ty_in + 6, 75, 22, TRUE);
    int btn_dl_w = 248;
    int dir_w = std::max(160, w - 28 - 75 - 16 - 84 - 84 - btn_dl_w - 40);
    MoveWindow(g.edit_save_dir, 108, ty_in + 2, dir_w, 30, TRUE);
    MoveWindow(g.btn_browse, 114 + dir_w, ty_in + 2, 82, 30, TRUE);
    MoveWindow(g.btn_open_dir, 202 + dir_w, ty_in + 2, 82, 30, TRUE);
    MoveWindow(g.btn_dl_pc, w - 28 - btn_dl_w, ty_in, btn_dl_w, 34, TRUE);

    MoveWindow(g.lbl_ftp_ip, 28, ty_in + 6, 56, 22, TRUE);
    MoveWindow(g.edit_ftp_ip, 86, ty_in + 2, 138, 30, TRUE);
    MoveWindow(g.lbl_ftp_port, 234, ty_in + 6, 40, 22, TRUE);
    MoveWindow(g.edit_ftp_port, 276, ty_in + 2, 62, 30, TRUE);
    MoveWindow(g.lbl_ftp_path, 348, ty_in + 6, 98, 22, TRUE);
    int ftp_path_w = std::max(120, w - 450 - 94 - 220 - 44);
    MoveWindow(g.edit_ftp_path, 450, ty_in + 2, ftp_path_w, 30, TRUE);
    MoveWindow(g.btn_ftp_test, 458 + ftp_path_w, ty_in + 2, 92, 30, TRUE);
    MoveWindow(g.btn_ftp_send, w - 28 - 216, ty_in, 216, 34, TRUE);

    MoveWindow(g.progress, 16, prog_y, grid_w, prog_h, TRUE);
    MoveWindow(g.edit_log, 16, log_y, grid_w, log_h, TRUE);
    MoveWindow(g.banner_hwnd, 16, banner_y, grid_w, banner_h, TRUE);
}

LRESULT CALLBACK MainWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE: {
            g.hwnd = hwnd;
            enable_dark_titlebar(hwnd);

            g.f_title = make_ui_font(16, true);
            g.f_ui = make_ui_font(10, false);
            g.f_ui_bold = make_ui_font(10, true);
            g.f_small_bold = make_ui_font(9, true);
            g.f_mono = make_ui_font(10, false, false, L"Consolas");
            g.f_mono_ul = make_ui_font(10, false, true, L"Consolas");
            g.f_log = make_ui_font(9, false, false, L"Consolas");

            g.br_main = CreateSolidBrush(COL_BG_MAIN);
            g.br_header = CreateSolidBrush(COL_BG_HEADER);
            g.br_log = CreateSolidBrush(COL_LOG_BG);
            g.br_banner = CreateSolidBrush(COL_BANNER_BG);

            std::string title_str = std::string("GDJ PS5 Trainer 다운로더 v") + CPP_APP_VERSION;
            g.lbl_title = CreateWindowW(L"STATIC", utf8_to_wide(title_str).c_str(), WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_title, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_title), TRUE);

            g.lbl_stats = CreateWindowW(L"STATIC", L"목록 불러오는 중...", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_stats, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);

            g.btn_refresh = CreateWindowW(L"BUTTON", L"🔄 목록 새로고침", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REFRESH), g.hInst, nullptr);
            g.btn_update  = CreateWindowW(L"BUTTON", L"⬆ 업데이트 확인", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_UPDATE), g.hInst, nullptr);
            g.btn_repo    = CreateWindowW(L"BUTTON", L"🌐 GitHub 저장소", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_REPO), g.hInst, nullptr);

            g.lbl_search = CreateWindowW(L"STATIC", L"🔍 게임 검색:", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_search, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);

            g.edit_search = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_SEARCH), g.hInst, nullptr);
            SendMessageW(g.edit_search, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);

            g.chk_only_new = CreateWindowW(L"BUTTON", L"NEW만 보기", WS_CHILD | WS_VISIBLE | BS_AUTOCHECKBOX, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_CHK_ONLY_NEW), g.hInst, nullptr);
            SendMessageW(g.chk_only_new, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);

            g.btn_sel_all = CreateWindowW(L"BUTTON", L"현재 목록 전체 선택", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_SEL_ALL), g.hInst, nullptr);
            g.btn_desel_all = CreateWindowW(L"BUTTON", L"선택 해제", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_DESEL_ALL), g.hInst, nullptr);

            g.lbl_sel_count = CreateWindowW(L"STATIC", L"선택됨: 0개", WS_CHILD | WS_VISIBLE | SS_RIGHT, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_sel_count, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);

            WNDCLASSEXW gwc{};
            gwc.cbSize = sizeof(gwc);
            gwc.lpfnWndProc = GridWndProc;
            gwc.hInstance = g.hInst;
            gwc.lpszClassName = L"GDJDownloaderGrid";
            RegisterClassExW(&gwc);

            g.grid_hwnd = CreateWindowExW(0, L"GDJDownloaderGrid", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_BORDER, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_GRID_CANVAS), g.hInst, nullptr);

            g.tab_ctrl = CreateWindowW(WC_TABCONTROLW, L"", WS_CHILD | WS_VISIBLE | TCS_TABS, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_TAB_BOTTOM), g.hInst, nullptr);
            SendMessageW(g.tab_ctrl, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui_bold), TRUE);
            TCITEMW tie{};
            tie.mask = TCIF_TEXT;
            tie.pszText = const_cast<wchar_t*>(L"💾 PC 폴더에 저장");
            TabCtrl_InsertItem(g.tab_ctrl, 0, &tie);
            tie.pszText = const_cast<wchar_t*>(L"📡 PS5 FTP 바로 전송");
            TabCtrl_InsertItem(g.tab_ctrl, 1, &tie);

            g.lbl_save_dir = CreateWindowW(L"STATIC", L"저장 폴더:", WS_CHILD | WS_VISIBLE, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_save_dir, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.edit_save_dir = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", utf8_to_wide(g.base_dir + "\\downloads").c_str(), WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_SAVE_DIR), g.hInst, nullptr);
            SendMessageW(g.edit_save_dir, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.btn_browse = CreateWindowW(L"BUTTON", L"찾아보기", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_BROWSE), g.hInst, nullptr);
            g.btn_open_dir = CreateWindowW(L"BUTTON", L"폴더 열기", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_OPEN_DIR), g.hInst, nullptr);
            g.btn_dl_pc = CreateWindowW(L"BUTTON", L"⬇ 선택한 트레이너 PC로 다운로드", WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_DL_PC), g.hInst, nullptr);

            g.lbl_ftp_ip = CreateWindowW(L"STATIC", L"PS5 IP:", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_ftp_ip, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.edit_ftp_ip = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"192.168.0.100", WS_CHILD | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_FTP_IP), g.hInst, nullptr);
            SendMessageW(g.edit_ftp_ip, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_mono), TRUE);

            g.lbl_ftp_port = CreateWindowW(L"STATIC", L"포트:", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_ftp_port, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.edit_ftp_port = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"2121", WS_CHILD | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_FTP_PORT), g.hInst, nullptr);
            SendMessageW(g.edit_ftp_port, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_mono), TRUE);

            g.lbl_ftp_path = CreateWindowW(L"STATIC", L"PS5 저장 경로:", WS_CHILD, 0,0,0,0, hwnd, nullptr, g.hInst, nullptr);
            SendMessageW(g.lbl_ftp_path, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_ui), TRUE);
            g.edit_ftp_path = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"/data/etaHEN/cheats/mc4/", WS_CHILD | ES_AUTOHSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_FTP_PATH), g.hInst, nullptr);
            SendMessageW(g.edit_ftp_path, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_mono), TRUE);

            g.btn_ftp_test = CreateWindowW(L"BUTTON", L"연결 테스트", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_FTP_TEST), g.hInst, nullptr);
            g.btn_ftp_send = CreateWindowW(L"BUTTON", L"📤 선택 항목 PS5 FTP 전송", WS_CHILD | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BTN_FTP_SEND), g.hInst, nullptr);

            g.progress = CreateWindowW(PROGRESS_CLASSW, L"", WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_PROGRESS), g.hInst, nullptr);
            g.edit_log = CreateWindowExW(0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_EDIT_LOG), g.hInst, nullptr);
            SendMessageW(g.edit_log, WM_SETFONT, reinterpret_cast<WPARAM>(g.f_log), TRUE);

            g.banner_hwnd = CreateWindowW(L"BUTTON", L"💡 꿀딴지(GDJ) PS5 트레이너 페이로드 설치를 권장드립니다.        [ ⬇ GDJ_PS5_Trainer_V3.1.elf 바로 다운로드 ]",
                WS_CHILD | WS_VISIBLE | BS_OWNERDRAW, 0,0,0,0, hwnd, reinterpret_cast<HMENU>(IDC_BANNER_BTN), g.hInst, nullptr);

            switch_bottom_tab(0);
            load_config();
            SetTimer(hwnd, 1, 1500, nullptr);
            refresh_catalog();
            return 0;
        }
        case WM_TIMER: {
            if (wp == 1) {
                KillTimer(hwnd, 1);
                check_for_updates(true);
            }
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 960;
            mmi->ptMinTrackSize.y = 680;
            return 0;
        }
        case WM_SIZE: {
            layout_controls(LOWORD(lp), HIWORD(lp));
            return 0;
        }
        case WM_ERASEBKGND: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            FillRect(hdc, &rc, g.br_main);
            draw_ps5_led_bar(hdc, rc.right, 0, 3);
            {
                Gdiplus::Graphics gp(hdc);
                // 상단 PS5 라운드 그라데이션 로고 배지
                fill_round_rect(gp, 16.0f, 11.0f, 36.0f, 32.0f, 9.0f, to_gp_color(COL_ACCENT_BLUE));
                // 검색 카드 라운드 배경
                fill_round_rect(gp, 16.0f, 52.0f, static_cast<float>(rc.right - 32), 44.0f, 12.0f,
                    to_gp_color(COL_BG_HEADER), to_gp_color(COL_BORDER), 1.0f);
            }
            SetBkMode(hdc, TRANSPARENT);
            SetTextColor(hdc, RGB(255, 255, 255));
            SelectObject(hdc, g.f_small_bold);
            RECT logo_rc = { 16, 11, 52, 43 };
            DrawTextW(hdc, L"PS5", -1, &logo_rc, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            return 1;
        }
        case WM_CTLCOLORSTATIC: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            HWND ctrl = reinterpret_cast<HWND>(lp);
            if (ctrl == g.lbl_title) {
                SetBkColor(hdc, COL_BG_MAIN);
                SetTextColor(hdc, COL_LINK_BLUE);
                return reinterpret_cast<LRESULT>(g.br_main);
            }
            if (ctrl == g.lbl_stats) {
                SetBkColor(hdc, COL_BG_MAIN);
                SetTextColor(hdc, COL_TEXT_MUTED);
                return reinterpret_cast<LRESULT>(g.br_main);
            }
            if (ctrl == g.lbl_search || ctrl == g.chk_only_new || ctrl == g.lbl_sel_count ||
                ctrl == g.lbl_save_dir || ctrl == g.lbl_ftp_ip || ctrl == g.lbl_ftp_port || ctrl == g.lbl_ftp_path) {
                SetBkColor(hdc, COL_BG_HEADER);
                SetTextColor(hdc, (ctrl == g.lbl_sel_count) ? COL_LINK_BLUE : (ctrl == g.chk_only_new ? RGB(255, 123, 114) : COL_TEXT_PRIMARY));
                return reinterpret_cast<LRESULT>(g.br_header);
            }
            if (ctrl == g.edit_log) {
                SetBkColor(hdc, COL_LOG_BG);
                SetTextColor(hdc, COL_LOG_FG);
                return reinterpret_cast<LRESULT>(g.br_log);
            }
            break;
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
            if (id == IDC_BTN_DL_PC || id == IDC_BTN_FTP_SEND) {
                draw_dark_button(dis, { COL_ACCENT_BLUE, COL_ACCENT_HOV, COL_BORDER, RGB(255,255,255), COL_ACCENT_BLUE, g.f_ui_bold, true, COL_ACCENT_HOV, 9.0f, false, COL_BG_MAIN });
                return TRUE;
            }
            if (id == IDC_BANNER_BTN) {
                draw_dark_button(dis, { COL_BANNER_BG, COL_ACCENT_BLUE, COL_BORDER, COL_TEXT_PRIMARY, COL_ACCENT_BLUE, g.f_ui_bold, true, COL_BG_ROW_ALT, 11.0f, false, COL_BG_MAIN });
                return TRUE;
            }
            COLORREF pbg = (id == IDC_BTN_SEL_ALL || id == IDC_BTN_DESEL_ALL) ? COL_BG_HEADER : COL_BG_MAIN;
            draw_dark_button(dis, { COL_SEC_BTN, COL_BORDER, COL_BORDER, COL_TEXT_PRIMARY, COL_BORDER, g.f_ui, false, COL_ACCENT_HOV, 8.0f, false, pbg });
            return TRUE;
        }
        case WM_NOTIFY: {
            auto* nm = reinterpret_cast<NMHDR*>(lp);
            if (nm->idFrom == IDC_TAB_BOTTOM && nm->code == TCN_SELCHANGE) {
                switch_bottom_tab(TabCtrl_GetCurSel(g.tab_ctrl));
            }
            break;
        }
        case WM_COMMAND: {
            int id = LOWORD(wp);
            int code = HIWORD(wp);
            if (id == IDC_EDIT_SEARCH && code == EN_CHANGE) {
                apply_filter();
            } else if (id == IDC_CHK_ONLY_NEW && code == BN_CLICKED) {
                apply_filter();
            } else if (id == IDC_BTN_REFRESH) {
                refresh_catalog();
            } else if (id == IDC_BTN_UPDATE) {
                check_for_updates(false);
            } else if (id == IDC_BTN_REPO) {
                ShellExecuteW(nullptr, L"open", utf8_to_wide(repo_html_url()).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == IDC_BTN_SEL_ALL) {
                for (size_t idx : g.filtered_indices) g.selected_files.insert(g.catalog[idx].filename);
                update_sel_count_label();
                InvalidateRect(g.grid_hwnd, nullptr, FALSE);
            } else if (id == IDC_BTN_DESEL_ALL) {
                g.selected_files.clear();
                update_sel_count_label();
                InvalidateRect(g.grid_hwnd, nullptr, FALSE);
            } else if (id == IDC_BTN_BROWSE) {
                std::string cur = trim_copy(get_window_text_utf8(g.edit_save_dir));
                std::string chosen = browse_folder_dialog(hwnd, L"트레이너를 저장할 폴더 선택", cur);
                if (!chosen.empty()) {
                    set_window_text_utf8(g.edit_save_dir, chosen);
                    save_config();
                    post_log("[설정] 저장 위치가 자동 저장되었습니다: " + chosen);
                }
            } else if (id == IDC_BTN_OPEN_DIR) {
                std::string d = trim_copy(get_window_text_utf8(g.edit_save_dir));
                if (d.empty()) d = g.base_dir + "\\downloads";
                std::error_code ec;
                fs::create_directories(utf8_to_wide(d), ec);
                ShellExecuteW(nullptr, L"open", utf8_to_wide(d).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else if (id == IDC_BTN_DL_PC) {
                download_selected_to_pc();
            } else if (id == IDC_BTN_FTP_TEST) {
                test_ftp();
            } else if (id == IDC_BTN_FTP_SEND) {
                send_via_ftp();
            } else if (id == IDC_BANNER_BTN) {
                save_embedded_payload();
            } else if ((id == IDC_EDIT_SAVE_DIR || id == IDC_EDIT_FTP_IP || id == IDC_EDIT_FTP_PORT || id == IDC_EDIT_FTP_PATH) && code == EN_KILLFOCUS) {
                save_config();
            }
            return 0;
        }
        case WM_APP_CATALOG_DONE: {
            if (wp == 1) {
                auto* items = reinterpret_cast<std::vector<TrainerCatalogItem>*>(lp);
                g.catalog = std::move(*items);
                delete items;
                int new_cnt = 0;
                for (const auto& it : g.catalog) {
                    if (it.is_new) ++new_cnt;
                    if (!it.cheat_titles.empty()) g.cheat_titles_cache[it.filename] = it.cheat_titles;
                }
                if (g.known_files.empty() && !g.catalog.empty()) {
                    for (const auto& it : g.catalog) g.known_files.push_back(it.filename);
                    save_config();
                }
                post_log("[목록] 총 " + std::to_string(g.catalog.size()) + "개의 트레이너 로드 완료 (신규 NEW: " + std::to_string(new_cnt) + "개) — Cheats 숫자를 클릭하면 치트 제목을 볼 수 있습니다.");
                set_window_text_utf8(g.lbl_stats, "총 " + std::to_string(g.catalog.size()) + "개 트레이너 · 신규 NEW " + std::to_string(new_cnt) + "개 (" + REPO_OWNER + "/" + REPO_NAME + ")");
                apply_filter();
                start_missing_metadata_enrichment();
            } else {
                auto* err = reinterpret_cast<std::string*>(lp);
                post_log("[오류] 목록 로드 실패: " + *err);
                delete err;
                set_window_text_utf8(g.lbl_stats, "목록 로드 실패 (인터넷 연결 확인)");
            }
            return 0;
        }
        case WM_APP_ICON_READY: {
            auto* d = reinterpret_cast<IconReadyData*>(lp);
            if (d) {
                if (d->hbm) {
                    auto old = g.icon_cache.find(d->cache_key);
                    if (old != g.icon_cache.end() && old->second) DeleteObject(old->second);
                    g.icon_cache[d->cache_key] = d->hbm;
                }
                if (d->gen == g.render_gen.load()) {
                    InvalidateRect(g.grid_hwnd, nullptr, FALSE);
                }
                delete d;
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
        case WM_APP_PROGRESS_RANGE: {
            SendMessageW(g.progress, PBM_SETRANGE32, 0, lp);
            return 0;
        }
        case WM_APP_PROGRESS_POS: {
            SendMessageW(g.progress, PBM_SETPOS, lp, 0);
            return 0;
        }
        case WM_APP_BUSY: {
            BOOL en = (wp == 0);
            EnableWindow(g.btn_dl_pc, en);
            EnableWindow(g.btn_ftp_send, en);
            return 0;
        }
        case WM_APP_MSGBOX: {
            auto* d = reinterpret_cast<MsgBoxData*>(lp);
            if (d) {
                MessageBoxW(hwnd, d->text.c_str(), d->title.c_str(), d->type);
                delete d;
            }
            return 0;
        }
        case WM_APP_UPDATE_INFO: {
            auto* p = reinterpret_cast<UpdateReleaseInfo*>(lp);
            if (p) {
                apply_update(*p);
                delete p;
            }
            return 0;
        }
        case WM_APP_CHEAT_TITLES: {
            auto* cmsg = reinterpret_cast<CheatTitlesMsg*>(lp);
            if (cmsg) {
                if (!cmsg->titles.empty() && cmsg->titles[0].rfind("불러오기 오류:", 0) != 0) {
                    g.cheat_titles_cache[cmsg->filename] = cmsg->titles;
                    InvalidateRect(g.grid_hwnd, nullptr, FALSE);
                }
                if (IsWindow(cmsg->popup_hwnd)) {
                    SendMessageW(cmsg->popup_hwnd, WM_APP_CHEAT_TITLES, 0, reinterpret_cast<LPARAM>(cmsg));
                    return 0;
                }
                delete cmsg;
            }
            return 0;
        }
        case WM_APP_ITEM_ENRICHED: {
            auto* m = reinterpret_cast<EnrichResultMsg*>(lp);
            if (m) {
                if (m->gen == g.render_gen.load()) {
                    for (auto& it : g.catalog) {
                        if (it.filename == m->item.filename) {
                            it.title_id = m->item.title_id;
                            it.version = m->item.version;
                            it.game_en = m->item.game_en;
                            it.game_ko = m->item.game_ko;
                            it.cheats = m->item.cheats;
                            if (!m->item.cheat_titles.empty()) {
                                it.cheat_titles = m->item.cheat_titles;
                                g.cheat_titles_cache[it.filename] = it.cheat_titles;
                            }
                            std::string ck = to_upper_copy(!it.title_id.empty() ? it.title_id : it.filename);
                            g.icon_requested.erase(ck);
                            break;
                        }
                    }
                    static int enrich_save_tick = 0;
                    if (++enrich_save_tick % 5 == 0) save_metadata_cache();
                    InvalidateRect(g.grid_hwnd, nullptr, FALSE);
                }
                delete m;
            }
            return 0;
        }
        case WM_CLOSE: {
            save_config();
            save_metadata_cache();
            DestroyWindow(hwnd);
            return 0;
        }
        case WM_DESTROY: {
            PostQuitMessage(0);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR, int nCmdShow) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_TAB_CLASSES | ICC_PROGRESS_CLASS | ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    ULONG_PTR gdiplus_token = 0;
    Gdiplus::GdiplusStartupInput gdi_in;
    Gdiplus::GdiplusStartup(&gdiplus_token, &gdi_in, nullptr);

    g.hInst = hInst;
    g.base_dir = get_exe_dir_utf8();
    g.config_file = g.base_dir + "\\downloader_config.json";
    g.meta_cache_file = g.base_dir + "\\metadata_cache.json";
    g.icon_cache_dir = g.base_dir + "\\icon_cache";
    g.icon_pool = std::make_unique<IconThreadPool>(6);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = MainWndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(IDI_APP_ICON));
    wc.hIconSm = wc.hIcon;
    wc.lpszClassName = L"GDJDownloaderMainWnd";
    RegisterClassExW(&wc);

    std::wstring wtitle = utf8_to_wide(std::string("GDJ PS5 Trainer Downloader v") + CPP_APP_VERSION);
    HWND hwnd = CreateWindowExW(0, L"GDJDownloaderMainWnd", wtitle.c_str(),
        WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT, 1360, 880,
        nullptr, nullptr, hInst, nullptr);

    ShowWindow(hwnd, g.loaded_zoomed ? SW_SHOWMAXIMIZED : nCmdShow);
    UpdateWindow(hwnd);

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    g.icon_pool.reset();
    for (auto& [k, hbm] : g.icon_cache) {
        if (hbm) DeleteObject(hbm);
    }
    Gdiplus::GdiplusShutdown(gdiplus_token);
    CoUninitialize();
    return static_cast<int>(msg.wParam);
}
