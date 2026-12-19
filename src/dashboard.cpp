#include "microedge/dashboard.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <map>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
namespace edge {
namespace {
struct Client {
    int fd;
    ~Client() {
        ::close(fd);
    }
};
std::string asset(std::string name) {
    std::ifstream f(std::string(DASH_DIR) + "/" + name);
    if (!f)
        throw std::runtime_error("Dashboard asset missing: " + name);
    return {std::istreambuf_iterator<char>(f), {}};
}
void send_all(int fd, std::string_view data) {
    while (!data.empty()) {
        auto n = ::send(fd, data.data(), data.size(), MSG_NOSIGNAL);
        if (n <= 0)
            return;
        data.remove_prefix(n);
    }
}
} // namespace
std::string dashboard_report(const std::string &json) {
    auto html = asset("index.html");
    auto embed = [&](std::string_view tag, const std::string &content) {
        auto offset = html.find(tag);
        if (offset == html.npos)
            throw std::runtime_error("Missing dashboard asset reference");
        html.replace(offset, tag.size(), content);
    };
    std::string state;
    for (char c : json) {
        if (c == '<')
            state += "\\u003c";
        else
            state += c;
    }
    embed(R"(<link rel="stylesheet" href="/style.css">)", "<style>" + asset("style.css") + "</style>");
    embed(R"(<script src="/app.js"></script>)",
          "<script type=\"application/json\" id=\"recorded-state\">" + state + "</script><script>" +
              asset("app.js") + "</script>");
    return html;
}
Dashboard::Dashboard(unsigned port) : fd(-1), state(std::make_shared<const std::string>("{}")) {
    std::map<std::string, std::pair<std::string, std::string>> assets{
        {"/", {"text/html; charset=utf-8", asset("index.html")}},
        {"/style.css", {"text/css", asset("style.css")}},
        {"/app.js", {"application/javascript", asset("app.js")}}};
    fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        throw std::runtime_error(std::string("Dashboard socket: ") + strerror(errno));
    try {
        int one = 1;
        setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_port = htons(port);
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof addr) < 0 || listen(fd, 16) < 0)
            throw std::runtime_error(std::string("Dashboard bind: ") + strerror(errno));
        thread = std::jthread([this, assets = std::move(assets)](std::stop_token stop) {
            while (!stop.stop_requested()) {
                pollfd p{fd, POLLIN, 0};
                if (poll(&p, 1, 100) <= 0)
                    continue;
                Client c{accept4(fd, nullptr, nullptr, SOCK_CLOEXEC)};
                if (c.fd < 0)
                    continue;
                timeval timeout{0, 250000};
                setsockopt(c.fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
                setsockopt(c.fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
                std::string request;
                char chunk[1024];
                while (!stop.stop_requested() && request.size() < 4096 && request.find("\r\n") == request.npos) {
                    auto n = recv(c.fd, chunk, sizeof chunk, 0);
                    if (n <= 0)
                        break;
                    request.append(chunk, n);
                }
                auto end = request.find(' ', 4);
                auto path =
                    request.starts_with("GET ") && end != request.npos ? request.substr(4, end - 4) : "";
                std::string_view body = "Unknown route", type = "text/plain", status = "404 Not Found";
                std::shared_ptr<const std::string> snapshot;
                if (path == "/state") {
                    snapshot = state.load();
                    body = *snapshot;
                    type = "application/json";
                    status = "200 OK";
                } else if (auto it = assets.find(path); it != assets.end()) {
                    type = it->second.first;
                    body = it->second.second;
                    status = "200 OK";
                }
                auto header = "HTTP/1.1 " + std::string(status) +
                              "\r\nConnection: close\r\nCache-Control: "
                              "no-store\r\nX-Content-Type-Options: nosniff\r\nContent-Type: " +
                              std::string(type) + "\r\nContent-Length: " + std::to_string(body.size()) +
                              "\r\n\r\n";
                send_all(c.fd, header);
                send_all(c.fd, body);
            }
        });
    } catch (...) {
        close(fd);
        throw;
    }
}
void Dashboard::publish(std::string data) {
    state.store(std::make_shared<const std::string>(std::move(data)));
}
Dashboard::~Dashboard() {
    thread.request_stop();
    thread.join();
    close(fd);
}
} // namespace edge
