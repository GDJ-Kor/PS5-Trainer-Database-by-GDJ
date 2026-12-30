#include "../common/platform_net.hpp"
#include "win_utils.hpp"

#include <winhttp.h>
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>

#pragma comment(lib, "winhttp.lib")
#pragma comment(lib, "ws2_32.lib")

namespace gdj {

namespace {

struct WinsockInit {
    WinsockInit() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
};

void ensure_winsock() {
    static WinsockInit init;
}

bool winhttp_execute(
    const HttpRequest& req,
    std::function<void(const uint8_t*, size_t, uint64_t total)> on_chunk,
    HttpResponse& out_resp
) {
    std::wstring wurl = win::utf8_to_wide(req.url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host_buf[512]{};
    wchar_t path_buf[4096]{};
    uc.lpszHostName = host_buf;
    uc.dwHostNameLength = static_cast<DWORD>(std::size(host_buf));
    uc.lpszUrlPath = path_buf;
    uc.dwUrlPathLength = static_cast<DWORD>(std::size(path_buf));

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        out_resp.error = "잘못된 URL 형식입니다.";
        return false;
    }

    std::wstring ua = L"GDJ-PS5-Trainer-CPP/2.0";
    auto ua_it = req.headers.find("User-Agent");
    if (ua_it != req.headers.end() && !ua_it->second.empty()) {
        ua = win::utf8_to_wide(ua_it->second);
    }

    HINTERNET hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        hSession = WinHttpOpen(ua.c_str(), WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    }
    if (!hSession) {
        out_resp.error = "WinHttpOpen 실패";
        return false;
    }

    int ms = std::max(3, req.timeout_sec) * 1000;
    WinHttpSetTimeouts(hSession, ms, ms, ms, ms);

    HINTERNET hConnect = WinHttpConnect(hSession, host_buf, uc.nPort, 0);
    if (!hConnect) {
        WinHttpCloseHandle(hSession);
        out_resp.error = "서버 연결 실패";
        return false;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    std::wstring wmethod = win::utf8_to_wide(req.method.empty() ? "GET" : req.method);
    HINTERNET hRequest = WinHttpOpenRequest(hConnect, wmethod.c_str(), path_buf, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hRequest) {
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        out_resp.error = "WinHttpOpenRequest 실패";
        return false;
    }

    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
    WinHttpSetOption(hRequest, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy));

    std::wstring extra_headers;
    for (const auto& [k, v] : req.headers) {
        if (k == "User-Agent" || k == "Content-Length") continue;
        extra_headers += win::utf8_to_wide(k + ": " + v + "\r\n");
    }
    if (!extra_headers.empty()) {
        WinHttpAddRequestHeaders(hRequest, extra_headers.c_str(), static_cast<DWORD>(extra_headers.size()), WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
    }

    LPVOID body_ptr = req.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<uint8_t*>(req.body.data());
    DWORD body_len = static_cast<DWORD>(req.body.size());
    BOOL ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body_ptr, body_len, body_len, 0);
    if (!ok) {
        // 사내/로컬 SSL 인증서 이슈 시 한 번만 폴백 허용
        DWORD sec_flags = SECURITY_FLAG_IGNORE_UNKNOWN_CA | SECURITY_FLAG_IGNORE_CERT_DATE_INVALID | SECURITY_FLAG_IGNORE_CERT_CN_INVALID;
        WinHttpSetOption(hRequest, WINHTTP_OPTION_SECURITY_FLAGS, &sec_flags, sizeof(sec_flags));
        ok = WinHttpSendRequest(hRequest, WINHTTP_NO_ADDITIONAL_HEADERS, 0, body_ptr, body_len, body_len, 0);
    }

    if (!ok || !WinHttpReceiveResponse(hRequest, nullptr)) {
        DWORD err_code = GetLastError();
        WinHttpCloseHandle(hRequest);
        WinHttpCloseHandle(hConnect);
        WinHttpCloseHandle(hSession);
        out_resp.error = "HTTP 요청 실패 (WinError " + std::to_string(err_code) + ")";
        return false;
    }

    DWORD status = 0, status_sz = sizeof(status);
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    out_resp.status_code = static_cast<int>(status);

    uint64_t total_len = 0;
    wchar_t cl_buf[64]{};
    DWORD cl_sz = sizeof(cl_buf);
    if (WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_CONTENT_LENGTH, WINHTTP_HEADER_NAME_BY_INDEX, cl_buf, &cl_sz, WINHTTP_NO_HEADER_INDEX)) {
        out_resp.content_length = win::wide_to_utf8(cl_buf);
        try { total_len = std::stoull(out_resp.content_length); } catch (...) {}
    }

    std::vector<uint8_t> chunk(65536);
    while (true) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(hRequest, &avail) || avail == 0) break;
        if (avail > chunk.size()) chunk.resize(avail);
        DWORD read_bytes = 0;
        if (!WinHttpReadData(hRequest, chunk.data(), avail, &read_bytes) || read_bytes == 0) break;
        if (on_chunk) {
            on_chunk(chunk.data(), read_bytes, total_len);
        } else {
            out_resp.body.insert(out_resp.body.end(), chunk.data(), chunk.data() + read_bytes);
        }
    }

    WinHttpCloseHandle(hRequest);
    WinHttpCloseHandle(hConnect);
    WinHttpCloseHandle(hSession);
    return true;
}

