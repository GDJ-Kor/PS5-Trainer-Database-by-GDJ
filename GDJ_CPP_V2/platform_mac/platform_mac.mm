// macOS 네이티브 네트워크 구현 (Foundation NSURLSession + POSIX BSD Socket FTP)
#import <Foundation/Foundation.h>

#include "../common/platform_net.hpp"

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <fstream>

namespace gdj {

namespace {

int connect_tcp_posix(const std::string& ip, int port, int timeout_sec, std::string& err_out) {
    struct addrinfo hints{};
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    std::string port_str = std::to_string(port);
    if (getaddrinfo(ip.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        err_out = "주소를 해석할 수 없습니다: " + ip;
        return -1;
    }
    int sock = -1;
    for (auto* p = res; p != nullptr; p = p->ai_next) {
        sock = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (sock < 0) continue;
        struct timeval tv{};
        tv.tv_sec = std::max(3, timeout_sec);
        tv.tv_usec = 0;
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(sock, p->ai_addr, p->ai_addrlen) == 0) break;
        close(sock);
        sock = -1;
    }
    freeaddrinfo(res);
    if (sock < 0) err_out = "TCP 연결 실패 (" + ip + ":" + port_str + ")";
    return sock;
}

bool ftp_read_reply_posix(int s, int& code_out, std::string& msg_out) {
    msg_out.clear();
    code_out = 0;
    std::string line_buf;
    int expected_code = -1;
    char ch = 0;
    while (true) {
        ssize_t r = recv(s, &ch, 1, 0);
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

bool ftp_send_cmd_posix(int s, const std::string& cmd, int& code_out, std::string& msg_out) {
    std::string wire = cmd + "\r\n";
    size_t sent = 0;
    while (sent < wire.size()) {
        ssize_t n = send(s, wire.data() + sent, wire.size() - sent, 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return ftp_read_reply_posix(s, code_out, msg_out);
}

bool ftp_open_pasv_posix(int ctrl, const std::string& fallback_ip, int& data_sock, std::string& err_out) {
    int code = 0;
    std::string msg;
    if (!ftp_send_cmd_posix(ctrl, "PASV", code, msg) || code != 227) {
        err_out = "PASV 모드 진입 실패: " + msg;
        return false;
    }
    size_t l = msg.find('(');
    size_t r = msg.find(')', l == std::string::npos ? 0 : l);
    if (l == std::string::npos || r == std::string::npos) {
        err_out = "PASV 응답 파싱 실패";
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
    data_sock = connect_tcp_posix(data_ip, data_port, 12, err_out);
    return data_sock >= 0;
}

bool ftp_ensure_dir_posix(int ctrl, const std::string& remote_dir, std::string& err_out) {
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
        if (!ftp_send_cmd_posix(ctrl, "CWD " + current, code, msg)) {
            err_out = "FTP CWD 통신 오류";
            return false;
        }
        if (code >= 400) {
            if (!ftp_send_cmd_posix(ctrl, "MKD " + current, code, msg) || code >= 400) {
                err_out = "폴더 생성 실패(" + current + "): " + msg;
                return false;
            }
            if (!ftp_send_cmd_posix(ctrl, "CWD " + current, code, msg) || code >= 400) {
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
    @autoreleasepool {
        NSString* urlStr = [NSString stringWithUTF8String:req.url.c_str()];
        NSURL* url = [NSURL URLWithString:urlStr];
        if (!url) {
            resp.error = "잘못된 URL 형식입니다.";
            return resp;
        }
        NSMutableURLRequest* nsReq = [NSMutableURLRequest requestWithURL:url
                                                             cachePolicy:NSURLRequestReloadIgnoringLocalCacheData
                                                         timeoutInterval:std::max(5, req.timeout_sec)];
        [nsReq setHTTPMethod:[NSString stringWithUTF8String:(req.method.empty() ? "GET" : req.method).c_str()]];
        for (const auto& [k, v] : req.headers) {
            [nsReq setValue:[NSString stringWithUTF8String:v.c_str()]
         forHTTPHeaderField:[NSString stringWithUTF8String:k.c_str()]];
        }
        if (!req.body.empty()) {
            [nsReq setHTTPBody:[NSData dataWithBytes:req.body.data() length:req.body.size()]];
        }

        dispatch_semaphore_t sem = dispatch_semaphore_create(0);
        __block NSData* outData = nil;
        __block NSURLResponse* outResp = nil;
        __block NSError* outErr = nil;

        NSURLSessionDataTask* task = [[NSURLSession sharedSession] dataTaskWithRequest:nsReq
                                                                     completionHandler:^(NSData* data, NSURLResponse* response, NSError* error) {
            outData = data;
            outResp = response;
            outErr = error;
            dispatch_semaphore_signal(sem);
        }];
        [task resume];
        dispatch_semaphore_wait(sem, DISPATCH_TIME_FOREVER);

        if (outErr) {
            resp.error = [[outErr localizedDescription] UTF8String] ?: "네트워크 오류";
            return resp;
        }
        if ([outResp isKindOfClass:[NSHTTPURLResponse class]]) {
            NSHTTPURLResponse* httpResp = (NSHTTPURLResponse*)outResp;
            resp.status_code = static_cast<int>([httpResp statusCode]);
        }
        if (outData && [outData length] > 0) {
            const uint8_t* bytes = reinterpret_cast<const uint8_t*>([outData bytes]);
            resp.body.assign(bytes, bytes + [outData length]);
        }
    }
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
    HttpRequest req;
    req.method = "GET";
    req.url = url;
    req.timeout_sec = timeout_sec;
    req.headers["User-Agent"] = user_agent;
    HttpResponse resp = http_request(req);
    if (!resp.ok()) {
        err_out = !resp.error.empty() ? resp.error : ("HTTP " + std::to_string(resp.status_code));
        return false;
    }
    std::ofstream ofs(out_path, std::ios::binary);
    if (!ofs) {
        err_out = "파일을 생성할 수 없습니다: " + out_path;
        return false;
    }
    ofs.write(reinterpret_cast<const char*>(resp.body.data()), static_cast<std::streamsize>(resp.body.size()));
    if (on_progress) on_progress(resp.body.size(), resp.body.size());
    return true;
}

bool ftp_test_connection(const std::string& ip, int port, std::string& welcome_out, std::string& err_out) {
    int s = connect_tcp_posix(ip, port, 8, err_out);
    if (s < 0) return false;
    int code = 0;
    std::string msg;
    if (!ftp_read_reply_posix(s, code, msg) || code >= 400) {
        err_out = msg.empty() ? "FTP 환영 메시지 수신 실패" : msg;
        close(s);
        return false;
    }
    welcome_out = msg;
    if (!ftp_send_cmd_posix(s, "USER anonymous", code, msg) || code >= 400) {
        err_out = "FTP 로그인 실패: " + msg;
        close(s);
        return false;
    }
    if (code == 331 && (!ftp_send_cmd_posix(s, "PASS anonymous@", code, msg) || code >= 400)) {
        err_out = "FTP 인증 실패: " + msg;
        close(s);
        return false;
    }
    ftp_send_cmd_posix(s, "QUIT", code, msg);
    close(s);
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
    int ctrl = connect_tcp_posix(ip, port, 12, fatal_err);
    if (ctrl < 0) return false;
    int code = 0;
    std::string msg;
    if (!ftp_read_reply_posix(ctrl, code, msg) || code >= 400) {
        fatal_err = msg.empty() ? "FTP 접속 응답 오류" : msg;
        close(ctrl);
        return false;
    }
    if (!ftp_send_cmd_posix(ctrl, "USER anonymous", code, msg) || code >= 400) {
        fatal_err = "FTP 로그인 실패: " + msg;
        close(ctrl);
        return false;
    }
    if (code == 331 && (!ftp_send_cmd_posix(ctrl, "PASS anonymous@", code, msg) || code >= 400)) {
        fatal_err = "FTP 인증 실패: " + msg;
        close(ctrl);
        return false;
    }
    ftp_send_cmd_posix(ctrl, "TYPE I", code, msg);
    if (!ftp_ensure_dir_posix(ctrl, remote_dir, fatal_err)) {
        close(ctrl);
        return false;
    }

    for (size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        int ds = -1;
        std::string err;
        if (!ftp_open_pasv_posix(ctrl, ip, ds, err)) {
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, false, err);
            continue;
        }
        if (!ftp_send_cmd_posix(ctrl, "STOR " + it.filename, code, msg) || (code != 150 && code != 125)) {
            close(ds);
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, false, msg);
            continue;
        }
        size_t sent = 0;
        bool send_ok = true;
        while (sent < it.data.size()) {
            ssize_t n = send(ds, it.data.data() + sent, std::min<size_t>(65536, it.data.size() - sent), 0);
            if (n <= 0) { send_ok = false; break; }
            sent += static_cast<size_t>(n);
        }
        close(ds);
        if (!ftp_read_reply_posix(ctrl, code, msg) || code >= 400 || !send_ok) {
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, false, send_ok ? msg : "전송 중 소켓 끊김");
        } else {
            if (on_item_done) on_item_done(i + 1, items.size(), it.filename, true, "완료");
        }
    }

    ftp_send_cmd_posix(ctrl, "QUIT", code, msg);
    close(ctrl);
    return true;
}

} // namespace gdj
