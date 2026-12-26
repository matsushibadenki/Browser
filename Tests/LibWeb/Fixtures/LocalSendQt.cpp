/*
 * Copyright (c) 2026-present, the Ladybird developers.
 *
 * SPDX-License-Identifier: BSD-2-Clause
 */

#include <UI/Qt/LocalSendService.h>

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QTemporaryDir>
#include <QTimer>

namespace Ladybird {

class LocalSendTest {
public:
    static int run()
    {
        QTemporaryDir directory;
        if (!directory.isValid())
            return 1;
        LocalSendService sender;
        LocalSendService receiver;
        if (!sender.start(QStringLiteral("Sender"), directory.path(), false, 0)
            || !receiver.start(QStringLiteral("Receiver"), directory.path(), true, 0)) {
            qCritical("Unable to start both TLS endpoints");
            return 1;
        }
        receiver.set_review([](auto offer, auto complete) { complete(offer.sender == QStringLiteral("Sender")); });
        auto id = receiver.identity().value("fingerprint").toString().toLatin1();
        auto peer = LocalSendService::Peer { QStringLiteral("Receiver"), QHostAddress::LocalHost, receiver.m_server.serverPort(), id, 0 };
        auto run = [&](auto action) {
            QEventLoop loop;
            bool success = false;
            bool finished = false;
            action([&](bool result) {
                success = result;
                finished = true;
                loop.quit();
            });
            if (!finished) {
                QTimer::singleShot(4000, &loop, &QEventLoop::quit);
                loop.exec();
            }
            if (!finished)
                sender.stop();
            return finished && success;
        };
        QString received_text;
        QObject::connect(&receiver, &LocalSendService::received, &receiver, [&](auto offer) { received_text = offer.text; });
        auto text = QStringLiteral("日本語\nEnglish\n简体中文");
        if (!run([&](auto finish) { sender.send_text(peer, text, finish); }) || received_text != text) {
            qCritical("TLS text transfer failed");
            return 1;
        }
        QByteArray const payload(256 * 1024 + 7, 'L');
        auto source = QDir(directory.path()).filePath(QStringLiteral("stream.bin"));
        QFile file(source);
        if (!file.open(QIODevice::WriteOnly) || file.write(payload) != payload.size())
            return 1;
        file.close();
        if (!run([&](auto finish) { sender.send_file(peer, source, finish); })) {
            qCritical("TLS file transfer failed");
            return 1;
        }
        QFile copy(QDir(directory.path()).filePath(QStringLiteral("1-stream.bin")));
        if (!copy.open(QIODevice::ReadOnly) || copy.readAll() != payload) {
            qCritical("Received file differs or the existing file was overwritten");
            return 1;
        }
        auto incorrect = peer;
        incorrect.fingerprint.fill('0');
        if (run([&](auto finish) { sender.send_text(incorrect, QStringLiteral("must fail"), finish); })) {
            qCritical("Mismatched TLS certificate accepted");
            return 1;
        }
        receiver.set_review([](auto, auto complete) { complete(false); });
        if (run([&](auto finish) { sender.send_text(peer, QStringLiteral("declined"), finish); })) {
            qCritical("Declined transfer succeeded");
            return 1;
        }
        return 0;
    }
};

}

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    return Ladybird::LocalSendTest::run();
}
