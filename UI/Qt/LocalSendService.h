/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QJsonObject>
#include <QSet>
#include <QTcpServer>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QUrlQuery>
#include <atomic>
#include <functional>
#include <memory>

namespace Ladybird {

class LocalSendService final : public QObject {
    Q_OBJECT

public:
    struct Peer {
        QString name;
        QHostAddress address;
        quint16 port {};
        QByteArray fingerprint;
        qint64 last_seen {};
    };
    struct Offer {
        QString sender;
        QStringList files;
        QString text;
    };
    using Completion = std::function<void(bool)>;
    using Review = std::function<void(Offer, Completion)>;

    explicit LocalSendService(QObject* = nullptr);
    ~LocalSendService() override;
    bool start(QString name, QString directory, bool receive, quint16 port = 53317);
    void stop();
    void discover();
    bool receiving() const { return active() && m_receive; }
    bool active() const { return m_server.isListening(); }
    QList<Peer> peers() const { return m_peers.values(); }
    void send_file(Peer, QString path, Completion);
    void send_text(Peer, QString text, Completion);
    void set_review(Review review) { m_review = std::move(review); }

signals:
    void peers_changed();
    void received(Ladybird::LocalSendService::Offer);

private:
    friend class LocalSendTest;
    class Request;
    struct Session;
    QJsonObject identity() const;
    bool remember(QJsonObject const&, QHostAddress const&, quint16 fallback_port = 0);
    void announce(bool);
    void receive_discovery();
    void send(Peer, QString path, QByteArray text, Completion);
    void handle(Request&);
    void sweep();

    class TlsContext;
    std::unique_ptr<TlsContext> m_tls;
    QTcpServer m_server;
    QUdpSocket m_discovery;

    QTimer m_expiry;
    QElapsedTimer m_clock;
    QThread* m_transfer {};
    std::shared_ptr<std::atomic_bool> m_cancel;
    QHash<QByteArray, Peer> m_peers;
    QString m_name;
    QString m_directory;
    QSet<Request*> m_requests;
    bool m_receive {};
    bool m_review_pending {};
    bool m_sending {};
    Review m_review;
    std::unique_ptr<Session> m_session;
};

}