SOCKET connect_tcp(const std::string& ip, int port, int timeout_sec, std::string& err_out) {
    ensure_winsock();
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    std::string port_str = std::to_string(port);
    if (getaddrinfo(ip.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        err_out = "주소를 해석할 수 없습니다: " + ip;
        return INVALID_SOCKET;
    }
    SOCKET s = INVALID_SOCKET;
    for (auto p = res; p != nullptr; p = p->ai_next) {
        s = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (s == INVALID_SOCKET) continue;
        DWORD tv = static_cast<DWORD>(std::max(3, timeout_sec) * 1000);
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        if (connect(s, p->ai_addr, static_cast<int>(p->ai_addrlen)) == 0) break;
        closesocket(s);
        s = INVALID_SOCKET;
    }
    freeaddrinfo(res);
    if (s == INVALID_SOCKET) {
        err_out = "TCP 연결 실패 (" + ip + ":" + port_str + ")";
    }
    return s;
}

bool ftp_read_reply(SOCKET s, int& code_out, std::string& msg_out) {
    msg_out.clear();
    code_out = 0;
    std::string line_buf;
    int expected_code = -1;
    char ch = 0;
    while (true) {
        int r = recv(s, &ch, 1, 0);
        if (r <= 0) return false;
        if (ch == '\r') continue;
        if (ch == '\n') {
            if (!msg_out.empty()) msg_out += "\n";
            msg_out += line_buf;
            if (line_buf.size() >= 3 &&
                std::isdigit(static_cast<unsigned char>(line_buf[0])) &&
                std::isdigit(static_cast<unsigned char>(line_buf[1])) &&
                std::isdigit(static_cast<unsigned char>(line_buf[2]))) {
                int c = std::stoi(line_buf.substr(0, 3));
                if (expected_code == -1) {
                    if (line_buf.size() == 3 || line_buf[3] == ' ') {
                        code_out = c;
                        return true;
                    }
                    if (line_buf[3] == '-') expected_code = c;
                } else if (c == expected_code && (line_buf.size() == 3 || line_buf[3] == ' ')) {
                    code_out = c;
                    return true;
                }
            }
            line_buf.clear();
        } else {
            line_buf += ch;
        }
    }
}

bool ftp_send_cmd(SOCKET s, const std::string& cmd, int& code_out, std::string& msg_out) {
    std::string wire = cmd + "\r\n";
    int sent = 0;
    while (sent < static_cast<int>(wire.size())) {
        int n = send(s, wire.data() + sent, static_cast<int>(wire.size()) - sent, 0);
        if (n <= 0) return false;
        sent += n;
    }
    return ftp_read_reply(s, code_out, msg_out);
}

bool ftp_open_pasv(SOCKET ctrl, const std::string& fallback_ip, SOCKET& data_sock, std::string& err_out) {
    int code = 0;
    std::string msg;
    if (!ftp_send_cmd(ctrl, "PASV", code, msg) || code != 227) {
        err_out = "PASV 모드 진입 실패: " + msg;
        return false;
    }
    size_t l = msg.find('(');
    size_t r = msg.find(')', l == std::string::npos ? 0 : l);
    if (l == std::string::npos || r == std::string::npos) {
        err_out = "PASV 응답 파싱 실패: " + msg;
        return false;
    }
    int h1, h2, h3, h4, p1, p2;
    if (std::sscanf(msg.substr(l + 1, r - l - 1).c_str(), "%d,%d,%d,%d,%d,%d", &h1, &h2, &h3, &h4, &p1, &p2) != 6) {
        err_out = "PASV 주소 파싱 실패";
        return false;
    }
    int data_port = p1 * 256 + p2;
    std::string data_ip = std::to_string(h1) + "." + std::to_string(h2) + "." + std::to_string(h3) + "." + std::to_string(h4);
    if (data_ip == "0.0.0.0") data_ip = fallback_ip;
    data_sock = connect_tcp(data_ip, data_port, 12, err_out);
    return data_sock != INVALID_SOCKET;
}

bool ftp_ensure_dir(SOCKET ctrl, const std::string& remote_dir, std::string& err_out) {
    std::string norm = remote_dir;
    std::replace(norm.begin(), norm.end(), '\\', '/');
    std::string current;
    size_t pos = 0;
    while (pos < norm.size()) {
        size_t sl = norm.find('/', pos);
        std::string part = (sl == std::string::npos) ? norm.substr(pos) : norm.substr(pos, sl - pos);
        pos = (sl == std::string::npos) ? norm.size() : sl + 1;
        if (part.empty()) continue;
        current += "/" + part;
        int code = 0;
        std::string msg;
        if (!ftp_send_cmd(ctrl, "CWD " + current, code, msg)) {
            err_out = "FTP CWD 통신 오류";
            return false;
        }
        if (code >= 400) {
            if (!ftp_send_cmd(ctrl, "MKD " + current, code, msg) || code >= 400) {
                err_out = "폴더 생성 실패(" + current + "): " + msg;
                return false;
            }
            if (!ftp_send_cmd(ctrl, "CWD " + current, code, msg) || code >= 400) {
                err_out = "폴더 이동 실패(" + current + "): " + msg;
                return false;
            }
        }
    }
    return true;
}

} // namespace

