/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/LocalSendService.h>

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QMimeDatabase>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QPointer>
#include <QTcpSocket>
#include <QTemporaryFile>
#include <QUuid>
#include <algorithm>
#include <curl/curl.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>

namespace Ladybird {

static constexpr quint16 protocol_port = 53317;
static constexpr qsizetype header_limit = 16 * 1024;
static constexpr qsizetype metadata_limit = 128 * 1024;
static constexpr qsizetype text_limit = 16 * 1024;
static constexpr qint64 file_limit = 2LL * 1024 * 1024 * 1024;
static constexpr int request_limit = 16;
static QHostAddress const multicast_address(QStringLiteral("224.0.0.167"));
static QString const api(QStringLiteral("/api/localsend/v2/"));

static QString random_id()
{
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

static QByteArray compact(QJsonObject const& object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

static QByteArray fingerprint(X509* certificate)
{
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned size = 0;
    if (!certificate || X509_digest(certificate, EVP_sha256(), digest, &size) != 1)
        return {};
    return QByteArray(reinterpret_cast<char const*>(digest), size).toHex();
}

static bool valid_certificate_dates(X509* certificate)
{
    return certificate
        && X509_cmp_current_time(X509_get0_notBefore(certificate)) < 0
        && X509_cmp_current_time(X509_get0_notAfter(certificate)) > 0;
}

static bool local_peer(QHostAddress const& address)
{
    if (address.isLoopback())
        return true;
    if (address.protocol() != QAbstractSocket::IPv4Protocol || address.isMulticast())
        return false;
    for (auto const& interface : QNetworkInterface::allInterfaces()) {
        if (!interface.flags().testFlag(QNetworkInterface::IsUp))
            continue;
        for (auto const& entry : interface.addressEntries()) {
            if (entry.prefixLength() >= 8 && entry.ip().protocol() == QAbstractSocket::IPv4Protocol
                && address.isInSubnet(entry.ip(), entry.prefixLength()))
                return true;
        }
    }
    return false;
}

class LocalSendService::TlsContext {
public:
    TlsContext()
    {
        std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> key(EVP_PKEY_Q_keygen(nullptr, nullptr, "RSA", static_cast<size_t>(2048)), EVP_PKEY_free);
        std::unique_ptr<X509, decltype(&X509_free)> cert(X509_new(), X509_free);
        if (!context || !key || !cert
            || !SSL_CTX_set_min_proto_version(context.get(), TLS1_2_VERSION)
            || X509_set_version(cert.get(), 2) != 1
            || ASN1_INTEGER_set(X509_get_serialNumber(cert.get()), 1) != 1
            || !X509_gmtime_adj(X509_getm_notBefore(cert.get()), -3600)
            || !X509_gmtime_adj(X509_getm_notAfter(cert.get()), 365 * 24 * 3600)
            || X509_set_pubkey(cert.get(), key.get()) != 1)
            return;
        auto* name = X509_get_subject_name(cert.get());
        if (!name
            || X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_ASC, reinterpret_cast<unsigned char const*>("Browser LocalSend"), -1, -1, 0) != 1
            || X509_set_issuer_name(cert.get(), name) != 1
            || X509_sign(cert.get(), key.get(), EVP_sha256()) <= 0
            || SSL_CTX_use_certificate(context.get(), cert.get()) != 1
            || SSL_CTX_use_PrivateKey(context.get(), key.get()) != 1)
            return;
        // Peers use self-issued identities. TLS proves possession of the key;
        // transfer approval still comes from the receiving user.
        SSL_CTX_set_verify(context.get(), SSL_VERIFY_PEER | SSL_VERIFY_FAIL_IF_NO_PEER_CERT, nullptr);
        SSL_CTX_set_cert_verify_callback(context.get(), +[](X509_STORE_CTX* store, void*) -> int { return valid_certificate_dates(X509_STORE_CTX_get0_cert(store)) ? 1 : 0; }, nullptr);
        id = fingerprint(cert.get());
        certificate = std::move(cert);
        private_key = std::move(key);
    }

    std::unique_ptr<SSL_CTX, decltype(&SSL_CTX_free)> context { SSL_CTX_new(TLS_server_method()), SSL_CTX_free };
    QByteArray id;
    std::unique_ptr<X509, decltype(&X509_free)> certificate { nullptr, X509_free };
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> private_key { nullptr, EVP_PKEY_free };
};

struct LocalSendService::Session {
    struct File {
        QString name;
        QString token;
        qint64 size {};
        QByteArray sha256;
        bool uploading {};
    };
    QString id;
    QHostAddress source;
    QByteArray peer_certificate;
    QString sender;
    QHash<QString, File> files;
    qint64 expires {};
};

class LocalSendService::Request final : public QObject {
public:
    Request(LocalSendService& service, QTcpSocket* socket)
        : QObject(&service)
        , service(service)
        , socket(socket)
        , tls(SSL_new(service.m_tls->context.get()), SSL_free)
    {
        service.m_requests.insert(this);
        socket->setParent(this);
        socket->setReadBufferSize(64 * 1024);
        connect(socket, &QIODevice::readyRead, this, [this] { receive_tls(); });
        connect(socket, &QAbstractSocket::disconnected, this, &QObject::deleteLater);
        idle.setInterval(60'000);
        idle.setSingleShot(true);
        connect(&idle, &QTimer::timeout, this, [this] { this->socket->abort(); });
        if (!tls) {
            socket->abort();
            deleteLater();
            return;
        }
        auto* input = BIO_new(BIO_s_mem());
        auto* output = BIO_new(BIO_s_mem());
        if (!input || !output) {
            BIO_free(input);
            BIO_free(output);
            socket->abort();
            deleteLater();
            return;
        }
        SSL_set_bio(tls.get(), input, output);
        SSL_set_accept_state(tls.get());
        handshake.setInterval(5000);
        handshake.setSingleShot(true);
        connect(&handshake, &QTimer::timeout, this, [this] { this->socket->abort(); });
        handshake.start();
        idle.start();
    }

    ~Request() override
    {
        service.m_requests.remove(this);
        if (!upload_id.isEmpty() && service.m_session && service.m_session->id == upload_session) {
            auto it = service.m_session->files.find(upload_id);
            if (it != service.m_session->files.end())
                it->uploading = false;
        }
    }

    void flush_tls()
    {
        auto* output = SSL_get_wbio(tls.get());
        char chunk[16 * 1024];
        while (BIO_pending(output)) {
            auto length = BIO_read(output, chunk, sizeof(chunk));
            if (length <= 0 || socket->write(chunk, length) != length)
                return socket->abort();
        }
    }

    void receive_tls()
    {
        if (done || awaiting_approval || !tls)
            return;
        auto data = socket->readAll();
        if (!data.isEmpty() && BIO_write(SSL_get_rbio(tls.get()), data.constData(), static_cast<int>(data.size())) != data.size())
            return socket->abort();
        if (!encrypted) {
            auto result = SSL_accept(tls.get());
            auto error = result == 1 ? SSL_ERROR_NONE : SSL_get_error(tls.get(), result);
            flush_tls();
            if (error == SSL_ERROR_WANT_READ || error == SSL_ERROR_WANT_WRITE)
                return;
            if (error != SSL_ERROR_NONE)
                return socket->abort();
            encrypted = true;
            handshake.stop();
        }
        char buffer[16 * 1024];
        for (;;) {
            size_t count = 0;
            auto result = SSL_read_ex(tls.get(), buffer, sizeof(buffer), &count);
            if (result != 1) {
                auto error = SSL_get_error(tls.get(), result);
                flush_tls();
                if (error != SSL_ERROR_WANT_READ && error != SSL_ERROR_WANT_WRITE)
                    socket->abort();
                return;
            }
            plaintext.append(buffer, count);
            read();
            if (done || awaiting_approval)
                return;
        }
    }

    void read()
    {
        if (done || awaiting_approval)
            return;
        idle.start();
        if (!parsed) {
            for (qsizetype end; (end = plaintext.indexOf('\n')) >= 0;) {
                auto line = plaintext.first(end + 1);
                plaintext.remove(0, end + 1);
                header_size += line.size();
                if (header_size > header_limit || !line.endsWith("\r\n"))
                    return respond(400);
                line.chop(2);
                if (first_line) {
                    first_line = false;
                    auto fields = line.split(' ');
                    if (fields.size() != 3 || fields[2] != "HTTP/1.1" || !fields[1].startsWith('/'))
                        return respond(400);
                    method = fields[0];
                    url = QUrl::fromEncoded(fields[1], QUrl::StrictMode);
                    if (!url.isValid() || !url.host().isEmpty())
                        return respond(400);
                } else if (line.isEmpty()) {
                    parsed = true;
                    if (url.path() == api + QStringLiteral("upload"))
                        return service.handle(*this);
                    if (remaining > metadata_limit)
                        return respond(413);
                    break;
                } else {
                    auto colon = line.indexOf(':');
                    if (colon <= 0)
                        return respond(400);
                    auto key = line.first(colon).toLower();
                    if (key == "transfer-encoding" || key == "origin" || key == "expect")
                        return respond(400);
                    if (key == "content-length") {
                        if (has_length)
                            return respond(400);
                        has_length = true;
                        bool valid;
                        remaining = line.sliced(colon + 1).trimmed().toLongLong(&valid);
                        if (!valid || remaining < 0 || remaining > file_limit)
                            return respond(400);
                    }
                }
            }
            if (!parsed) {
                if (plaintext.size() + header_size > header_limit)
                    respond(400);
                return;
            }
        }
        pump();
    }

    void pump()
    {
        while (remaining && !plaintext.isEmpty()) {
            auto count = qMin<qint64>(remaining, plaintext.size());
            auto chunk = plaintext.first(count);
            plaintext.remove(0, count);
            remaining -= chunk.size();
            if (file) {
                if (!service.m_session || service.m_session->id != upload_session)
                    return respond(403);
                if (file->write(chunk) != chunk.size())
                    return respond(500);
                hash.addData(chunk);
                service.m_session->expires = service.m_clock.elapsed() + 300'000;
            } else {
                body += chunk;
            }
        }
        if (remaining)
            return;
        if (!file)
            return service.handle(*this);
        if (!service.m_session || service.m_session->id != upload_session)
            return respond(403);
        auto& session = *service.m_session;
        auto const entry = session.files.value(upload_id);
        if (!entry.sha256.isEmpty() && hash.result().toHex() != entry.sha256)
            return respond(422);
        auto directory = QDir(service.m_directory);
        bool saved = false;
        QString target;
        for (int index = 0; index < 100; ++index) {
            QString name = index == 0 ? entry.name : QString::number(index) + QStringLiteral("-") + entry.name;
            target = directory.filePath(name);
            if (QFileInfo::exists(target))
                continue;
            if (file->rename(target)) {
                file->setAutoRemove(false);
                saved = true;
                break;
            }
        }
        if (!saved)
            return respond(500);
        Offer result { session.sender, { QFileInfo(target).fileName() }, {} };
        session.files.remove(upload_id);
        upload_id.clear();
        if (session.files.isEmpty())
            service.m_session.reset();
        respond(200);
        emit service.received(result);
    }

    void respond(int status, QJsonObject const& json = {})
    {
        if (done)
            return;
        done = true;
        auto data = json.isEmpty() ? QByteArray {} : compact(json);
        auto response = "HTTP/1.1 " + QByteArray::number(status) + " LocalSend\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " + QByteArray::number(data.size()) + "\r\n\r\n" + data;
        size_t length = 0;
        if (SSL_write_ex(tls.get(), response.constData(), response.size(), &length) != 1 || length != static_cast<size_t>(response.size()))
            return socket->abort();
        SSL_shutdown(tls.get());
        flush_tls();
        socket->disconnectFromHost();
    }

    LocalSendService& service;
    QTcpSocket* socket;
    std::unique_ptr<SSL, decltype(&SSL_free)> tls;
    QTimer idle;
    QTimer handshake;
    QByteArray plaintext;
    bool encrypted {};
    QUrl url;
    QByteArray method;
    QByteArray body;
    qsizetype header_size {};
    qint64 remaining {};
    bool first_line { true };
    bool has_length {};
    bool parsed {};
    bool done {};
    bool awaiting_approval {};
    QString upload_id;
    QString upload_session;
    std::unique_ptr<QTemporaryFile> file;
    QCryptographicHash hash { QCryptographicHash::Sha256 };
};

LocalSendService::LocalSendService(QObject* parent)
    : QObject(parent)
{
    m_clock.start();
    m_expiry.setInterval(5'000);
    connect(&m_expiry, &QTimer::timeout, this, &LocalSendService::sweep);
    connect(&m_discovery, &QUdpSocket::readyRead, this, &LocalSendService::receive_discovery);
    connect(&m_server, &QTcpServer::pendingConnectionAvailable, this, [this] {
        while (auto* socket = m_server.nextPendingConnection()) {
            if (!local_peer(socket->peerAddress()) || m_requests.size() >= request_limit) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            auto* request = new Request(*this, socket);
            request->receive_tls();
        }
    });
}

LocalSendService::~LocalSendService()
{
    stop();
}

bool LocalSendService::start(QString name, QString directory, bool receive, quint16 port)
{
    stop();
    if (name.trimmed().isEmpty() || name.size() > 64 || !QDir(directory).exists())
        return false;
    if (!m_tls)
        m_tls = std::make_unique<TlsContext>();
    if (m_tls->id.isEmpty())
        return false;
    m_server.setMaxPendingConnections(request_limit);
    if (!m_server.listen(QHostAddress::AnyIPv4, port)) {
        // Discovery advertises the actual listener port when another LocalSend
        // application is already using the default on this machine.
        if (port != protocol_port || m_server.serverError() != QAbstractSocket::AddressInUseError
            || !m_server.listen(QHostAddress::AnyIPv4, 0))
            return false;
    }
    m_name = name.trimmed();
    m_directory = directory;
    m_receive = receive;
    if (m_discovery.bind(QHostAddress::AnyIPv4, protocol_port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        m_discovery.setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
        for (auto const& interface : QNetworkInterface::allInterfaces()) {
            if (interface.flags().testFlag(QNetworkInterface::IsUp) && interface.flags().testFlag(QNetworkInterface::CanMulticast))
                m_discovery.joinMulticastGroup(multicast_address, interface);
        }
    }
    m_expiry.start();
    discover();
    return true;
}

void LocalSendService::stop()
{
    m_server.close();
    m_discovery.close();
    m_expiry.stop();
    if (m_cancel)
        m_cancel->store(true);
    if (m_transfer) {
        m_transfer->wait();
        m_transfer = nullptr;
    }
    while (!m_requests.isEmpty())
        delete *m_requests.begin();
    m_session.reset();
    m_review_pending = false;
    m_sending = false;
    m_peers.clear();
    emit peers_changed();
}

QJsonObject LocalSendService::identity() const
{
    return {
        { "alias", m_name },
        { "version", "2.0" },
        { "deviceType", "desktop" },
        { "fingerprint", QString::fromLatin1(m_tls->id) },
        { "port", m_server.serverPort() },
        { "protocol", "https" },
        { "download", false },
    };
}

bool LocalSendService::remember(QJsonObject const& info, QHostAddress const& address, quint16 fallback_port)
{
    auto id = info.value("fingerprint").toString().toLatin1().toLower();
    auto name = info.value("alias").toString().trimmed();
    int port = info.value("port").toInt(fallback_port);
    if (!local_peer(address) || info.value("protocol").toString(QStringLiteral("https")) != QStringLiteral("https")
        || !info.value("version").toString().startsWith(QStringLiteral("2."))
        || name.isEmpty() || name.size() > 64 || port <= 0 || port > 65535 || id.size() != 64
        || QByteArray::fromHex(id).toHex() != id || id == m_tls->id
        || (m_peers.size() >= 128 && !m_peers.contains(id)))
        return false;
    auto previous = m_peers.value(id);
    m_peers.insert(id, { name, address, static_cast<quint16>(port), id, m_clock.elapsed() });
    if (previous.name != name || previous.port != port || previous.address != address)
        emit peers_changed();
    return true;
}

void LocalSendService::announce(bool announcement)
{
    if (!active() || !m_discovery.isOpen())
        return;
    auto message = identity();
    message.insert("announce", announcement);
    auto bytes = compact(message);
    for (auto const& interface : QNetworkInterface::allInterfaces()) {
        if (!interface.flags().testFlag(QNetworkInterface::IsUp) || !interface.flags().testFlag(QNetworkInterface::CanMulticast))
            continue;
        m_discovery.setMulticastInterface(interface);
        m_discovery.writeDatagram(bytes, multicast_address, protocol_port);
    }
}

void LocalSendService::discover()
{
    announce(true);
}

void LocalSendService::receive_discovery()
{
    while (m_discovery.hasPendingDatagrams()) {
        auto datagram = m_discovery.receiveDatagram(4096);
        auto info = QJsonDocument::fromJson(datagram.data()).object();
        if (remember(info, datagram.senderAddress()) && info.value("announce").toBool())
            announce(false);
    }
}

void LocalSendService::sweep()
{
    auto before = m_peers.size();
    auto now = m_clock.elapsed();
    m_peers.removeIf([&](auto const& item) { return now - item.value().last_seen > 90'000; });
    if (m_peers.size() != before)
        emit peers_changed();
    if (m_session && now > m_session->expires)
        m_session.reset();
}

void LocalSendService::handle(Request& request)
{
    auto path = request.url.path();
    auto source = request.socket->peerAddress();
    if (path == api + QStringLiteral("info") && request.method == "GET")
        return request.respond(200, identity());
    if (request.method != "POST")
        return request.respond(405);
    if (path == api + QStringLiteral("register")) {
        auto info = QJsonDocument::fromJson(request.body).object();
        info.insert("fingerprint", QString::fromLatin1(fingerprint(SSL_get0_peer_certificate(request.tls.get()))));
        remember(info, source);
        return request.respond(200, identity());
    }
    auto parameters = QUrlQuery(request.url);
    auto session_id = parameters.queryItemValue("sessionId");
    auto peer_certificate = fingerprint(SSL_get0_peer_certificate(request.tls.get()));
    if (path == api + QStringLiteral("cancel") || path == api + QStringLiteral("upload")) {
        if (!m_session || m_session->source != source || m_session->id != session_id
            || m_session->peer_certificate != peer_certificate)
            return request.respond(403);
        if (path.endsWith(QStringLiteral("/cancel"))) {
            m_session.reset();
            return request.respond(200);
        }
        auto id = parameters.queryItemValue("fileId");
        auto file = m_session->files.find(id);
        if (file == m_session->files.end() || file->uploading || !request.has_length
            || request.remaining != file->size || file->token != parameters.queryItemValue("token"))
            return request.respond(403);
        request.file = std::make_unique<QTemporaryFile>(QDir(m_directory).filePath(QStringLiteral(".localsend-XXXXXX")));
        if (!request.file->open())
            return request.respond(500);
        file->uploading = true;
        request.upload_id = id;
        request.upload_session = session_id;
        request.pump();
        return;
    }
    if (path != api + QStringLiteral("prepare-upload"))
        return request.respond(404);
    if (!m_receive || !m_review)
        return request.respond(403);
    if (m_review_pending || m_session)
        return request.respond(409);
    auto body = QJsonDocument::fromJson(request.body).object();
    auto files = body.value("files").toObject();
    if (files.isEmpty() || files.size() > 32)
        return request.respond(400);
    Offer offer;
    offer.sender = body.value("info").toObject().value("alias").toString().left(64);
    auto session = std::make_shared<Session>();
    session->source = source;
    session->peer_certificate = peer_certificate;
    session->sender = offer.sender;
    session->id = random_id();
    QJsonObject tokens;
    for (auto item = files.constBegin(); item != files.constEnd(); ++item) {
        auto info = item.value().toObject();
        auto name = info.value("fileName").toString();
        auto size = info.value("size").toInteger(-1);
        auto sha = info.value("sha256").toString().toLatin1().toLower();
        if (item.key().isEmpty() || item.key().size() > 96 || size < 0 || size > file_limit
            || (!sha.isEmpty() && (sha.size() != 64 || QByteArray::fromHex(sha).toHex() != sha)))
            return request.respond(400);
        auto text = info.value("preview").toString();
        if (files.size() == 1 && info.value("fileType").toString().startsWith(QStringLiteral("text/"))
            && !text.isEmpty() && text.toUtf8().size() <= text_limit) {
            offer.text = text;
            continue;
        }
        if (name.isEmpty() || name.toUtf8().size() > 220 || name.startsWith(u'.') || name.contains(u'/') || name.contains(u'\\')
            || name.contains(u':') || std::any_of(name.begin(), name.end(), [](QChar ch) { return ch.category() == QChar::Other_Control || ch.category() == QChar::Other_Format; }))
            return request.respond(400);
        offer.files.append(name);
        auto token = random_id();
        tokens.insert(item.key(), token);
        session->files.insert(item.key(), { name, token, size, sha, false });
    }
    m_review_pending = true;
    request.awaiting_approval = true;
    connect(&request, &QObject::destroyed, this, [this] { m_review_pending = false; });
    m_review(offer, [this, pending = QPointer<Request>(&request), session, tokens, offer](bool accepted) {
        if (!pending || pending->done)
            return;
        if (!active() || !accepted)
            return pending->respond(403);
        if (!offer.text.isEmpty()) {
            pending->respond(204);
            emit received(offer);
            return;
        }
        session->expires = m_clock.elapsed() + 300'000;
        m_session = std::make_unique<Session>(std::move(*session));
        pending->respond(200, { { "sessionId", m_session->id }, { "files", tokens } });
    });
}

struct LocalSendClientTls {
    QByteArray expected;
    X509* certificate;
    EVP_PKEY* private_key;
};

static int verify_local_send_peer(X509_STORE_CTX* store, void* context)
{
    auto const& identity = *static_cast<LocalSendClientTls*>(context);
    auto* leaf = X509_STORE_CTX_get0_cert(store);
    if (!valid_certificate_dates(leaf) || fingerprint(leaf) != identity.expected) {
        X509_STORE_CTX_set_error(store, X509_V_ERR_APPLICATION_VERIFICATION);
        return 0;
    }
    return 1;
}

struct LocalSendResponse {
    long status {};
    QByteArray body;
};

static LocalSendResponse post_local_send(LocalSendService::Peer const& peer, QString const& route,
    QIODevice& data, char const* type, LocalSendClientTls& tls, std::atomic_bool const& cancel,
    QUrlQuery const& query = {})
{
    auto const* version = curl_version_info(CURLVERSION_NOW);
    if (!version->ssl_version || !QByteArrayView(version->ssl_version).startsWith("OpenSSL/") || cancel.load())
        return {};
    std::unique_ptr<CURL, decltype(&curl_easy_cleanup)> handle(curl_easy_init(), curl_easy_cleanup);
    if (!handle)
        return {};
    QUrl url;
    url.setScheme(QStringLiteral("https"));
    url.setHost(peer.address.toString());
    url.setPort(peer.port);
    url.setPath(api + route);
    url.setQuery(query);
    auto encoded = url.toEncoded();
    auto append_header = [](curl_slist* headers, char const* value) { return curl_slist_append(headers, value); };
    auto content_type = QByteArray("Content-Type: ") + type;
    auto* headers = append_header(nullptr, content_type.constData());
    auto* without_expect = append_header(headers, "Expect:");
    std::unique_ptr<curl_slist, decltype(&curl_slist_free_all)> list(without_expect ? without_expect : headers, curl_slist_free_all);
    if (!headers || !without_expect)
        return {};
    LocalSendResponse response;
    auto* curl = handle.get();
    curl_easy_setopt(curl, CURLOPT_URL, encoded.constData());
    curl_easy_setopt(curl, CURLOPT_PROXY, "");
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    curl_easy_setopt(curl, CURLOPT_SSLVERSION, CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
    // LocalSend identities are certificate fingerprints, independent of the IP address.
    curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION, +[](CURL*, void* native, void* context) -> CURLcode {
        auto* ctx = static_cast<SSL_CTX*>(native);
        auto* identity = static_cast<LocalSendClientTls*>(context);
        SSL_CTX_set_cert_verify_callback(ctx, verify_local_send_peer, identity);
        if (SSL_CTX_use_certificate(ctx, identity->certificate) != 1 || SSL_CTX_use_PrivateKey(ctx, identity->private_key) != 1)
            return CURLE_SSL_CERTPROBLEM;
        return CURLE_OK; });
    curl_easy_setopt(curl, CURLOPT_SSL_CTX_DATA, &tls);
    curl_easy_setopt(curl, CURLOPT_SSL_SESSIONID_CACHE, 0L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 60L);
    curl_easy_setopt(curl, CURLOPT_POST, 1L);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE_LARGE, static_cast<curl_off_t>(data.size()));
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, list.get());
    curl_easy_setopt(curl, CURLOPT_READFUNCTION, +[](char* output, size_t size, size_t count, void* opaque) -> size_t {
        auto amount = static_cast<QIODevice*>(opaque)->read(output, static_cast<qint64>(size * count));
        return amount < 0 ? CURL_READFUNC_ABORT : static_cast<size_t>(amount); });
    curl_easy_setopt(curl, CURLOPT_READDATA, &data);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, +[](char* buffer, size_t size, size_t count, void* opaque) -> size_t {
        auto& body = *static_cast<QByteArray*>(opaque);
        auto length = size * count;
        if (length > static_cast<size_t>(metadata_limit - body.size()))
            return 0;
        body.append(buffer, length);
        return length; });
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response.body);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, +[](void* opaque, curl_off_t, curl_off_t, curl_off_t, curl_off_t) -> int { return static_cast<std::atomic_bool const*>(opaque)->load() ? 1 : 0; });
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &cancel);
    if (curl_easy_perform(curl) != CURLE_OK)
        return {};
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &response.status);
    return response;
}

