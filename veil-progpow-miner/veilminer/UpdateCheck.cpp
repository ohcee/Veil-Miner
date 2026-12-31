/*
    This file is part of veilminer.

    veilminer is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 3 of the License, or
    (at your option) any later version.
*/

#include <boost/asio.hpp>
#include <boost/asio/ssl.hpp>

#include "UpdateCheck.h"

#include <libdevcore/Log.h>

#include <array>
#include <chrono>
#include <cstdlib>
#include <istream>
#include <regex>

#ifdef _WIN32
// Needed for certificates validation on TLS connections
#include <wincrypt.h>
#endif

using boost::asio::ip::tcp;
namespace ssl = boost::asio::ssl;

namespace
{
char const* const c_host = "github.com";
char const* const c_releases = "/ohcee/Veil-Miner/releases";
constexpr int c_timeoutSeconds = 10;

using Version = std::array<unsigned long, 3>;

bool parseVersion(std::string const& _text, Version& _out)
{
    static std::regex const re("^v?(\\d{1,6})\\.(\\d{1,6})(?:\\.(\\d{1,6}))?");
    std::smatch m;
    if (!std::regex_search(_text, m, re))
        return false;
    _out = {{std::stoul(m[1]), std::stoul(m[2]), m[3].matched ? std::stoul(m[3]) : 0UL}};
    return true;
}

void loadRootCertificates(ssl::context& _ctx)
{
#ifdef _WIN32
    HCERTSTORE hStore = CertOpenSystemStore(0, "ROOT");
    if (hStore == nullptr)
        return;
    X509_STORE* store = SSL_CTX_get_cert_store(_ctx.native_handle());
    PCCERT_CONTEXT cert = nullptr;
    while ((cert = CertEnumCertificatesInStore(hStore, cert)) != nullptr)
    {
        const unsigned char* encoded = cert->pbCertEncoded;
        X509* x509 = d2i_X509(nullptr, &encoded, cert->cbCertEncoded);
        if (x509 != nullptr)
        {
            X509_STORE_add_cert(store, x509);
            X509_free(x509);
        }
    }
    CertCloseStore(hStore, 0);
#else
    char const* custom = std::getenv("SSL_CERT_FILE");
    for (char const* path : {custom, "/etc/ssl/certs/ca-certificates.crt",
             "/etc/pki/tls/certs/ca-bundle.crt", "/etc/ssl/cert.pem"})
    {
        boost::system::error_code ec;
        if (path && !_ctx.load_verify_file(path, ec) && !ec)
            return;
    }
#endif
}

// GitHub answers /releases/latest with a redirect to /releases/tag/<tag>.
// Returns an empty string if anything goes wrong.
std::string latestTag()
{
    boost::asio::io_service io;
    ssl::context ctx(ssl::context::tls_client);
    loadRootCertificates(ctx);

    ssl::stream<tcp::socket> stream(io, ctx);
    stream.set_verify_mode(ssl::verify_peer);
    stream.set_verify_callback(ssl::rfc2818_verification(c_host));
    SSL_set_tlsext_host_name(stream.native_handle(), c_host);

    tcp::resolver resolver(io);
    boost::asio::streambuf reply(16384);
    std::string const request = std::string("HEAD ") + c_releases +
                                "/latest HTTP/1.1\r\nHost: " + c_host +
                                "\r\nUser-Agent: veilminer\r\nConnection: close\r\n\r\n";
    bool done = false;
    using Error = boost::system::error_code;

    boost::asio::deadline_timer deadline(io, boost::posix_time::seconds(c_timeoutSeconds));
    deadline.async_wait([&](Error const&) { io.stop(); });

    auto fail = [&]() { io.stop(); };
    resolver.async_resolve(c_host, "443", [&](Error const& ec, tcp::resolver::results_type found) {
        if (ec)
            return fail();
        boost::asio::async_connect(
            stream.next_layer(), found, [&](Error const& ec, tcp::endpoint const&) {
                if (ec)
                    return fail();
                stream.async_handshake(ssl::stream_base::client, [&](Error const& ec) {
                    if (ec)
                        return fail();
                    boost::asio::async_write(stream, boost::asio::buffer(request),
                        [&](Error const& ec, std::size_t) {
                            if (ec)
                                return fail();
                            boost::asio::async_read_until(stream, reply, "\r\n\r\n",
                                [&](Error const& ec, std::size_t) {
                                    done = !ec;
                                    io.stop();
                                });
                        });
                });
            });
    });
    io.run();
    if (!done)
        return "";

    static std::regex const re(
        "^location:.*/releases/tag/([A-Za-z0-9._+-]+)\\s*$", std::regex::icase);
    std::istream lines(&reply);
    std::string line;
    std::smatch m;
    while (std::getline(lines, line))
        if (std::regex_match(line, m, re))
            return m[1];
    return "";
}
}  // namespace

bool UpdateCheck::isNewer(std::string const& _candidate, std::string const& _current)
{
    Version candidate, current;
    return parseVersion(_candidate, candidate) && parseVersion(_current, current) &&
           candidate > current;
}

UpdateCheck::UpdateCheck(std::string _currentVersion)
  : m_current(std::move(_currentVersion)), m_thread([this]() { run(); })
{}

UpdateCheck::~UpdateCheck()
{
    {
        std::lock_guard<std::mutex> l(m_mtx);
        m_stop = true;
    }
    m_wake.notify_all();
    m_thread.join();
}

void UpdateCheck::run()
{
    dev::setThreadName("update");
    std::unique_lock<std::mutex> l(m_mtx);
    while (!m_stop)
    {
        l.unlock();
        try
        {
            std::string const tag = latestTag();
            if (isNewer(tag, m_current))
                cwarn << "A newer veilminer is available: " << tag << " (this is " << m_current
                      << "). Get it at https://" << c_host << c_releases << "/latest";
        }
        catch (std::exception const&)
        {
            // Not worth bothering a miner about
        }
        l.lock();
        m_wake.wait_for(l, std::chrono::hours(24), [this]() { return m_stop; });
    }
}