HttpResponse http_request(const HttpRequest& req) {
    HttpResponse resp;
    winhttp_execute(req, nullptr, resp);
    return resp;
}

bool http_download_file(
    const std::string& url,
    const std::string& out_path,
    const std::string& user_agent,
    std::function<void(uint64_t done, uint64_t total)> on_progress,
    std::string& err_out,
    int timeout_sec
) {
    std::ofstream ofs(win::utf8_to_wide(out_path).c_str(), std::ios::binary);
    if (!ofs) {
        err_out = "파일을 생성할 수 없습니다: " + out_path;
        return false;
    }
    HttpRequest req;
    req.method = "GET";
    req.url = url;
    req.timeout_sec = timeout_sec;
    req.headers["User-Agent"] = user_agent;

    HttpResponse resp;
    uint64_t done = 0;
    bool ok = winhttp_execute(req, [&](const uint8_t* data, size_t len, uint64_t total) {
        ofs.write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(len));
        done += len;
        if (on_progress) on_progress(done, total);
    }, resp);
    ofs.close();
    if (!ok || !resp.ok()) {
        err_out = !resp.error.empty() ? resp.error : ("HTTP " + std::to_string(resp.status_code));
        return false;
    }
    return true;
}

bool ftp_test_connection(const std::string& ip, int port, std::string& welcome_out, std::string& err_out) {
    SOCKET s = connect_tcp(ip, port, 8, err_out);
    if (s == INVALID_SOCKET) return false;
    int code = 0;
    std::string msg;
    if (!ftp_read_reply(s, code, msg) || code >= 400) {
        err_out = msg.empty() ? "FTP 환영 메시지 수신 실패" : msg;
        closesocket(s);
        return false;
    }
    welcome_out = msg;
    if (!ftp_send_cmd(s, "USER anonymous", code, msg) || code >= 400) {
        err_out = "FTP 로그인 실패: " + msg;
        closesocket(s);
        return false;
    }
    if (code == 331) {
        if (!ftp_send_cmd(s, "PASS anonymous@", code, msg) || code >= 400) {
            err_out = "FTP 암호 인증 실패: " + msg;
            closesocket(s);
            return false;
        }
    }
    ftp_send_cmd(s, "QUIT", code, msg);
    closesocket(s);
    return true;
}

bool ftp_upload_batch(
    const std::string& ip,
    int port,
    const std::string& remote_dir,
    const std::vector<FtpUploadItem>& items,
    std::function<void(size_t index, size_t total, const std::string& filename, bool ok, const std::string& msg)> on_item_done,
    std::string& fatal_err
) {
    SOCKET ctrl = connect_tcp(ip, port, 12, fatal_err);
    if (ctrl == INVALID_SOCKET) return false;

    int code = 0;
    std::string msg;
    if (!ftp_read_reply(ctrl, code, msg) || code >= 400) {
        fatal_err = msg.empty() ? "FTP 접속 응답 오류" : msg;
        closesocket(ctrl);
        return false;
    }
    if (!ftp_send_cmd(ctrl, "USER anonymous", code, msg) || code >= 400) {
        fatal_err = "FTP 로그인 실패: " + msg;
        closesocket(ctrl);
        return false;
    }
    if (code == 331) {
        if (!ftp_send_cmd(ctrl, "PASS anonymous@", code, msg) || code >= 400) {
            fatal_err = "FTP 인증 실패: " + msg;
            closesocket(ctrl);
            return false;
        }
    }
    ftp_send_cmd(ctrl, "TYPE I", code, msg);
    if (!ftp_ensure_dir(ctrl, remote_dir, fatal_err)) {
        closesocket(ctrl);
        return false;
    }

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        SOCKET ds = INVALID_SOCKET;
        std::string err;
        if (!ftp_open_pasv(ctrl, ip, ds, err)) {
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, false, err);
            continue;
        }
        if (!ftp_send_cmd(ctrl, "STOR " + it.filename, code, msg) || (code != 150 && code != 125)) {
            closesocket(ds);
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, false, msg);
            continue;
        }
        size_t sent = 0;
        bool send_ok = true;
        while (sent < it.data.size()) {
            int n = send(ds, reinterpret_cast<const char*>(it.data.data() + sent), static_cast<int>(std::min<size_t>(65536, it.data.size() - sent)), 0);
            if (n <= 0) { send_ok = false; break; }
            sent += static_cast<size_t>(n);
        }
        closesocket(ds);
        if (!ftp_read_reply(ctrl, code, msg) || code >= 400 || !send_ok) {
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, false, send_ok ? msg : "전송 중 소켓 끊김");
        } else {
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, true, "완료");
        }
    }

    ftp_send_cmd(ctrl, "QUIT", code, msg);
    closesocket(ctrl);
    return true;
}

} // namespace gdj