void LocalSendService::send_file(Peer peer, QString path, Completion completion)
{
    send(std::move(peer), std::move(path), {}, std::move(completion));
}

void LocalSendService::send_text(Peer peer, QString text, Completion completion)
{
    send(std::move(peer), {}, text.toUtf8(), std::move(completion));
}

void LocalSendService::send(Peer peer, QString path, QByteArray text, Completion completion)
{
    if (!active() || !local_peer(peer.address) || m_sending || text.size() > text_limit || (path.isEmpty() && text.isEmpty()))
        return completion(false);

    static bool const curl_ready = curl_global_init(CURL_GLOBAL_DEFAULT) == CURLE_OK;
    if (!curl_ready)
        return completion(false);
    auto result = std::make_shared<bool>(false);
    m_cancel = std::make_shared<std::atomic_bool>(false);
    m_sending = true;
    auto* transfer = QThread::create([peer, path, text, own_identity = identity(), certificate = m_tls->certificate.get(),
                                         private_key = m_tls->private_key.get(), cancel = m_cancel, result] {
        LocalSendClientTls tls { peer.fingerprint, certificate, private_key };
        std::unique_ptr<QIODevice> payload;
        QString name;
        QString type;
        if (path.isEmpty()) {
            auto buffer = std::make_unique<QBuffer>();
            buffer->setData(text);
            payload = std::move(buffer);
            name = QStringLiteral("message.txt");
            type = QStringLiteral("text/plain");
        } else {
            auto info = QFileInfo(path);
            if (!info.isFile())
                return;
            payload = std::make_unique<QFile>(path);
            name = info.fileName();
            type = QMimeDatabase().mimeTypeForFile(info, QMimeDatabase::MatchExtension).name();
        }
        if (!payload->open(QIODevice::ReadOnly) || payload->size() < 0 || payload->size() > file_limit)
            return;
        auto id = random_id();
        QJsonObject item { { "id", id }, { "fileName", name }, { "size", payload->size() }, { "fileType", type } };
        if (!text.isEmpty())
            item.insert("preview", QString::fromUtf8(text));
        auto bytes = compact({ { "info", own_identity }, { "files", QJsonObject { { id, item } } } });
        QBuffer metadata(&bytes);
        metadata.open(QIODevice::ReadOnly);
        auto reply = post_local_send(peer, QStringLiteral("prepare-upload"), metadata, "application/json", tls, *cancel);
        if (reply.status == 204) {
            *result = true;
            return;
        }
        if (reply.status != 200)
            return;
        auto response = QJsonDocument::fromJson(reply.body).object();
        auto session_id = response.value("sessionId").toString();
        auto token = response.value("files").toObject().value(id).toString();
        if (session_id.isEmpty() || session_id.size() > 256 || token.isEmpty() || token.size() > 256)
            return;
        QUrlQuery query;
        query.addQueryItem(QStringLiteral("sessionId"), session_id);
        query.addQueryItem(QStringLiteral("fileId"), id);
        query.addQueryItem(QStringLiteral("token"), token);
        *result = post_local_send(peer, QStringLiteral("upload"), *payload, "application/octet-stream", tls, *cancel, query).status == 200;
        if (!*result && !cancel->load()) {
            QByteArray empty;
            QBuffer cancel_body(&empty);
            cancel_body.open(QIODevice::ReadOnly);
            QUrlQuery cancel_query;
            cancel_query.addQueryItem(QStringLiteral("sessionId"), session_id);
            post_local_send(peer, QStringLiteral("cancel"), cancel_body, "application/octet-stream", tls, *cancel, cancel_query);
        }
    });
    m_transfer = transfer;
    connect(transfer, &QThread::finished, this, [this, transfer, result, completion = std::move(completion)] {
        if (m_transfer != transfer)
            return;
        m_transfer = nullptr;
        m_sending = false;
        completion(*result);
    });
    connect(transfer, &QThread::finished, transfer, &QObject::deleteLater);
    transfer->start();
}

}
