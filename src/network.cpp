#include "microedge/feed.hpp"
#include <utility> // std::exchange for Boost.Asio 1.74

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>
#include <boost/beast.hpp>
#include <boost/beast/websocket/ssl.hpp>
#include <openssl/ssl.h>

namespace edge {
namespace asio = boost::asio;
namespace beast = boost::beast;
namespace ws = beast::websocket;
using tcp = asio::ip::tcp;
using Error = boost::system::error_code;

namespace {
constexpr char host[] = "ws.kraken.com";
class Connection {
    asio::io_context &io;
    tcp::resolver resolver;
    ws::stream<asio::ssl::stream<beast::tcp_stream>> socket;
    beast::flat_buffer buffer;
    const Sink &emit;
    std::string subscription;
    void read() {
        socket.async_read(buffer, [this](Error ec, std::size_t) {
            if (ec)
                throw boost::system::system_error(ec);
            if (!socket.got_text())
                throw std::runtime_error("Unexpected binary market frame");
            auto message = beast::buffers_to_string(buffer.data());
            buffer.consume(buffer.size());
            if (emit(Kind::Frame, std::move(message)))
                read();
            else
                io.stop();
        });
    }
    void upgrade() {
        auto timeout = ws::stream_base::timeout::suggested(beast::role_type::client);
        timeout.idle_timeout = std::chrono::seconds(10);
        timeout.keep_alive_pings = true;
        socket.set_option(timeout);
        socket.read_message_max(1024 * 1024);
        socket.async_handshake(host, "/v2", [this](Error ec) {
            if (ec)
                throw boost::system::system_error(ec);
            socket.async_write(asio::buffer(subscription), [this](Error error, std::size_t) {
                if (error)
                    throw boost::system::system_error(error);
                if (emit(Kind::Open, {}))
                    read();
                else
                    io.stop();
            });
        });
    }

  public:
    Connection(asio::io_context &ctx, asio::ssl::context &tls, const Sink &sink,
               const std::vector<std::string> &symbols)
        : io(ctx), resolver(ctx), socket(ctx, tls), emit(sink) {
        subscription =
            R"({"method":"subscribe","params":{"channel":"book","depth":10,"snapshot":true,"symbol":[)";
        for (const auto &s : symbols) {
            if (s != "BTC/USD" && s != "ETH/USD")
                throw std::invalid_argument("Unsupported symbol");
            subscription += "\"" + s + "\",";
        }
        subscription.pop_back();
        subscription += "]}}";
        auto &stream = socket.next_layer();
        stream.set_verify_mode(asio::ssl::verify_peer);
        stream.set_verify_callback(asio::ssl::host_name_verification(host));
        if (!SSL_set_tlsext_host_name(stream.native_handle(), host))
            throw std::runtime_error("TLS SNI setup failed");
    }
    void start() {
        resolver.async_resolve(host, "443", [this](Error ec, tcp::resolver::results_type peers) {
            if (ec)
                throw boost::system::system_error(ec);
            beast::get_lowest_layer(socket).async_connect(peers, [this](Error error,
                                                                        const tcp::endpoint &) {
                if (error)
                    throw boost::system::system_error(error);
                socket.next_layer().async_handshake(asio::ssl::stream_base::client,
                                                    [this](Error handshake) {
                                                        if (handshake)
                                                            throw boost::system::system_error(handshake);
                                                        upgrade();
                                                    });
            });
        });
    }
};
} // namespace
void connect_once(const std::vector<std::string> &symbols, const Sink &sink,
                  const std::function<bool()> &stop) {
    asio::io_context io;
    asio::ssl::context tls(asio::ssl::context::tls_client);
    tls.set_default_verify_paths();
    bool opened = false;
    auto last_message = Clock::now();
    Sink forward = [&](Kind kind, std::string message) {
        last_message = Clock::now();
        if (kind == Kind::Open)
            opened = true;
        return sink(kind, std::move(message));
    };
    Connection client(io, tls, forward, symbols);
    auto start = Clock::now();
    client.start();
    while (!io.stopped() && !stop()) {
        io.run_for(std::chrono::milliseconds(50));
        if (!opened && Clock::now() - start > std::chrono::seconds(12))
            throw std::runtime_error("Connection handshake timeout");
        if (opened && Clock::now() - last_message > std::chrono::seconds(10))
            throw std::runtime_error("Market feed heartbeat timeout");
        if (opened && !io.stopped() && !sink(Kind::Tick, {}))
            break;
    }
}
} // namespace edge
