#include "local_api.h"
#include "core.h"
#include <QJsonDocument>
#include <QLocalSocket>
#include <QPointer>

QString LocalApi::defaultName() { return "AHDB-api"; }

LocalApi::LocalApi(Core *core, const QString &name, QObject *parent) : QObject(parent), m_core(core) {
    m_server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!m_server.listen(name)) return;   // another AHDB already has it: that one answers
    connect(&m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *s = m_server.nextPendingConnection()) {
            connect(s, &QLocalSocket::disconnected, s, &QObject::deleteLater);
            connect(s, &QLocalSocket::readyRead, this, [this, s] {
                while (s->canReadLine()) {
                    const QJsonObject req = QJsonDocument::fromJson(s->readLine()).object();
                    QPointer<QLocalSocket> sock(s);
                    m_core->call(req["method"].toString(), req["params"].toObject(), [sock](const QJsonObject &r, const QString &e) {
                        if (!sock) return;
                        const QJsonObject reply = e.isEmpty() ? QJsonObject{{"ok", true}, {"result", r}} : QJsonObject{{"ok", false}, {"error", e}};
                        sock->write(QJsonDocument(reply).toJson(QJsonDocument::Compact) + "\n");
                        sock->flush();
                    });
                }
            });
        }
    });
}
